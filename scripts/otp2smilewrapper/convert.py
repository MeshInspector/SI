"""Convert a SmileInspector OTP (`.otps`) case into a SmileWrapper `*_wrap.zip`.

Usage:
    python convert.py <case.otps | otp_dir> [-o out_wrap.zip] [--case-number N] [--setup all|approved|N]

Every setup of the case goes to an archive of its own, named after the setup, its approval status and
the aligners of each jaw (``_Setup-2_Approved_u23l15``). Meshes are copied verbatim; per-stage tooth
placement comes from the OTP staging data. Output is reoriented to the SmileWrapper canonical frame
(occlusal +Y, facial +Z) by default; pass --no-reorient to keep the OTP frame.
"""

from __future__ import annotations

import argparse
import datetime
import os
import re
import sys
import tempfile
from typing import Optional

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from otp_reader import ABSENT_TOOTH_STATUSES, Affine, JawPair, OtpScene, rotation_between_frames  # noqa: E402
from smilewrapper_writer import SmileWrapperWriter, merge_tooth_with_attachments  # noqa: E402


def derive_case_number(otp_path: str) -> str:
    base = os.path.basename(otp_path.rstrip("/\\"))
    base = re.sub(r"\.(otps|zip)$", "", base, flags=re.I)
    base = re.sub(r"\s*\(\d+\)$", "", base)  # a browser's "(1)" of a repeated download
    base = re.sub(r"_preview$", "", base)
    base = re.sub(r"^case_si_", "", base)
    return base or "case"


def tooth_anatomical_affine(tooth) -> Affine:
    ax = tooth.axes
    def unit(v):
        n = np.linalg.norm(v)
        return v / n if n > 1e-9 else v
    buccal, occlusal = unit(ax["buccal"]), unit(ax["occlusal"])
    mesial = ax["mesial"]
    if mesial.shape != (3,):
        # some cases store a null ToothMesialDirection: complete the right-handed basis instead
        print(f"warning: tooth {tooth.fdi} has no mesial direction; derived as occlusal x buccal",
              file=sys.stderr)
        mesial = np.cross(occlusal, buccal)
    A = np.column_stack([buccal, unit(mesial), occlusal])
    return Affine(A, tooth.origin)


def merged_attachments_on_stage(jaw_pair, tooth_statuses: dict, stage: int) -> frozenset:
    """Identities ``(fdi, index)`` of the attachments booleaned into the tooth meshes on ``stage``."""
    merged = set()
    for jaw in jaw_pair.jaws():
        for tooth in jaw.teeth():
            if tooth_statuses.get(tooth.fdi) in ABSENT_TOOTH_STATUSES:
                continue
            for index, att in enumerate(tooth.attachments()):
                if att.modifies_volume and att.mesh_path and att.available_in_range(stage, stage):
                    merged.add((tooth.fdi, index))
    return frozenset(merged)


def split_by_attachments(jaw_pair, tooth_statuses: dict, stage_start: int, stage_end: int) -> list[tuple[int, int]]:
    """Split ``[stage_start, stage_end]`` into inclusive runs of stages with the same attachments.

    SmileWrapper keeps one mesh per tooth for all stages, so each run goes to an archive of its own.
    """
    runs = []
    run_start = stage_start
    run_attachments = merged_attachments_on_stage(jaw_pair, tooth_statuses, stage_start)
    for stage in range(stage_start + 1, stage_end + 1):
        stage_attachments = merged_attachments_on_stage(jaw_pair, tooth_statuses, stage)
        if stage_attachments != run_attachments:
            runs.append((run_start, stage - 1))
            run_start, run_attachments = stage, stage_attachments
    runs.append((run_start, stage_end))
    return runs


SETUP_SELECTION_HELP = "all (default), approved, or the number of one setup (3 for 'Setup 3')"

# file-name token of DataModel::RevisionStatus
REVISION_STATUS_TOKENS = {"Approved": "Approved", "Rejected": "Rejected", "None": "NotApproved"}


def insert_before_wrap_suffix(out_zip: str, suffix: str) -> str:
    """``x_wrap.zip`` -> ``x<suffix>_wrap.zip`` (``x<suffix>.zip`` without the ``_wrap`` suffix)."""
    root, ext = os.path.splitext(out_zip)
    if root.endswith("_wrap"):
        return root[:-len("_wrap")] + suffix + "_wrap" + ext
    return root + suffix + ext


def stage_run_zip_path(out_zip: str, run_start: int, run_end: int, digits: int) -> str:
    """``x_wrap.zip`` -> ``x_stages_AA_BB_wrap.zip``."""
    return insert_before_wrap_suffix(out_zip, f"_stages_{run_start:0{digits}d}_{run_end:0{digits}d}")


def setup_display_name(jaw_pair: JawPair, setup_index: int) -> str:
    """The app names a setup of a case older than revisions ``Setup <position>`` on load (``Case.cpp``)."""
    return jaw_pair.revision_name or f"Setup {setup_index + 1}"


def setup_number(setup_name: str) -> Optional[int]:
    match = re.search(r"(\d+)\s*$", setup_name)
    return int(match.group(1)) if match else None


def setup_file_name_suffix(jaw_pair: JawPair, setup_name: str, setup_position: Optional[object] = None) -> str:
    """``_Setup-2_Approved_u23l15``: setup name, approval status and the aligners of each jaw;
    ``setup_position`` (``_Setup-2-p3_...``) tells apart setups whose names give the same token."""
    name_token = re.sub(r"[^\w.-]|_", "-", setup_name, flags=re.UNICODE)
    name_token = re.sub(r"-{2,}", "-", name_token).strip("-") or "Setup"
    if setup_position is not None:
        name_token += f"-p{setup_position}"
    status_token = REVISION_STATUS_TOKENS.get(jaw_pair.revision_status, jaw_pair.revision_status)
    return (f"_{name_token}_{status_token}"
            f"_u{jaw_pair.jaw_aligner_count(upper=True)}l{jaw_pair.jaw_aligner_count(upper=False)}")


def no_stages_reason(jaw_pair: JawPair) -> str:
    staged_aligners = max(jaw_pair.jaw_aligner_count(upper=True), jaw_pair.jaw_aligner_count(upper=False))
    if staged_aligners == 0:
        return "it has no stages"
    return f"its teeth are staged for {staged_aligners + 1} stages, but the OTP holds none of them"


def describe_setups(named_setups: list[tuple[str, JawPair]]) -> str:
    return ", ".join(f"'{name}' ({jaw_pair.revision_status}, {jaw_pair.num_stages()} stages)"
                     for name, jaw_pair in named_setups)


def select_setups(named_setups: list[tuple[str, JawPair]], setup_selection: str) -> list[tuple[str, JawPair]]:
    """Setups to export for ``--setup``: an explicitly chosen setup must have stages, ``all`` skips those without."""
    selection = setup_selection.strip().lower()
    if selection == "all":
        selected = []
        for name, jaw_pair in named_setups:
            if jaw_pair.num_stages() == 0:
                print(f"skip setup '{name}': {no_stages_reason(jaw_pair)}", file=sys.stderr)
            else:
                selected.append((name, jaw_pair))
        if not selected:
            raise SystemExit(f"no setup with stages in the case: {describe_setups(named_setups)}")
        return selected
    if selection == "approved":
        selected = [(name, jaw_pair) for name, jaw_pair in named_setups if jaw_pair.is_approved]
        if not selected:
            raise SystemExit(f"no approved setup in the case: {describe_setups(named_setups)}")
    elif selection.isdigit():
        selected = [(name, jaw_pair) for name, jaw_pair in named_setups if setup_number(name) == int(selection)]
        if not selected:
            raise SystemExit(f"no setup number {selection} in the case: {describe_setups(named_setups)}")
        if len(selected) > 1:
            raise SystemExit(f"setup number {selection} is ambiguous: "
                             + ", ".join(f"'{name}'" for name, _ in selected))
    else:
        raise SystemExit(f"--setup {setup_selection!r}: expected {SETUP_SELECTION_HELP}")
    for name, jaw_pair in selected:
        if jaw_pair.num_stages() == 0:
            raise SystemExit(f"setup '{name}': {no_stages_reason(jaw_pair)}")
    return selected


def merge_attachments(tooth, mesh_tmp: str, stage_start: int, stage_end: int) -> tuple[str, bool]:
    """Return ``(mesh_path, merged)`` for the tooth with volume-modifying attachments booleaned in.

    Only attachments available on at least one stage in ``[stage_start, stage_end]`` are used.
    Falls back to the plain tooth mesh (``merged=False``) when there are no such attachments
    or the boolean produced nothing (e.g. empty/missing attachment meshes).
    """
    specs = []
    for att in tooth.attachments():
        if att.modifies_volume and att.mesh_path and att.available_in_range(stage_start, stage_end):
            specs.append({
                "ctm": att.mesh_path,
                "xf": att.xf_from_shape.to_json(),
                "op": "union" if att.volume_modification_type == "VOLUME_ADD" else "difference",
            })
    if not specs:
        return tooth.mesh_path, False
    merged = os.path.join(mesh_tmp, f"tooth_{tooth.fdi}.ctm")
    if merge_tooth_with_attachments(tooth.mesh_path, specs, merged):
        return merged, True
    return tooth.mesh_path, False


def write_stage_run(jp, out_zip: str, case_number: str, created_date: str, format_version: int,
                    reorient: bool, stage_start: int, stage_end: int) -> str:
    """Write OTP stages ``[stage_start, stage_end]`` into one SmileWrapper, re-indexed from 0."""
    total_stages = jp.num_stages()
    tooth_statuses = jp.tooth_statuses()
    num_stages = stage_end - stage_start + 1

    # rotate the OTP frame (occlusal +Z) into the SmileWrapper canonical frame (occlusal +Y,
    # facial +Z), composed on the left of every placement so meshes stay byte-identical
    C = (rotation_between_frames(jp.global_occlusal_direction(), jp.global_facial_direction(),
                                 [0.0, 1.0, 0.0], [0.0, 0.0, 1.0]) if reorient else Affine.identity())
    Cinv = C.inverse()

    w = SmileWrapperWriter(case_number, num_stages, format_version=format_version,
                           mesh_xf=(C.to_json() if reorient else None))
    n_teeth = n_ging = n_att = 0
    # SmileWrapper has no attachment field: volume-modifying attachments are booleaned into the
    # tooth mesh here (in the OTP frame; the writer bakes the reorientation afterwards).
    with tempfile.TemporaryDirectory(prefix="merge_") as mesh_tmp:
        for jaw in jp.jaws():
            for tooth in jaw.teeth():
                status = tooth_statuses.get(tooth.fdi)
                if status in ABSENT_TOOTH_STATUSES:
                    print(f"skip tooth {tooth.fdi} (ToothChart: {status})", file=sys.stderr)
                    continue
                if not tooth.mesh_path:
                    print(f"warning: tooth {tooth.fdi} has no mesh; skipped", file=sys.stderr)
                    continue
                mesh_path, merged = merge_attachments(tooth, mesh_tmp, stage_start, stage_end)
                if merged:
                    n_att += 1
                w.add_tooth(tooth.fdi, mesh_path, (C @ tooth_anatomical_affine(tooth)).to_json())
                for o in range(num_stages):
                    # conjugate by C: the same movement expressed in the reoriented (mesh-baked) frame
                    xf = C @ tooth.stage_transform(stage_start + o) @ Cinv
                    w.set_tooth_stage_transform(o, tooth.fdi, xf.to_json())
                n_teeth += 1
            # smileos-ot reads a stage gingiva's transform as the whole jaw's placement on that
            # stage (BiteJumpStages), so the articulation goes there, conjugated into the mesh frame
            jaw_xf = (C @ jaw.articulation @ Cinv).to_json()
            for stage in jaw.stages():
                if not (stage_start <= stage.index <= stage_end):
                    continue
                g = stage.gingiva
                if g and g.mesh_path:
                    w.add_gingiva(stage.index - stage_start, jaw.orientation, g.mesh_path, jaw_xf)
                    n_ging += 1

        w.save(out_zip, created_date)
    print(f"wrote {out_zip}\n  case={case_number} stages={num_stages} "
          f"(OTP {stage_start}..{stage_end} of {total_stages}) teeth={n_teeth} "
          f"teeth_with_attachments={n_att} gingiva_meshes={n_ging}")
    return out_zip


def setup_stage_range(jp: JawPair, stage_start: int, stage_end: Optional[int]) -> Optional[tuple[int, int]]:
    """The inclusive OTP stage range to export of the setup, ``None`` when the asked one does not fit it."""
    last_stage = jp.num_stages() - 1
    range_end = last_stage if stage_end is None else stage_end
    return (stage_start, range_end) if 0 <= stage_start <= range_end <= last_stage else None


def select_stage_ranges(named_setups: list[tuple[str, JawPair]], setup_selection: str, stage_start: int,
                        stage_end: Optional[int]) -> list[tuple[str, JawPair, tuple[int, int]]]:
    """The stage range of each selected setup, checked before anything is written: ``all`` skips a setup
    the range does not fit, an explicitly chosen one is an error."""
    selected = []
    for name, jaw_pair in named_setups:
        stage_range = setup_stage_range(jaw_pair, stage_start, stage_end)
        if stage_range:
            selected.append((name, jaw_pair, stage_range))
            continue
        last_stage = jaw_pair.num_stages() - 1
        range_end = last_stage if stage_end is None else stage_end
        message = f"setup '{name}': stage range [{stage_start}, {range_end}] out of bounds (0..{last_stage})"
        if setup_selection.strip().lower() != "all":
            raise SystemExit(message)
        print(f"skip {message}", file=sys.stderr)
    if not selected:
        raise SystemExit("no selected setup holds the stage range asked for")
    return selected


def convert_setup(jp: JawPair, setup_name: str, out_zip: str, case_number: str, created_date: str,
                  format_version: int, reorient: bool, stage_start: int, stage_end: int) -> list[str]:
    """Write OTP stages ``[stage_start, stage_end]`` of one setup into ``out_zip``, or into one
    ``*_stages_AA_BB_wrap.zip`` per run of stages with the same attachments when they change within it."""
    total_stages = jp.num_stages()
    staged_stages = jp.staged_stage_count()
    if total_stages != staged_stages:
        print(f"warning: setup '{setup_name}': the OTP holds {total_stages} stages, its teeth are staged for "
              f"{staged_stages}; the export follows the OTP", file=sys.stderr)

    runs = split_by_attachments(jp, jp.tooth_statuses(), stage_start, stage_end)
    if len(runs) == 1:
        return [write_stage_run(jp, out_zip, case_number, created_date, format_version, reorient,
                                stage_start, stage_end)]
    print(f"setup '{setup_name}': attachments change between stages: {len(runs)} archives, OTP stages "
          + ", ".join(f"{run_start}..{run_end}" for run_start, run_end in runs), file=sys.stderr)
    digits = max(2, len(str(stage_end)))
    return [write_stage_run(jp, stage_run_zip_path(out_zip, run_start, run_end, digits), case_number,
                            created_date, format_version, reorient, run_start, run_end)
            for run_start, run_end in runs]


def unique_setup_zip_path(out_zip: str, out_zip_suffix: str, jaw_pair: JawPair, setup_name: str,
                          setup_position: int, used_path_keys: set[str]) -> str:
    """The archive path of the setup, told apart from the paths in ``used_path_keys`` by the setup's position,
    then by a counter after it; compared as the file system does, case ignored on Windows and macOS."""
    def path_key(path: str) -> str:
        return os.path.normcase(path).lower()

    setup_zip = insert_before_wrap_suffix(out_zip, setup_file_name_suffix(jaw_pair, setup_name) + out_zip_suffix)
    if path_key(setup_zip) in used_path_keys:
        print(f"warning: setup '{setup_name}' gives the archive name of another setup; "
              f"its position {setup_position} is added to it", file=sys.stderr)
        position_tag = str(setup_position)
        attempt = 1
        while True:
            setup_zip = insert_before_wrap_suffix(
                out_zip, setup_file_name_suffix(jaw_pair, setup_name, position_tag) + out_zip_suffix)
            if path_key(setup_zip) not in used_path_keys:
                break
            attempt += 1
            position_tag = f"{setup_position}-{attempt}"
    used_path_keys.add(path_key(setup_zip))
    return setup_zip


def convert(otp_path: str, out_zip: str, case_number: str, created_date: str, format_version: int,
            reorient: bool = True, stage_start: int = 0, stage_end: Optional[int] = None,
            setup_selection: str = "all", out_zip_suffix: str = "") -> list[str]:
    """Write every selected setup into an archive of its own: ``out_zip`` with the setup's
    :func:`setup_file_name_suffix` and then ``out_zip_suffix`` inserted before ``_wrap``."""
    scene = OtpScene.open(otp_path)
    try:
        pairs = scene.jaw_pairs()
        if not pairs:
            raise SystemExit("no JawPair in OTP scene")
        named_setups = [(setup_display_name(jaw_pair, index), jaw_pair) for index, jaw_pair in enumerate(pairs)]
        selected = select_stage_ranges(select_setups(named_setups, setup_selection), setup_selection,
                                       stage_start, stage_end)
        written_zips = []
        used_path_keys = set()
        for setup_name, jaw_pair, (range_start, range_end) in selected:
            setup_zip = unique_setup_zip_path(out_zip, out_zip_suffix, jaw_pair, setup_name,
                                              pairs.index(jaw_pair) + 1, used_path_keys)
            print(f"setup '{setup_name}' ({jaw_pair.revision_status})", file=sys.stderr)
            written_zips += convert_setup(jaw_pair, setup_name, setup_zip, case_number, created_date,
                                          format_version, reorient, range_start, range_end)
        return written_zips
    finally:
        scene.close()


def main(argv=None):
    ap = argparse.ArgumentParser(description="OTP (.otps) -> SmileWrapper (_wrap.zip)")
    ap.add_argument("otp", help="input .otps file or extracted OTP directory")
    ap.add_argument("-o", "--out", help="output _wrap.zip path; the setup's name, status and aligners "
                                       "are inserted before _wrap (default: <case>_..._<time>_wrap.zip beside the input)")
    ap.add_argument("--setup", default="all", help=f"setups to export: {SETUP_SELECTION_HELP}")
    ap.add_argument("--case-number", help="case number (default: derived from filename)")
    ap.add_argument("--format-version", type=int, default=2)
    ap.add_argument("--no-reorient", action="store_true",
                    help="keep the OTP coordinate frame (skip rotation to the SmileWrapper +Y canonical frame)")
    ap.add_argument("--stage-start", type=int, default=0, help="first OTP stage to export (inclusive, default 0)")
    ap.add_argument("--stage-end", type=int, default=None,
                    help="last OTP stage to export (inclusive, default last). Output stages are re-indexed from 0; "
                         "an attachment is applied if available on any stage in the range")
    args = ap.parse_args(argv)
    # a setup may be named in any script, and a redirected stream on Windows is cp1252
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors="backslashreplace")

    case_number = args.case_number or derive_case_number(args.otp)
    now = datetime.datetime.now().astimezone()
    created_date = now.strftime("%d-%m-%YT%H:%M:%S.%z") + "Z"
    out_zip_suffix = ""
    if not args.out:
        out_zip_suffix = "_" + now.strftime("%d-%m-%YT%H-%M-%S.%z") + "Z"
        out_dir = os.path.dirname(os.path.abspath(args.otp)) if os.path.isfile(args.otp) else os.getcwd()
        args.out = os.path.join(out_dir, f"{case_number}_wrap.zip")

    convert(args.otp, args.out, case_number, created_date, args.format_version, reorient=not args.no_reorient,
            stage_start=args.stage_start, stage_end=args.stage_end, setup_selection=args.setup,
            out_zip_suffix=out_zip_suffix)


if __name__ == "__main__":
    main()
