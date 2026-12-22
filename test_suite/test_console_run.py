"""Examples of `--run` and its task.json: each test runs a task of console_tasks/ and reads its report. A scenario of
the workflow runs through both SmileInspectorApp and SmileInspectorConsole, the batch modes through the application.

The tasks in console_tasks/ run by hand as they are (`SmileInspector --task test_suite/console_tasks/<name>.json`,
output under console_tasks/output); a test takes the same file and sends its output into a temp folder. The
Confluence page "Console applications: types, scenarios, task.json and testing" describes the keys, the report and
the exit codes. These are examples to start from, not part of CI.

Disabled by default:
- RUN_CONSOLE_RUN_TESTS=1 turns on the checks of the arguments, made before the application signs in;
- RUN_CONSOLE_RUN_ONLINE=1 also turns on the runs: they need the session the application saved (sign in once in the
  window) and create cases in the CMS of that account - run them on dev.
"""
import json
import os
import subprocess
import tempfile
import time
import zipfile
from pathlib import Path

import pytest
import pytest_check as check

pytestmark = pytest.mark.skipif(
    not os.getenv("RUN_CONSOLE_RUN_TESTS"),
    reason="Console run tests are disabled by default. Set RUN_CONSOLE_RUN_TESTS=1 to enable.",
)
online = pytest.mark.skipif(
    not os.getenv("RUN_CONSOLE_RUN_ONLINE"),
    reason="Runs that sign in and create CMS cases. Set RUN_CONSOLE_RUN_ONLINE=1 to enable.",
)

TASKS_DIR = Path(__file__).parent / "console_tasks"
# keys whose relative path a task takes from its own folder
PATH_KEYS = ("scan_upper", "scan_lower", "case", "cases_root")

# exit codes of --run
SUCCESS = 0
FAILURE = 1
WRONG_ARGUMENTS = 2

RUN_TIMEOUT = 900


# --------------------------------------------------------------------------------------
# helpers
# --------------------------------------------------------------------------------------

def example_task(name: str, **overrides) -> dict:
    """A task of console_tasks/, its input paths made absolute and its output sent to the folder it is written to."""
    task = json.loads((TASKS_DIR / name).read_text(encoding="utf-8"))
    for key in PATH_KEYS:
        value = task.get(key)
        if value and "://" not in value and not Path(value).is_absolute():
            task[key] = str((TASKS_DIR / value).resolve())
    if "output_directory" in task:
        task["output_directory"] = "output"
    task["output_status"] = "report.json"
    task.update(overrides)
    return task


@pytest.fixture(params=["app", "console"])
def run_exe(request, si_exe_path, si_cli_exe_path):
    """Both applications run a scenario of the workflow, from one core: the window one, hidden, and the console."""
    return si_exe_path if request.param == "app" else si_cli_exe_path


def run_task(si_exe_path: Path, folder: Path, task: dict, extra_args=(), timeout: int = RUN_TIMEOUT):
    """Writes task.json into `folder`, runs it; returns the process and the report, None when there is none."""
    task_file = folder / "task.json"
    task_file.write_text(json.dumps(task, indent=2), encoding="utf-8")
    # the console logs warnings only by default, the steps of a run are info; a mode of the console takes no flag beside
    # its task
    workflow = task.get("scenario") in ("fast-forward", "matching-service")
    log_level = ["--log-level", "info"] if si_exe_path.stem == "SmileInspectorConsole" and workflow else []
    process = subprocess.run(
        [str(si_exe_path), "--task", str(task_file), *log_level, *map(str, extra_args)],
        capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=timeout,
    )
    report_file = folder / task["output_status"]
    report = json.loads(report_file.read_text(encoding="utf-8")) if report_file.is_file() else None
    return process, report


def run_args(si_exe_path: Path, args, timeout: int = 120):
    return subprocess.run(
        [str(si_exe_path), *map(str, args)],
        capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=timeout,
    )


def output_text(process) -> str:
    return (process.stdout or "") + (process.stderr or "")


def assert_case_saved(folder: Path, report: dict):
    """The report lists a .zip the run saved, and the .zip is a case."""
    zips = [f for f in report.get("files", []) if f.endswith(".zip")]
    assert zips, f"no .zip among the files of the report: {report.get('files')}"
    case = folder / "output" / Path(zips[0]).name
    assert case.is_file(), f"{case} is listed in the report but not saved"
    with zipfile.ZipFile(case) as archive:
        assert "Root.json" in archive.namelist(), f"{case} has no Root.json"


# --------------------------------------------------------------------------------------
# arguments: refused before the application signs in
# --------------------------------------------------------------------------------------

@pytest.mark.timeout(180)
def test_unknown_scenario_is_refused(run_exe, tmp_path):
    process, report = run_task(run_exe, tmp_path, example_task("neg_unknown_scenario.json"))
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    assert report is not None, "a refused task still writes its report"
    check.equal(report.get("status"), "error")
    check.is_in("Unknown scenario", report.get("error", ""))


@pytest.mark.timeout(180)
def test_unknown_stop_after_is_refused(run_exe, tmp_path):
    task = example_task("fast_forward_segmentation.json", stop_after="NoSuchStep")
    process, report = run_task(run_exe, tmp_path, task)
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    assert report is not None, "a refused task still writes its report"
    check.equal(report.get("status"), "error")


@pytest.mark.timeout(180)
def test_parameter_flag_beside_task_is_refused(run_exe, tmp_path):
    # a task carries the parameters of its scenario: the same given as a flag is refused, not merged
    process, _ = run_task(
        run_exe, tmp_path, example_task("fast_forward_segmentation.json"),
        extra_args=["--stop-after", "Segmentation"])
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)


@pytest.mark.timeout(120)
@pytest.mark.parametrize("flag", ["--import-cases", "--export-for-ml", "--alveolar-stats"])
def test_batch_mode_moved_to_console_is_refused(si_exe_path, flag):
    # these were modes of the application; now it names the SmileInspectorConsole command that replaced each
    process = run_args(si_exe_path, [flag])
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    text = output_text(process)
    if text:  # a GUI build may have no stderr to read
        check.is_in("SmileInspectorConsole", text)


@pytest.mark.timeout(180)
def test_screenshots_flag_beside_task_is_refused(si_exe_path, tmp_path):
    process, report = run_task(
        si_exe_path, tmp_path, example_task("screenshots.json"), extra_args=["--screenshots", tmp_path])
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    assert report is not None, "a refused task still writes its report"
    check.equal(report.get("status"), "error")


@pytest.mark.timeout(180)
def test_screenshots_of_missing_folder_is_refused(si_exe_path, tmp_path):
    task = example_task("screenshots.json", cases_root=str(tmp_path / "no-such-folder"))
    process, report = run_task(si_exe_path, tmp_path, task)
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    assert report is not None, "a refused task still writes its report"
    check.equal(report.get("status"), "error")
    check.is_in("not a directory", report.get("error", ""))


def cms_screenshots_task(**overrides) -> dict:
    """Screenshots of cases of the CMS only: no folder of cases, the output named."""
    task = {"scenario": "screenshots", "output_directory": "output", "output_status": "report.json"}
    task.update(overrides)
    return task


@pytest.mark.timeout(180)
@pytest.mark.parametrize("task, error", [
    # no folder of cases: nothing to put the shots beside
    (dict(cms_screenshots_task(case_ids=["1"]), output_directory=None), "output_directory"),
    (cms_screenshots_task(case_id="1", case_ids=["2"]), "not both"),
    (cms_screenshots_task(case_ids=["1"], no_sign_in=True), "signs in nowhere"),
    (cms_screenshots_task(case_ids=["1", ""]), "empty case id"),
    (dict(cms_screenshots_task(lock_case=True), cases_root="screenshots_case"), "lock_case is for a case of the CMS"),
], ids=["no-output", "id-and-ids", "no-sign-in", "empty-id", "lock-without-case"])
def test_screenshots_of_cms_cases_refused(si_exe_path, tmp_path, task, error):
    task = {key: value for key, value in task.items() if value is not None}
    if "cases_root" in task:
        task["cases_root"] = str((TASKS_DIR / task["cases_root"]).resolve())
    process, report = run_task(si_exe_path, tmp_path, task)
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    assert report is not None, "a refused task still writes its report"
    check.is_in(error, report.get("error", ""))


@pytest.mark.timeout(180)
@pytest.mark.parametrize("name, overrides, dropped, error", [
    ("console_save_ml.json", {"scenario": "new"}, (), "new takes no case"),
    ("console_save_ml.json", {"scenario": "reset", "case_id": "1", "no_sign_in": False}, ("case",),
     "reset works on case files"),
    ("console_save_ml.json", {"scenario": "collisions", "cases_root": "screenshots_case"}, (),
     "collisions works on one case"),
    ("fast_forward_segmentation.json", {"case_ids": ["1", "2"]}, ("scan_upper", "scan_lower"),
     "fast-forward works on one case"),
    ("fast_forward_segmentation.json", {"case_id": "1", "lock_case": False}, ("scan_upper", "scan_lower"),
     "its case is always locked"),
    ("fast_forward_segmentation.json", {"case": "../cases/4_Matched.zip"}, (),
     "scans are only for case made of them"),
], ids=["no-case-scenario", "file-scenario-by-id", "one-case-scenario-root", "workflow-two-ids", "workflow-unlocked",
        "workflow-file-and-scans"])
def test_run_case_keys_refused(run_exe, tmp_path, name, overrides, dropped, error):
    # keys of the case are the same for every run; a run refuses what the scenario does not take, before signing in
    task = example_task(name, **overrides)
    for key in dropped:
        task.pop(key, None)
    process, report = run_task(run_exe, tmp_path, task)
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    assert report is not None, "a refused task still writes its report"
    check.is_in(error, report.get("error", ""))


# --------------------------------------------------------------------------------------
# runs: sign in with the saved session, create cases in the CMS of that account
# --------------------------------------------------------------------------------------

@online
@pytest.mark.timeout(RUN_TIMEOUT)
def test_stop_after_not_enabled_fails(run_exe, tmp_path):
    process, report = run_task(run_exe, tmp_path, example_task("neg_stop_after_not_enabled.json"))
    assert process.returncode == FAILURE, output_text(process)
    assert report is not None
    check.equal(report.get("status"), "error")
    check.is_in("is not in technical.Workflow.FastForward.Enabled", report.get("error", ""))


@online
@pytest.mark.timeout(RUN_TIMEOUT)
def test_stop_after_step_with_no_automatic_part_fails(run_exe, tmp_path):
    process, report = run_task(run_exe, tmp_path, example_task("neg_stop_after_export.json"))
    assert process.returncode == FAILURE, output_text(process)
    assert report is not None
    check.equal(report.get("status"), "error")
    check.is_in("has no automatic part", report.get("error", ""))


@online
@pytest.mark.timeout(RUN_TIMEOUT)
def test_fast_forward_up_to_segmentation(run_exe, tmp_path):
    # the cloud AI works only on a case of the CMS, so a run that segments creates one; a key the run does not read is
    # not an error, the report names it
    task = example_task("fast_forward_segmentation.json", my_note="a key the run does not read")
    process, report = run_task(run_exe, tmp_path, task)
    assert process.returncode == SUCCESS, output_text(process)
    assert report is not None
    check.equal(report.get("status"), "ok", report.get("error"))
    check.equal(report.get("task"), "fast-forward")
    check.equal(report.get("stopped_after"), "Segmentation")
    check.is_in("my_note", report.get("unknown_fields", {}).get("task", []))
    assert_case_saved(tmp_path, report)


@online
@pytest.mark.timeout(2 * RUN_TIMEOUT)
def test_fast_forward_continues_saved_case(run_exe, tmp_path):
    # a case of the CMS that is no longer NEW is continued from its saved case, as Open Case does: saved after
    # MatchTeeth, the second run goes on to Attachments and does none of the steps already done
    done = ["Segmentation", "Articulation", "MatchTeeth"]
    first_dir = tmp_path / "first"
    first_dir.mkdir()
    # saved to the CMS: a case only created there stays NEW and is made of its scans again; work goes on, so it stays
    # IN_PROGRESS, not charged
    task = example_task(
        "fast_forward_segmentation.json", stop_after="MatchTeeth", upload_result=True, case_status="IN_PROGRESS",
        charge_export=False, config={"technical.Workflow.FastForward.Enabled.Orthodontical": done})
    process, report = run_task(run_exe, first_dir, task)
    assert process.returncode == SUCCESS, output_text(process)
    check.equal(report.get("stopped_after"), "MatchTeeth")
    if "Case completion:" in output_text(process):
        check.is_in("set IN_PROGRESS, unlocked", output_text(process))
        check.is_not_in("billed", output_text(process))
    case_id = report.get("case_id")
    assert case_id, f"the first run names no CMS case: {report}"

    second_dir = tmp_path / "second"
    second_dir.mkdir()
    task = example_task("fast_forward_attachments.json", case_id=case_id, create_cms_case=False)
    for key in ("scan_upper", "scan_lower"):
        task.pop(key)
    process, report = run_task(run_exe, second_dir, task)
    assert process.returncode == SUCCESS, output_text(process)
    check.equal(report.get("status"), "ok", report.get("error"))
    check.equal(report.get("stopped_after"), "Attachments")
    check.equal(report.get("case_id"), case_id)
    steps = [line for line in output_text(process).splitlines() if "Workflow run: step" in line]
    if steps:
        # the log names a step by its name, MatchTeeth is "Matching"
        names = ("Segmentation", "Articulation", "Matching")
        again = [line for line in steps if any(line.rstrip().endswith(" " + name) for name in names)]
        check.is_false(again, f"done again: {again}")


@online
@pytest.mark.timeout(RUN_TIMEOUT)
def test_saved_case_refuses_scans(run_exe, tmp_path):
    # scans make a case of a NEW one only: beside a saved case they are refused, and the case is left as it was
    first_dir = tmp_path / "first"
    first_dir.mkdir()
    process, report = run_task(
        run_exe, first_dir,
        example_task(
            "fast_forward_segmentation.json", upload_result=True, case_status="IN_PROGRESS", charge_export=False))
    assert process.returncode == SUCCESS, output_text(process)
    case_id = report.get("case_id")
    assert case_id, f"the first run names no CMS case: {report}"

    second_dir = tmp_path / "second"
    second_dir.mkdir()
    task = example_task("fast_forward_segmentation.json", case_id=case_id, create_cms_case=False)
    process, report = run_task(run_exe, second_dir, task)
    assert process.returncode == FAILURE, output_text(process)
    check.is_in("scans are only for a NEW one", report.get("error", ""))


@online
@pytest.mark.timeout(RUN_TIMEOUT)
def test_fast_forward_up_to_attachments(run_exe, tmp_path):
    # the whole path a run takes on its own; the cloud steps answer differently from one request to the next, so only
    # the outcome is checked here, not the geometry
    process, report = run_task(run_exe, tmp_path, example_task("fast_forward_attachments.json"))
    assert process.returncode == SUCCESS, output_text(process)
    assert report is not None
    check.equal(report.get("status"), "ok", report.get("error"))
    check.equal(report.get("stopped_after"), "Attachments")
    assert_case_saved(tmp_path, report)


@online
@pytest.mark.timeout(RUN_TIMEOUT)
def test_fast_forward_builds_real_gingiva(run_exe, tmp_path):
    # technical.Gingiva.AllowRealGingiva puts Real Gingiva on the path: the run builds it after Matching, with no dialog
    process, report = run_task(run_exe, tmp_path, example_task("fast_forward_real_gingiva.json"))
    output = output_text(process)
    assert process.returncode == SUCCESS, output
    assert report is not None
    check.equal(report.get("status"), "ok", report.get("error"))
    check.equal(report.get("stopped_after"), "Attachments")
    steps = [line.split("Workflow run: step ", 1)[1].strip() for line in output.splitlines()
             if "Workflow run: step " in line]
    check.is_in("Real Gingiva", steps)
    if "Real Gingiva" in steps:
        index = steps.index("Real Gingiva")
        check.equal(steps[index - 1], "Matching")
        check.equal(steps[index + 1], "Final Position")
    check.is_not_in("Real Gingiva Create plugin enable", output)
    assert_case_saved(tmp_path, report)


@online
@pytest.mark.timeout(RUN_TIMEOUT)
def test_matching_service_without_upload(run_exe, tmp_path):
    # the run of the matching service, tried locally: up to MatchTeeth, the result kept in output_directory, the
    # cloud articulation left out of the path
    process, report = run_task(run_exe, tmp_path, example_task("matching_service_local.json"))
    assert process.returncode == SUCCESS, output_text(process)
    assert report is not None
    check.equal(report.get("status"), "ok", report.get("error"))
    check.equal(report.get("task"), "matching-service")
    check.equal(report.get("stopped_after"), "MatchTeeth")
    assert_case_saved(tmp_path, report)


@pytest.mark.timeout(300)
def test_mode_from_task(run_exe, tmp_path):
    # a mode of the console is a scenario too: both applications run it from a task, on the local configuration
    process, report = run_task(run_exe, tmp_path, example_task("console_save_ml.json"))
    assert process.returncode == SUCCESS, output_text(process)
    assert report is not None
    check.equal(report.get("status"), "ok", report.get("error"))
    check.equal(report.get("task"), "save")
    check.is_true(report.get("files"), "the report lists the ML pack it wrote")


@online
@pytest.mark.timeout(RUN_TIMEOUT)
def test_screenshots_from_task(si_exe_path, tmp_path):
    # the preview shots of every case of the folder - one here; the batch waits for the sign-in like any run
    process, report = run_task(si_exe_path, tmp_path, example_task("screenshots.json"))
    assert process.returncode == SUCCESS, output_text(process)
    assert report is not None
    check.equal(report.get("status"), "ok", report.get("error"))
    check.equal(report.get("task"), "screenshots")
    shots = [f for f in report.get("files", []) if f.endswith(".png")]
    check.greater(len(shots), 0, f"no shots among the files of the report: {report.get('files')}")
    for shot in shots:
        check.is_true((tmp_path / "output" / shot).is_file(), f"{shot} is listed in the report but not saved")


@online
@pytest.mark.timeout(RUN_TIMEOUT)
def test_screenshots_of_folder_without_cases_fails(si_exe_path, tmp_path):
    # a batch that took no shot has failed: the report says why, and the exit code is 1, as of a failed run
    empty = tmp_path / "no-cases"
    empty.mkdir()
    process, report = run_task(si_exe_path, tmp_path, example_task("screenshots.json", cases_root=str(empty)))
    assert process.returncode == FAILURE, output_text(process)
    assert report is not None
    check.equal(report.get("status"), "error")
    check.is_in("no .zip case files", report.get("error", ""))


def app_log_since(start: float) -> str:
    """Logs of the application written after `start`: a window application has no output to read them from."""
    logs = Path(tempfile.gettempdir()) / "MeshLib" / "Logs"
    files = sorted(p for p in logs.glob("MRLog_*.txt") if p.stat().st_mtime >= start)
    return "".join(p.read_text(encoding="utf-8", errors="replace") for p in files)


@online
@pytest.mark.timeout(3 * RUN_TIMEOUT)
def test_screenshots_of_cms_case(si_exe_path, tmp_path):
    # a saved case of the CMS is shot by its id: by default not locked, nothing written to the CMS; with lock_case
    # locked while it is shot and given back
    first_dir = tmp_path / "case"
    first_dir.mkdir()
    process, report = run_task(
        si_exe_path, first_dir,
        example_task(
            "fast_forward_segmentation.json", upload_result=True, case_status="IN_PROGRESS", charge_export=False))
    assert process.returncode == SUCCESS, output_text(process)
    case_id = report.get("case_id")
    assert case_id, f"the first run names no CMS case: {report}"

    for lock in (False, True):
        shots_dir = tmp_path / f"shots-lock-{lock}"
        shots_dir.mkdir()
        start = time.time()
        process, report = run_task(si_exe_path, shots_dir, cms_screenshots_task(case_ids=[case_id], lock_case=lock))
        assert process.returncode == SUCCESS, output_text(process)
        check.equal(report.get("status"), "ok", report.get("error"))
        shots = [f for f in report.get("files", []) if f.endswith(".png")]
        check.greater(len(shots), 0, f"no shots of CMS case {case_id}: {report}")
        check.is_true(all(case_id in shot for shot in shots), f"shots are not named by the case: {shots}")
        log = app_log_since(start)
        if log:
            check.equal("CMS Lock Case" in log, lock, f"lock_case {lock}")
            check.equal("CMS Unlock Case" in log, lock, f"lock_case {lock}")


@online
@pytest.mark.timeout(5 * RUN_TIMEOUT)
def test_reading_scenarios_take_cms_case(run_exe, tmp_path):
    # import-cases puts a case file into the CMS; save, alveolar-stats and collisions read it by its id as they read the
    # file, not locked unless lock_case asks
    imported = tmp_path / "import"
    imported.mkdir()
    case_file = (Path(__file__).parent / "cases" / "4_Matched.zip").resolve()
    process, report = run_task(
        run_exe, imported, {"scenario": "import-cases", "case": str(case_file), "output_status": "report.json"})
    assert process.returncode == SUCCESS, output_text(process)
    imported_cases = report.get("imported", [])
    assert imported_cases, f"nothing imported: {report}"
    case_id = imported_cases[0]["case_id"]

    for name, keys in (
        ("save", {"export_folder": "export", "lock_case": True}),
        ("alveolar-stats", {"out_file": "alveolar.json"}),
        ("collisions", {"export_folder": "export"}),
    ):
        folder = tmp_path / name
        folder.mkdir()
        process, report = run_task(
            run_exe, folder, {"scenario": name, "case_id": case_id, "output_status": "report.json", **keys})
        check.equal(process.returncode, SUCCESS, f"{name}: {output_text(process)}")
        check.is_not_none(report, f"{name}: no report")
        if report:
            check.equal(report.get("status"), "ok", f"{name}: {report.get('error')}")
