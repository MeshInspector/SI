"""Basic autotests for the modes of SmileInspectorConsole - the headless CLI (build/Release_x64_console) - run by
both executables: the console, and the application, which runs a mode with its window hidden.

Disabled by default: set RUN_ML_CONSOLE_TESTS=1 to enable.
"""
import json
import re
import zipfile
from pathlib import Path
import os

import pytest
import pytest_check as check

from .constants import (
    CASES_DIR,
    CONSOLE_PARSER_DATA_DIR,
    LOWER_SCAN,
    MATCHED_CASE,
    FIPOS_CASE,
    SCANS_DIR,
    UPPER_SCAN,
)
from .utils.app_class import SiCliApp, cli_output
from .utils.case_data_handler import CaseDataHandler
from .utils.case_validators import is_vector_unit

UPPER_SCAN_PATH = Path(SCANS_DIR) / UPPER_SCAN
LOWER_SCAN_PATH = Path(SCANS_DIR) / LOWER_SCAN

# Teeth (Universal 1-32) the generated revisions JSONs move; picked so that both jaws are
# covered and every id exists in MATCHED_CASE (Universal 3-8 = FDI 16-11, 22-25 = FDI 33-31/41).
MOVED_TEETH = (3, 4, 5, 6, 7, 8, 22, 23, 24, 25)
# Tooth-chart statuses the ML export skips (extracted teeth are excluded from every site so the
# key set stays consistent); in MATCHED_CASE that drops FDI 17 / 37 = Universal 2 / 18.
NON_EXPORTED_STATUSES = ("NotExist", "Extracted")

# Эти тесты отключены по умолчанию: включите, установив переменную окружения RUN_ML_CONSOLE_TESTS=1
pytestmark = pytest.mark.skipif(
    not os.getenv("RUN_ML_CONSOLE_TESTS"),
    reason="ML console tests are disabled by default. Set RUN_ML_CONSOLE_TESTS=1 to enable."
)

# --------------------------------------------------------------------------------------
# helpers
# --------------------------------------------------------------------------------------

class SiNoSignIn(SiCliApp):
    """A mode run on the local configuration, with no account."""

    def run(self, args, timeout: int | None = None):
        return super().run([*args, "--no-sign-in"], timeout)


@pytest.fixture(params=["console", "app"])
def si_cli_app(request, si_exe_path, si_cli_exe_path):
    """Every mode is a scenario both executables run: each test runs on both."""
    return SiNoSignIn(si_cli_exe_path if request.param == "console" else si_exe_path)


def check_output(app: SiCliApp, needle: str, process, message: str = ""):
    """Text the console prints; the application, a window one, may have no output to read."""
    if app.exec_path.stem == "SmileInspectorConsole":
        check.is_in(needle, cli_output(process), message)


def fdi_to_universal(fdi: int) -> int:
    """FDI (case data / logs) -> Universal 1-32 (every key in the ML export and in the JSONs)."""
    quadrant, index = divmod(fdi, 10)
    return {1: 9 - index, 2: 8 + index, 3: 25 - index, 4: 24 + index}[quadrant]


def crown_key(universal: int) -> str:
    """Export key formatting: Universal id zero-padded to two digits (01-09, 10-32)."""
    return f"{universal:02d}"


def identity_xf(dx: float = 0.0) -> dict:
    """MeshLib `{XF:{A,b}}` block: identity rotation, translation `dx` along X."""
    return {
        "XF": {
            "A": {
                "rowX": {"x": 1.0, "y": 0.0, "z": 0.0},
                "rowY": {"x": 0.0, "y": 1.0, "z": 0.0},
                "rowZ": {"x": 0.0, "y": 0.0, "z": 1.0},
            },
            "b": {"x": dx, "y": 0.0, "z": 0.0},
        }
    }


def write_revisions_json(path: Path, revision_count: int, moved=MOVED_TEETH, statuses=None,
                         shift_mm: float = 0.6) -> Path:
    """Write a parser-shaped `revisions_*.json` (final-pos-ml.md section 5).

    `Revision_01` is the baseline - all teeth ship `staging = {}` (legitimate no-movement
    setup); every later revision stages `moved` with 3 stages ending `shift_mm` off the
    initial pose, so those setups carry a real FinalPos signal.
    """
    revisions = {"Revision_01": {str(u): {"staging": {}} for u in moved}}
    for revision in range(2, revision_count + 1):
        revisions[f"Revision_{revision:02d}"] = {
            str(u): {
                "staging": {
                    "Stage_01": {"transform": identity_xf(0.0)},
                    "Stage_02": {"transform": identity_xf(shift_mm / 2)},
                    "Stage_03": {"transform": identity_xf(shift_mm)},
                }
            }
            for u in moved
        }
    if statuses is not None:
        revisions["status_block"] = {"statuses": statuses}
    path.write_text(json.dumps(revisions, indent=1), encoding="utf-8")
    return path


def ml_leaf(export_folder: Path, case_path: Path) -> Path:
    """Leaf output folder of `-save`: `<export-folder>/<case file name>/`.

    The name comes from `DataModel::Case::getCaseFileName()`, which keeps the `.zip`
    extension (final-pos-ml.md section 3 calls it the "case file stem").
    """
    return Path(export_folder) / case_path.name


def read_json(path: Path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def exported_keys(directory: Path, prefix: str = "Crown_", suffix: str = "") -> list[str]:
    """Sorted export keys found in `directory`, e.g. `objs/Crown_07.obj` -> `07`."""
    pattern = re.compile(rf"{prefix}(\d\d){re.escape(suffix)}$")
    keys = []
    for file in Path(directory).iterdir():
        match = pattern.match(file.stem)
        if match:
            keys.append(match.group(1))
    return sorted(keys)


def exportable_teeth_keys(case_path: Path, setup_idx: int = 0) -> list[str]:
    """Keys `-save` is expected to write: teeth of the setup that are neither absent nor extracted."""
    revision = CaseDataHandler(case_path).root.revisions[setup_idx]
    statuses = revision.ToothChart.status_map()
    return sorted(
        crown_key(fdi_to_universal(tooth.ToothID))
        for tooth in revision.get_teeth_all()
        if statuses.get(tooth.ToothID) not in NON_EXPORTED_STATUSES
    )


def non_identity_final_teeth(case_path: Path, setup_idx: int) -> set[int]:
    """Universal ids whose FinalXf is not identity on the given setup."""
    revision = CaseDataHandler(case_path).root.revisions[setup_idx]
    moved = set()
    for tooth in revision.get_teeth_all():
        final = tooth.get_final_xf()
        rotated = final.rotation != [[1, 0, 0], [0, 1, 0], [0, 0, 1]]
        shifted = any(abs(value) > 1e-6 for value in final.translation)
        if rotated or shifted:
            moved.add(fdi_to_universal(tooth.ToothID))
    return moved


def case_zip_names(case_path: Path) -> list[str]:
    with zipfile.ZipFile(case_path) as archive:
        return archive.namelist()


def jaw_pair_nodes(handler: CaseDataHandler) -> list[dict]:
    """Raw JawPair (setup) nodes of Root.json.

    Minimal cases (fresh `-new`, `-reset`) have no Teeth node and no global facial/occlusal
    directions yet, so they do not fit the `Revision` model - read the tree directly instead.
    """
    return [node for node in handler.root_json["Children"].values() if "JawPair" in node.get("Type", [])]


def count_tooth_nodes(node: dict) -> int:
    total = 0
    for child in (node.get("Children") or {}).values():
        if "Tooth" in child.get("Type", []):
            total += 1
        total += count_tooth_nodes(child)
    return total


def parser_dataset():
    """First complete parser dataset under console_parser_data/, or None.

    Layout is documented in console_parser_data/README.md: `<name>_objs_<n>/` with
    upperjaw_merged / lowerjaw_merged / upperjaw_cut / lowerjaw_cut / tooth_<N>.obj plus
    sibling `landmarks_<name>_<n>.json` and `revisions_<name>_<n>.json`.
    """
    root = Path(CONSOLE_PARSER_DATA_DIR)
    if not root.is_dir():
        return None
    for objs_dir in sorted(p for p in root.glob("*_objs_*") if p.is_dir()):
        match = re.fullmatch(r"(?P<name>.+)_objs_(?P<idx>\d+)", objs_dir.name)
        if not match:
            continue
        dataset = {
            "name": match.group("name"),
            "index": match.group("idx"),
            "objs_dir": objs_dir,
            "upper_scan": objs_dir / "upperjaw_merged.obj",
            "lower_scan": objs_dir / "lowerjaw_merged.obj",
            "upper_gingiva": objs_dir / "upperjaw_cut.obj",
            "lower_gingiva": objs_dir / "lowerjaw_cut.obj",
            "landmarks": root / f"landmarks_{match.group('name')}_{match.group('idx')}.json",
            "revisions": root / f"revisions_{match.group('name')}_{match.group('idx')}.json",
        }
        meshes = [dataset[key] for key in
                  ("upper_scan", "lower_scan", "upper_gingiva", "lower_gingiva", "landmarks", "revisions")]
        if all(path.is_file() for path in meshes) and any(objs_dir.glob("tooth_*.obj")):
            return dataset
    return None


# --------------------------------------------------------------------------------------
# argument handling
# --------------------------------------------------------------------------------------

@pytest.mark.timeout(120)
@pytest.mark.parametrize(
    "args, description",
    [
        ([], "no mode given"),
        (["-save", "--bogus"], "unknown argument"),
        (["-new", "-open"], "two modes at once"),
        (["-open"], "-open without --case"),
        (["-reset"], "-reset without --case"),
        (["-save"], "-save without --case"),
        (["-save", "--case", Path(CASES_DIR) / MATCHED_CASE], "-save without --export-folder"),
        (["-new", "--out-dir", ".", "--case-name", "X", "--patient-first", "A", "--patient-last", "B"],
         "-new without any scan"),
        (["-new", "--out-dir", ".", "--case-name", "X", "--upper-scan", UPPER_SCAN_PATH],
         "-new without patient name"),
        (["-save", "--case", Path(CASES_DIR) / MATCHED_CASE, "--export-folder", ".",
          "--staging-only", "--no-staging"], "--staging-only combined with --no-staging"),
        (["--case", Path(CASES_DIR) / MATCHED_CASE], "options without a mode"),
    ],
)
def test_invalid_arguments_are_rejected(si_cli_app, tmp_path, args, description):
    # `.` placeholders above are never written to: every one of these calls must fail on
    # validation before the case is touched.
    if si_cli_app.exec_path.stem != "SmileInspectorConsole" and not any(
            str(arg).startswith("-") and not str(arg).startswith("--") for arg in args):
        pytest.skip("the application asked for no mode opens its window")
    process = si_cli_app.run(args)
    assert process.returncode == 2, (
        f"{description}: expected exit code 2 (usage), got {process.returncode}\n{cli_output(process)}"
    )
    check_output(si_cli_app, "SmileInspectorConsole", process, f"{description}: usage was not printed")


@pytest.mark.timeout(180)
def test_missing_case_file_fails(si_cli_app, tmp_path):
    missing = tmp_path / "no_such_case.zip"
    for mode in ("-open", "-reset"):
        process = si_cli_app.run([mode, "--case", missing])
        check.equal(process.returncode, 1, f"{mode} on a missing case must exit 1")
        check_output(si_cli_app, "Case path is not a file", process, f"{mode}: unexpected error text")
    process = si_cli_app.export_ml(missing, tmp_path / "export")
    check.equal(process.returncode, 1, "-save on a missing case must exit 1")
    check.is_false((tmp_path / "export").exists(), "-save must not create the export folder on failure")


@pytest.mark.timeout(120)
def test_new_case_with_unreadable_scan_fails(si_cli_app, tmp_path):
    process = si_cli_app.new_case(tmp_path, "CLI_BAD_SCAN", upper_scan=tmp_path / "no_such.ply")
    assert process.returncode == 1, f"expected exit code 1, got {process.returncode}"
    check_output(si_cli_app, "Error of loading scan", process)
    check.is_false((tmp_path / "CLI_BAD_SCAN.zip").exists(), "no case zip may be written")


@pytest.mark.timeout(120)
@pytest.mark.parametrize("mode_args", [["-open"], ["-save", "--export-folder"]])
def test_missing_revisions_json_fails(si_cli_app, tmp_path, case_to_tmp_path, mode_args):
    case = case_to_tmp_path(MATCHED_CASE)
    args = [mode_args[0], "--case", case]
    if len(mode_args) > 1:
        args += [mode_args[1], tmp_path / "export"]
    args += ["--revisions", tmp_path / "no_such_revisions.json"]
    process = si_cli_app.run(args)
    assert process.returncode == 1, (
        f"--revisions pointing at a missing file must exit 1, got {process.returncode}\n{cli_output(process)}"
    )


# --------------------------------------------------------------------------------------
# -new
# --------------------------------------------------------------------------------------

@pytest.mark.timeout(300)
@pytest.mark.parametrize(
    "upper, lower, expected_jaws",
    [
        (UPPER_SCAN_PATH, LOWER_SCAN_PATH, ["JawUpper", "JawLower"]),
        (UPPER_SCAN_PATH, None, ["JawUpper"]),
        (None, LOWER_SCAN_PATH, ["JawLower"]),
    ],
    ids=["both_jaws", "upper_only", "lower_only"],
)
def test_new_case_from_scans(si_cli_app, tmp_path, upper, lower, expected_jaws):
    case_name = "CLI_NEW_CASE"
    process = si_cli_app.new_case(tmp_path, case_name, upper_scan=upper, lower_scan=lower,
                                 patient=("Auto", "Test"), doctor=("Doc", "Tor"))
    assert process.returncode == 0, f"-new failed, rc is {process.returncode}\n{cli_output(process)}"

    case_path = tmp_path / f"{case_name}.zip"
    assert case_path.is_file(), f"-new did not write {case_path}"

    # Only the jaws whose scan was passed get a node (numbered in order, so a lower-only
    # case stores it as 0_JawLower); each carries a JawScan mesh.
    names = case_zip_names(case_path)
    for jaw in expected_jaws:
        check.is_true(any(f"{jaw}/" in name and "JawScan" in name for name in names),
                      f"{jaw} JawScan mesh is missing from the created case")
    for jaw in {"JawUpper", "JawLower"} - set(expected_jaws):
        check.is_false(any(jaw in name for name in names),
                       f"{jaw} must not be created when its scan is not given")

    handler = CaseDataHandler(case_path)
    setups = jaw_pair_nodes(handler)
    check.equal(len(setups), 1, "a new case must contain exactly one setup")
    check.equal(handler.root.metadata.caseName, case_name)
    check.equal(handler.root.metadata.patientFirstName, "Auto")
    check.equal(handler.root.metadata.patientLastName, "Test")
    check.equal(handler.root.metadata.doctorFirstName, "Doc")
    check.equal(count_tooth_nodes(setups[0]), 0,
                "a new case must have no teeth (segmentation has not run yet)")


# --------------------------------------------------------------------------------------
# -reset / -open
# --------------------------------------------------------------------------------------

@pytest.mark.timeout(300)
def test_reset_drops_teeth_and_keeps_jaw_scans(si_cli_app, case_to_tmp_path):
    case = case_to_tmp_path(MATCHED_CASE)
    before = CaseDataHandler(case).root.revisions[0]
    assert before.get_teeth_all(), "precondition: the source case must contain teeth"

    process = si_cli_app.reset_case(case)
    assert process.returncode == 0, f"-reset failed, rc is {process.returncode}\n{cli_output(process)}"

    handler = CaseDataHandler(case)
    setups = jaw_pair_nodes(handler)
    check.equal(len(setups), 1, "-reset must leave exactly one setup")
    check.equal(count_tooth_nodes(setups[0]), 0, "-reset must drop all teeth")
    names = case_zip_names(case)
    check.is_true(any("JawScan" in name for name in names), "-reset must keep the jaw scans")
    check.is_false(any("GingivaScan" in name for name in names), "-reset must drop the gingiva")
    check.is_false(any("Crown" in name for name in names), "-reset must drop the crowns")


@pytest.mark.timeout(300)
def test_open_update_main_only_keeps_case_intact(si_cli_app, case_to_tmp_path):
    case = case_to_tmp_path(MATCHED_CASE)
    teeth_before = len(CaseDataHandler(case).root.revisions[0].get_teeth_all())

    process = si_cli_app.open_case(case, extra=["--update-main-only"])
    assert process.returncode == 0, (
        f"-open --update-main-only failed, rc is {process.returncode}\n{cli_output(process)}"
    )

    handler = CaseDataHandler(case)
    check.equal(len(handler.root.revisions), 1, "--update-main-only must not add setups")
    check.equal(len(handler.root.revisions[0].get_teeth_all()), teeth_before,
                "--update-main-only must not touch the teeth")
    check.is_true(handler.root.metadata.mainJawPairUid, "main jaw pair uid must be set")


@pytest.mark.timeout(300)
def test_open_imports_revisions_and_creates_setups(si_cli_app, case_to_tmp_path, tmp_path):
    """`-open --revisions` clones the single jaw pair into one setup per Revision_NN block."""
    case = case_to_tmp_path(MATCHED_CASE)
    revisions = write_revisions_json(tmp_path / "revisions_synthetic_1.json", revision_count=3)

    process = si_cli_app.open_case(case, extra=["--revisions", revisions])
    assert process.returncode == 0, f"-open --revisions failed, rc is {process.returncode}\n{cli_output(process)}"

    handler = CaseDataHandler(case)
    assert len(handler.root.revisions) == 3, (
        f"expected 3 setups (one per Revision_NN block), got {len(handler.root.revisions)}"
    )
    # Revision_01 ships `staging = {}` for every tooth - a legitimate no-movement setup.
    check.equal(non_identity_final_teeth(case, 0), set(),
                "the baseline setup must stay at identity final transforms")
    for setup_idx in (1, 2):
        check.equal(non_identity_final_teeth(case, setup_idx), set(MOVED_TEETH),
                    f"setup {setup_idx + 1} must move exactly the staged teeth")


@pytest.mark.timeout(300)
def test_open_malformed_revisions_fails(si_cli_app, case_to_tmp_path, tmp_path):
    """Non-empty staging that cannot be parsed is a hard error - never silently identity."""
    case = case_to_tmp_path(MATCHED_CASE)
    broken = tmp_path / "revisions_broken_1.json"
    broken.write_text(json.dumps({"Revision_01": {"3": {"staging": {"Stage_01": {"nonsense": 1}}}}}),
                      encoding="utf-8")

    process = si_cli_app.open_case(case, extra=["--revisions", broken])
    assert process.returncode == 1, f"expected exit code 1, got {process.returncode}"
    check_output(si_cli_app, "malformed", process, "the error must name the malformed staging block")
    check.equal(len(CaseDataHandler(case).root.revisions), 1, "a failed import must not be saved")


@pytest.mark.timeout(300)
def test_open_revisions_requires_single_jaw_pair(si_cli_app, case_to_tmp_path, tmp_path):
    case = case_to_tmp_path(MATCHED_CASE)
    revisions = write_revisions_json(tmp_path / "revisions_synthetic_1.json", revision_count=2)
    first = si_cli_app.open_case(case, extra=["--revisions", revisions])
    assert first.returncode == 0, f"the first import must succeed, rc is {first.returncode}"

    second = si_cli_app.open_case(case, extra=["--revisions", revisions])
    assert second.returncode == 1, (
        f"importing revisions into a multi-setup case must fail, got {second.returncode}\n{cli_output(second)}"
    )


# --------------------------------------------------------------------------------------
# -save (ML export)
# --------------------------------------------------------------------------------------

@pytest.mark.timeout(300)
def test_save_writes_full_ml_pack(si_cli_app, case_to_tmp_path, tmp_path):
    case = case_to_tmp_path(MATCHED_CASE)
    expected_keys = exportable_teeth_keys(case)
    export_folder = tmp_path / "ml-export"

    process = si_cli_app.export_ml(case, export_folder)
    assert process.returncode == 0, f"-save failed, rc is {process.returncode}\n{cli_output(process)}"

    leaf = ml_leaf(export_folder, case)
    assert leaf.is_dir(), f"export leaf folder {leaf} was not created"

    # objs / clouds / bases keys must match each other and the case's exportable teeth.
    check.equal(exported_keys(leaf / "objs"), expected_keys, "objs/Crown_*.obj key set")
    check.equal(exported_keys(leaf / "clouds"), expected_keys, "clouds/Crown_*.xyz key set")
    check.equal(exported_keys(leaf / "bases", prefix="Basis_"), expected_keys, "bases/Basis_*.ply key set")

    bases = read_json(leaf / "bases.json")
    check.equal(sorted(bases.keys()), expected_keys, "bases.json key set")
    for key, basis in bases.items():
        for direction in ("buccal", "occlusal"):
            vector = [basis[direction][axis] for axis in "xyz"]
            check.is_true(is_vector_unit(vector), f"tooth {key}: {direction} is not a unit vector: {vector}")
        check.is_in("origin", basis, f"tooth {key}: origin is missing")

    # One setup in the case -> exactly one revision file plus its quaternion twin.
    revisions_dir = leaf / "revisions"
    check.equal(sorted(p.name for p in revisions_dir.iterdir()),
                ["Revision_1.json", "Revision_1_quats.json"],
                "revisions/ content for a single-setup case")
    check.equal(sorted(read_json(revisions_dir / "Revision_1.json").keys()), expected_keys,
                "Revision_1.json must carry a transform for every exported crown")

    metadata = read_json(leaf / "metadata.json")
    check.equal(metadata["MainRevision"], 1, "MainRevision of a single-setup case")
    check.equal(metadata["StatusBlock"], [], "StatusBlock must be empty without --revisions")

    staging = read_json(leaf / "staging-for-revision1.json")
    check.equal(staging["MainRevision"], 1)
    check.greater(staging["StageCount"], 2, "the main setup must carry intermediate stages")
    check.equal(sorted(staging["Teeth"].keys()), expected_keys, "staging Teeth key set")
    tooth_staging = staging["Teeth"][expected_keys[0]]
    check.is_in("Strategy", tooth_staging)
    # Staging is serialized key-points-only: Stage_01 (Initial) .. Stage_<StageCount> (Final),
    # intermediate stages are interpolated from those.
    stage_keys = list(tooth_staging["Stages"].keys())
    check.greater_equal(len(stage_keys), 2, "a staged tooth needs at least initial and final key points")
    check.equal(stage_keys[0], "Stage_01", "the first key point must be Stage_01")
    check.equal(tooth_staging["Stages"][stage_keys[0]]["Type"], "Initial")
    check.equal(stage_keys[-1], f"Stage_{staging['StageCount']:02d}",
                "the last key point must be the StageCount-th stage")
    check.equal(tooth_staging["Stages"][stage_keys[-1]]["Type"], "Final")

    # Point clouds are plain "x y z" text, one line per crown vertex (never FPS-sampled).
    cloud_lines = (leaf / "clouds" / f"Crown_{expected_keys[0]}.xyz").read_text().splitlines()
    check.greater(len(cloud_lines), 100, "crown cloud looks too small")
    for line in cloud_lines[:20]:
        check.equal(len(line.split()), 3, f"malformed .xyz line: {line!r}")
    obj_text = (leaf / "objs" / f"Crown_{expected_keys[0]}.obj").read_text()
    check.is_in("\nv ", obj_text, "crown .obj must contain vertices")
    check.is_in("\nf ", obj_text, "crown .obj must contain faces")


@pytest.mark.timeout(300)
def test_save_staging_only(si_cli_app, case_to_tmp_path, tmp_path):
    case = case_to_tmp_path(MATCHED_CASE)
    export_folder = tmp_path / "ml-export"

    process = si_cli_app.export_ml(case, export_folder, extra=["--staging-only"])
    assert process.returncode == 0, f"-save --staging-only failed, rc is {process.returncode}\n{cli_output(process)}"

    leaf = ml_leaf(export_folder, case)
    assert leaf.is_dir(), f"export leaf folder {leaf} was not created"
    check.equal(sorted(p.name for p in leaf.iterdir()), ["staging-for-revision1.json"],
                "--staging-only must write nothing but the staging file")


@pytest.mark.timeout(300)
def test_save_main_revision_and_crowns_in_final_pose(si_cli_app, case_to_tmp_path, tmp_path):
    case = case_to_tmp_path(MATCHED_CASE)
    expected_keys = exportable_teeth_keys(case)
    export_folder = tmp_path / "ml-export"

    process = si_cli_app.export_ml(case, export_folder, extra=["--main-revision", "--export-in-final"])
    assert process.returncode == 0, f"-save failed, rc is {process.returncode}\n{cli_output(process)}"

    leaf = ml_leaf(export_folder, case)
    main_revision = read_json(leaf / "metadata.json")["MainRevision"]
    check.equal(sorted(p.name for p in (leaf / "revisions").iterdir()),
                [f"Revision_{main_revision}.json", f"Revision_{main_revision}_quats.json"],
                "--main-revision must export only the main setup")
    check.equal(exported_keys(leaf / "objs", suffix="_final"), expected_keys,
                "--export-in-final must add objs/Crown_*_final.obj")
    check.equal(exported_keys(leaf / "clouds", suffix="_final"), expected_keys,
                "--export-in-final must add clouds/Crown_*_final.xyz")


@pytest.mark.timeout(600)
@pytest.mark.parametrize(
    "flag, suppressed",
    [
        ("--no-meshes", "objs"),
        ("--no-clouds", "clouds"),
        ("--no-bases", "bases"),
        ("--no-xfs", "revisions"),
        ("--no-staging", "staging-for-revision1.json"),
    ],
)
def test_save_part_flags_suppress_their_output(si_cli_app, case_to_tmp_path, tmp_path, flag, suppressed):
    case = case_to_tmp_path(MATCHED_CASE)
    export_folder = tmp_path / "ml-export"

    process = si_cli_app.export_ml(case, export_folder, extra=[flag])
    assert process.returncode == 0, f"-save {flag} failed, rc is {process.returncode}\n{cli_output(process)}"

    entries = {p.name for p in ml_leaf(export_folder, case).iterdir()}
    check.is_not_in(suppressed, entries, f"{flag} must suppress '{suppressed}'")
    if flag == "--no-bases":
        check.is_not_in("bases.json", entries, "--no-bases must also suppress bases.json")
    check.is_true(entries, f"{flag} must not suppress everything else")


@pytest.mark.timeout(300)
def test_save_with_all_parts_disabled_fails(si_cli_app, case_to_tmp_path, tmp_path):
    case = case_to_tmp_path(MATCHED_CASE)
    export_folder = tmp_path / "ml-export"

    process = si_cli_app.export_ml(
        case, export_folder,
        extra=["--no-meshes", "--no-clouds", "--no-bases", "--no-xfs", "--no-staging"],
    )
    assert process.returncode == 1, f"expected exit code 1, got {process.returncode}"
    check_output(si_cli_app, "nothing to write", process)
    check.is_false(export_folder.exists(), "no output folder may be created when nothing is exported")


@pytest.mark.timeout(300)
def test_save_case_without_final_positions_is_refused(si_cli_app, case_to_tmp_path, tmp_path):
    """A case with no FinalPos signal carries no ML label - the export writes nothing."""
    case = case_to_tmp_path(FIPOS_CASE)
    assert non_identity_final_teeth(case, 0) == set(), "precondition: no tooth may have a final transform"
    export_folder = tmp_path / "ml-export"

    process = si_cli_app.export_ml(case, export_folder)
    assert process.returncode == 1, f"expected exit code 1, got {process.returncode}"
    check_output(si_cli_app, "non-identity final transform", process)
    check.is_false(export_folder.exists(), "a skipped case must leave no output behind")


@pytest.mark.timeout(600)
def test_open_revisions_then_save_exports_every_setup(si_cli_app, case_to_tmp_path, tmp_path):
    """Full staging flow: import 3 setups, then export the pack for all of them.

    Also covers `status_block`: it selects the main setup on import ("approved by doctor")
    and is copied into `metadata.json` verbatim by `-save --revisions`.
    """
    case = case_to_tmp_path(MATCHED_CASE)
    statuses = ["scanned", "approved by doctor", "draft"]
    revisions = write_revisions_json(tmp_path / "revisions_synthetic_1.json", revision_count=3,
                                     statuses=statuses)

    opened = si_cli_app.open_case(case, extra=["--revisions", revisions])
    assert opened.returncode == 0, f"-open --revisions failed, rc is {opened.returncode}\n{cli_output(opened)}"

    export_folder = tmp_path / "ml-export"
    saved = si_cli_app.export_ml(case, export_folder, extra=["--revisions", revisions])
    assert saved.returncode == 0, f"-save failed, rc is {saved.returncode}\n{cli_output(saved)}"

    leaf = ml_leaf(export_folder, case)
    expected_revision_files = sorted(
        f"Revision_{n}{suffix}.json" for n in (1, 2, 3) for suffix in ("", "_quats")
    )
    check.equal(sorted(p.name for p in (leaf / "revisions").iterdir()), expected_revision_files,
                "one Revision_N.json (+ quats) per setup")

    metadata = read_json(leaf / "metadata.json")
    check.equal(metadata["MainRevision"], 2,
                "status_block 'approved by doctor' marks the second setup as main")
    check.equal(metadata["StatusBlock"], statuses, "StatusBlock must be copied from --revisions")

    staging = read_json(leaf / f"staging-for-revision{metadata['MainRevision']}.json")
    check.equal(staging["MainRevision"], metadata["MainRevision"])
    check.equal(staging["StageCount"], 3, "the imported staging has 3 stages")

    moved_in_export = {
        int(key) for key, xf in read_json(leaf / f"revisions/Revision_{metadata['MainRevision']}.json").items()
        if any(abs(value) > 1e-6 for value in xf["XF"]["b"].values())
    }
    check.equal(moved_in_export, set(MOVED_TEETH),
                "the main revision transforms must move exactly the staged teeth")
