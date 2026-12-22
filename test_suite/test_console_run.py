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
