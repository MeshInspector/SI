"""Convert a SmileInspector OTP (`.otps`) case into a SmileWrapper `*_wrap.zip`.

Usage:
    python convert.py <case.otps | otp_dir> [-o out_wrap.zip] [--case-number N]

Meshes are copied verbatim; per-stage tooth placement comes from the OTP staging
data. Output is reoriented to the SmileWrapper canonical frame (occlusal +Y,
facial +Z) by default; pass --no-reorient to keep the OTP frame.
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
from otp_reader import ABSENT_TOOTH_STATUSES, Affine, OtpScene, rotation_between_frames  # noqa: E402
from smilewrapper_writer import SmileWrapperWriter, merge_tooth_with_attachments  # noqa: E402


def derive_case_number(otp_path: str) -> str:
    base = os.path.basename(otp_path.rstrip("/\\"))
    base = re.sub(r"\.(otps|zip)$", "", base, flags=re.I)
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


def stage_run_zip_path(out_zip: str, run_start: int, run_end: int, digits: int) -> str:
    """``x_wrap.zip`` -> ``x_stages_AA_BB_wrap.zip`` (``x_stages_AA_BB.zip`` without the ``_wrap`` suffix)."""
    suffix = f"_stages_{run_start:0{digits}d}_{run_end:0{digits}d}"
    root, ext = os.path.splitext(out_zip)
    if root.endswith("_wrap"):
        return root[:-len("_wrap")] + suffix + "_wrap" + ext
    return root + suffix + ext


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


def convert(otp_path: str, out_zip: str, case_number: str, created_date: str, format_version: int,
            reorient: bool = True, stage_start: int = 0, stage_end: Optional[int] = None) -> list[str]:
    """Write the case into ``out_zip``, or into one ``*_stages_AA_BB_wrap.zip`` per run of stages
    with the same attachments when the attachments change within the exported range."""
    scene = OtpScene.open(otp_path)
    try:
        pairs = scene.jaw_pairs()
        if not pairs:
            raise SystemExit("no JawPair in OTP scene")
        if len(pairs) > 1:
            print(f"warning: {len(pairs)} jaw pairs; using the first", file=sys.stderr)
        jp = pairs[0]
        total_stages = jp.num_stages()

        # stage range is inclusive; output stages are re-indexed to 0..(count-1)
        if stage_end is None:
            stage_end = total_stages - 1
        if not (0 <= stage_start <= stage_end <= total_stages - 1):
            raise SystemExit(f"stage range [{stage_start}, {stage_end}] out of bounds (0..{total_stages - 1})")

        runs = split_by_attachments(jp, jp.tooth_statuses(), stage_start, stage_end)
        if len(runs) == 1:
            return [write_stage_run(jp, out_zip, case_number, created_date, format_version, reorient,
                                    stage_start, stage_end)]
        print(f"attachments change between stages: {len(runs)} archives, OTP stages "
              + ", ".join(f"{run_start}..{run_end}" for run_start, run_end in runs), file=sys.stderr)
        digits = max(2, len(str(stage_end)))
        return [write_stage_run(jp, stage_run_zip_path(out_zip, run_start, run_end, digits), case_number,
                                created_date, format_version, reorient, run_start, run_end)
                for run_start, run_end in runs]
    finally:
        scene.close()


def main(argv=None):
    ap = argparse.ArgumentParser(description="OTP (.otps) -> SmileWrapper (_wrap.zip)")
    ap.add_argument("otp", help="input .otps file or extracted OTP directory")
    ap.add_argument("-o", "--out", help="output _wrap.zip path")
    ap.add_argument("--case-number", help="case number (default: derived from filename)")
    ap.add_argument("--format-version", type=int, default=2)
    ap.add_argument("--no-reorient", action="store_true",
                    help="keep the OTP coordinate frame (skip rotation to the SmileWrapper +Y canonical frame)")
    ap.add_argument("--stage-start", type=int, default=0, help="first OTP stage to export (inclusive, default 0)")
    ap.add_argument("--stage-end", type=int, default=None,
                    help="last OTP stage to export (inclusive, default last). Output stages are re-indexed from 0; "
                         "an attachment is applied if available on any stage in the range")
    args = ap.parse_args(argv)

    case_number = args.case_number or derive_case_number(args.otp)
    now = datetime.datetime.now().astimezone()
    created_date = now.strftime("%d-%m-%YT%H:%M:%S.%z") + "Z"
    if not args.out:
        stamp = now.strftime("%d-%m-%YT%H-%M-%S.%z") + "Z"
        out_dir = os.path.dirname(os.path.abspath(args.otp)) if os.path.isfile(args.otp) else os.getcwd()
        args.out = os.path.join(out_dir, f"{case_number}_{stamp}_wrap.zip")

    convert(args.otp, args.out, case_number, created_date, args.format_version, reorient=not args.no_reorient,
            stage_start=args.stage_start, stage_end=args.stage_end)


if __name__ == "__main__":
    main()
