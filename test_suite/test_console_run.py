"""Examples of `--run` and its task.json: each test runs a task of console_tasks/ and reads its report. A scenario of
the workflow and a batch mode alike run through both SmileInspectorApp and SmileInspectorConsole.

The tasks in console_tasks/ run by hand as they are (`SmileInspector --task test_suite/console_tasks/<name>.json`,
output under console_tasks/output); a test takes the same file and sends its output into a temp folder. The
public page "Console applications" describes the keys, the report and the exit codes:
https://meshinspector.atlassian.net/wiki/external/ZDY1ZjliOGNkOGI2NGU3YThhNDdkNGE2YjAxMDJjMGI
These are examples to start from, not part of CI; test_suite/README.md says how to run them.

Disabled by default:
- RUN_CONSOLE_RUN_TESTS=1 turns on the checks of the arguments, made before the application signs in, and the local
  runs, which need no network;
- RUN_CONSOLE_RUN_ONLINE=1 also turns on the runs that sign in: they need the session the application saved (sign in once in the
  window) and create cases in the CMS of that account - run them on dev.
"""
import http.server
import json
import os
import re
import shutil
import signal
import subprocess
import tempfile
import threading
import time
import zipfile
from pathlib import Path

import pytest
import pytest_check as check
from PIL import Image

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
PATH_KEYS = ("scan_upper", "scan_lower", "upper_scan", "lower_scan", "case", "cases_root")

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
    (dict(cms_screenshots_task(upload_result=True), cases_root="screenshots_case"), "give case_id or case_ids"),
    (cms_screenshots_task(case_ids=["1"], upload_result=True, lock_case=False), "lock_case cannot be false"),
], ids=["no-output", "id-and-ids", "no-sign-in", "empty-id", "lock-without-case", "upload-of-file",
        "upload-without-lock"])
def test_screenshots_of_cms_cases_refused(si_exe_path, tmp_path, task, error):
    task = {key: value for key, value in task.items() if value is not None}
    if "cases_root" in task:
        task["cases_root"] = str((TASKS_DIR / task["cases_root"]).resolve())
    process, report = run_task(si_exe_path, tmp_path, task)
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    assert report is not None, "a refused task still writes its report"
    check.is_in(error, report.get("error", ""))


@pytest.mark.timeout(300)
@pytest.mark.parametrize("case_name, named", [(None, "console_run"), ("P1", "P1"), ("P/1", "P_1")],
                         ids=["default", "given", "not-for-file"])
def test_screenshots_of_scans_named_by_run(si_exe_path, tmp_path, case_name, named):
    # a case of local scans has no id: its shots go by the name of the run, made fit for a file
    scans_dir = Path(__file__).parent / "scans"
    task = cms_screenshots_task(no_sign_in=True, scan_upper=str(scans_dir / "P7235_upper.ctm"),
                                scan_lower=str(scans_dir / "P7235_lower.ctm"))
    if case_name:
        task["caseName"] = case_name
    process, report = run_task(si_exe_path, tmp_path, task)
    assert process.returncode == SUCCESS, output_text(process)
    shots = [path.name for path in (tmp_path / "output").rglob("*.*")]
    assert shots, f"no shots: {report}"
    for shot in shots:
        check.is_in(f"_{named}_", shot)


@pytest.mark.timeout(180)
def test_screenshots_without_any_shot_fail(si_exe_path, tmp_path):
    # the only case does not open: nothing is shot, and the report says why
    process, report = run_task(si_exe_path, tmp_path, cms_screenshots_task(
        no_sign_in=True, scan_upper=str(tmp_path / "missing.stl")))
    assert process.returncode == FAILURE, output_text(process)
    assert report is not None
    check.equal(report.get("status"), "error")
    check.is_in("case creation failed", report.get("error", ""))
    check.is_in("case creation failed", report.get("warning", ""))


@pytest.mark.timeout(300)
def test_screenshots_fail_with_any_of_cases(si_exe_path, tmp_path):
    # a case that does not open fails the run as in every other scenario; the others are shot all the same
    cases = tmp_path / "cases"
    cases.mkdir()
    shutil.copy(next((TASKS_DIR / "screenshots_case").glob("*.zip")), cases / "good.zip")
    (cases / "bad.zip").write_bytes(b"not a case")
    process, report = run_task(si_exe_path, tmp_path, cms_screenshots_task(no_sign_in=True, cases_root=str(cases)))
    assert process.returncode == FAILURE, output_text(process)
    check.is_in("1 of 2 cases failed: bad:", report.get("error", ""))
    check.equal(report.get("cases"), {"ok": 1, "skipped": 0, "failed": 1})
    check.greater(len(list((tmp_path / "output").glob("*.png"))), 0, "the good case was not shot")


def colors_of(image, box) -> list:
    return [color for _, color in image.crop(box).getcolors(maxcolors=1 << 24)]


@pytest.mark.timeout(300)
@pytest.mark.parametrize("size", [None, (500, 900)], ids=["default", "tall"])
def test_screenshots_look(si_exe_path, tmp_path, size):
    # the size is of the config, not of the window, and the jaw fits it; the ground is of our theme, whatever theme the
    # user has saved; no view cube in the lower right corner, where nothing of the jaw reaches from above and below
    task = cms_screenshots_task(no_sign_in=True, cases_root=str(TASKS_DIR / "screenshots_case"))
    if size:
        settings = {"PreviewScreenshots": {"Size": list(size)}}
        task["config"] = {"technical": {"Plugins": {"Save": settings}}}
    process, report = run_task(si_exe_path, tmp_path, task)
    assert process.returncode == SUCCESS, output_text(process)
    shots = [path for name in ("Top", "Bottom") for path in (tmp_path / "output").glob(f"{name}_*.png")]
    assert shots, f"no shots from above or below: {report}"
    ground = [(238, 240, 245)]
    for shot in shots:
        with Image.open(shot) as file:
            image = file.convert("RGB")
        width, height = image.size
        check.equal(image.size, size or (1920, 1080), shot.name)
        check.equal(colors_of(image, (3, 3, 4, height - 3)), ground, f"left edge of {shot.name}")
        check.equal(colors_of(image, (width - 4, 3, width - 3, height - 3)), ground, f"right edge of {shot.name}")
        check.equal(colors_of(image, (width - 60, height - 145, width - 10, height - 60)), ground,
                    f"corner of {shot.name}")


@pytest.mark.timeout(300)
@pytest.mark.parametrize("size", [[40000, 200], [8192, 8192]], ids=["side", "area"])
def test_screenshots_of_too_large_size_fail(si_exe_path, tmp_path, size):
    # more than the GPU takes gave empty pictures and a successful run
    settings = {"PreviewScreenshots": {"Size": size}}
    process, report = run_task(si_exe_path, tmp_path, cms_screenshots_task(
        no_sign_in=True, cases_root=str(TASKS_DIR / "screenshots_case"),
        config={"technical": {"Plugins": {"Save": settings}}}))
    assert process.returncode == FAILURE, output_text(process)
    check.is_in("no screenshot written", report.get("error", ""))
    check.equal(list((tmp_path / "output").glob("*.png")), [])


@pytest.mark.timeout(300)
@pytest.mark.parametrize("scenario", ["save", "alveolar-stats"])
def test_folder_without_cases_fails(run_exe, tmp_path, scenario):
    empty = tmp_path / "no-cases"
    empty.mkdir()
    task = {"scenario": scenario, "no_sign_in": True, "cases_root": str(empty), "output_status": "output/report.json"}
    if scenario == "save":
        task["export_folder"] = "output/ml"
    process, report = run_task(run_exe, tmp_path, task)
    assert process.returncode == FAILURE, output_text(process)
    check.is_in("no case to work on", report.get("error", ""))


@pytest.mark.timeout(300)
def test_new_case_keeps_name_with_dot_and_has_no_teeth(run_exe, tmp_path):
    # what follows the last dot is part of the name, not an extension; scans have no teeth to collide
    scans_dir = Path(__file__).parent / "scans"
    made = tmp_path / "made"
    made.mkdir()
    process, report = run_task(run_exe, made, {
        "scenario": "new", "no_sign_in": True, "scan_upper": str(scans_dir / "P7235_upper.ctm"),
        "scan_lower": str(scans_dir / "P7235_lower.ctm"), "out_dir": "output", "caseName": "case 1.1",
        "patient_first": "a", "patient_last": "b", "output_status": "report.json"})
    assert process.returncode == SUCCESS, output_text(process)
    check.equal(report.get("caseName"), "case 1.1")
    case = made / "output" / "case 1.1.zip"
    assert case.is_file(), f"saved: {[p.name for p in (made / 'output').iterdir()]}"

    process, report = run_task(run_exe, tmp_path, {
        "scenario": "collisions", "no_sign_in": True, "case": str(case), "export_folder": "export",
        "output_status": "report.json"})
    assert process.returncode == FAILURE, output_text(process)
    check.is_in("no teeth", report.get("error", ""))



def case_types_in(case: Path) -> dict:
    """Types a case file holds: "case", caseType of its card in Root.json, and "revision", CaseType of each revision."""
    found = {"case": [], "revision": []}

    def walk(node):
        if isinstance(node, dict):
            for key, value in node.items():
                if key == "caseType" and isinstance(value, str):
                    found["case"].append(value)
                elif key == "CaseType" and isinstance(value, str):
                    found["revision"].append(value)
                walk(value)
        elif isinstance(node, list):
            for item in node:
                walk(item)
    with zipfile.ZipFile(case) as archive:
        for name in archive.namelist():
            if name.endswith(".json"):
                walk(json.loads(archive.read(name)))
    return found


@pytest.mark.timeout(300)
def test_new_case_of_scans_is_of_case_type_asked(run_exe, tmp_path):
    # caseType of the task is the type of a case made of local scans, of the case and of its revision
    scans_dir = Path(__file__).parent / "scans"
    process, report = run_task(run_exe, tmp_path, {
        "scenario": "new", "no_sign_in": True, "scan_upper": str(scans_dir / "P7235_upper.ctm"),
        "scan_lower": str(scans_dir / "P7235_lower.ctm"), "output_directory": "output", "caseName": "retainer",
        "caseType": "Retainer", "patientFirstName": "a", "patientLastName": "b", "output_status": "report.json"})
    assert process.returncode == SUCCESS, output_text(process)
    case = tmp_path / "output" / "retainer.zip"
    assert case.is_file(), f"saved: {[p.name for p in (tmp_path / 'output').iterdir()]}"
    types = case_types_in(case)
    assert types["case"] and types["revision"], f"types in the case file: {types}"
    check.equal(set(types["case"]), {"Retainer"}, f"types in the case file: {types}")
    check.equal(set(types["revision"]), {"Retainer"}, f"types in the case file: {types}")


@pytest.mark.timeout(300)
def test_new_case_of_scans_of_model_preparation_has_revision_of_default_type(run_exe, tmp_path):
    # ModelPreparation is the type of the case, as a card of the service; its revision is of technical.NewCase.defaultType
    scans_dir = Path(__file__).parent / "scans"
    process, report = run_task(run_exe, tmp_path, {
        "scenario": "new", "no_sign_in": True, "scan_upper": str(scans_dir / "P7235_upper.ctm"),
        "scan_lower": str(scans_dir / "P7235_lower.ctm"), "output_directory": "output", "caseName": "prepared",
        "caseType": "MODEL_PREPARATION", "patientFirstName": "a", "patientLastName": "b",
        "config": {"technical.NewCase.defaultType": "Veneer"}, "output_status": "report.json"})
    assert process.returncode == SUCCESS, output_text(process)
    case = tmp_path / "output" / "prepared.zip"
    assert case.is_file(), f"saved: {[p.name for p in (tmp_path / 'output').iterdir()]}"
    types = case_types_in(case)
    check.equal(set(types["case"]), {"ModelPreparation"}, f"types in the case file: {types}")
    check.equal(set(types["revision"]), {"Veneer"}, f"types in the case file: {types}")


@pytest.mark.timeout(180)
@pytest.mark.parametrize("extra, expected", [
    ({"caseType": "Braces"}, "is not a type of case"),
    ({"caseType": "NoSuchType"}, "is not a type of case"),
    ({"caseType": "Retainer", "scan_upper": None, "scan_lower": None, "cases_root": "."},
     "case made of local scans"),
    ({"caseType": "Retainer", "scan_upper": None, "scan_lower": None}, "requires a case"),
], ids=["braces", "unknown", "beside-case-file", "no-case"])
def test_case_type_is_refused(run_exe, tmp_path, extra, expected):
    scans_dir = Path(__file__).parent / "scans"
    task = {
        "scenario": "new", "no_sign_in": True, "scan_upper": str(scans_dir / "P7235_upper.ctm"),
        "scan_lower": str(scans_dir / "P7235_lower.ctm"), "output_directory": "output", "caseName": "refused",
        "patientFirstName": "a", "patientLastName": "b", "output_status": "report.json"}
    task.update(extra)
    task = {key: value for key, value in task.items() if value is not None}
    process, report = run_task(run_exe, tmp_path, task)
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    assert report is not None, "a refused task still writes its report"
    check.is_in(expected, report.get("error", ""))

class EmptyFileHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def log_message(self, *args):
        pass


@pytest.mark.timeout(180)
@pytest.mark.parametrize("file_name, error", [
    ("upper", "cannot determine format of the upper scan URL"),
    ("upper.stl", "downloaded upper scan is empty"),
], ids=["no-format", "empty"])
def test_failed_scan_url_is_named_without_query(run_exe, tmp_path, file_name, error):
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), EmptyFileHandler) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        address = f"http://127.0.0.1:{server.server_port}/{file_name}"
        process, report = run_task(run_exe, tmp_path, {
            "scenario": "new", "no_sign_in": True, "scan_upper": f"{address}?key=only-for-caller",
            "out_dir": str(tmp_path / "output"), "case_name": "x", "patient_first": "a", "patient_last": "b",
            "output_status": "report.json"})
        server.shutdown()
    assert process.returncode == FAILURE, output_text(process)
    assert report is not None
    check.is_in(error, report.get("error", ""))
    check.is_in(address, report.get("error", ""))
    check.is_not_in("only-for-caller", json.dumps(report))


OLD_REPORT = {"status": "ok", "task": "of an earlier run"}


def stats_task(**overrides) -> dict:
    """A run of a few seconds that needs no account and writes a file of its own."""
    case = Path(__file__).parent / "cases" / "4_Matched.zip"
    task = {"scenario": "alveolar-stats", "no_sign_in": True, "case": str(case), "out_file": "stats.json",
            "output_status": "report.json"}
    task.update(overrides)
    return task


@pytest.mark.timeout(180)
@pytest.mark.parametrize("key, flag, logs_steps", [
    (None, None, False), ("info", None, True), (None, "info", True), ("info", "error", False), ("error", "info", True),
])
def test_log_level_flag_wins_over_task(si_cli_exe_path, tmp_path, key, flag, logs_steps):
    task = stats_task(**({"log_level": key} if key else {}))
    process, report = run_task(si_cli_exe_path, tmp_path, task, ["--log-level", flag] if flag else [])
    assert process.returncode == SUCCESS, output_text(process)
    # MeshLib logs a few lines before the level is set
    check.equal("Console run: scenario" in output_text(process), logs_steps)
    check.is_not_in("unknown_fields", report)


@pytest.mark.timeout(180)
def test_no_sign_in_flag_wins_over_task(run_exe, tmp_path):
    # a case of the CMS is refused before anything signs in
    process, report = run_task(run_exe, tmp_path, {
        "scenario": "reset", "no_sign_in": False, "case_id": "1", "output_directory": "output",
        "output_status": "report.json"}, ["--no-sign-in"])
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    check.is_in("signs in nowhere", report["error"])


@pytest.mark.timeout(180)
def test_folder_of_configs_is_not_taken(si_cli_exe_path, tmp_path):
    # configs are those beside the executable, wherever it is started from
    process, report = run_task(si_cli_exe_path, tmp_path, stats_task(config_dir="missing"))
    assert process.returncode == SUCCESS, output_text(process)
    check.equal(report.get("unknown_fields"), {"task": ["config_dir"]})
    process = run_args(si_cli_exe_path, ["--task", tmp_path / "task.json", "--config-dir", tmp_path])
    check.equal(process.returncode, WRONG_ARGUMENTS)
    check.is_in("Unknown argument: --config-dir", output_text(process))


@pytest.mark.timeout(180)
@pytest.mark.parametrize("output_status", ["in_the_way/report.json", "folder", "task.json"],
                         ids=["file-for-folder", "folder-for-file", "task-itself"])
def test_report_that_cannot_be_written_is_refused(run_exe, tmp_path, output_status):
    (tmp_path / "in_the_way").write_text("a file", encoding="utf-8")
    (tmp_path / "folder").mkdir()
    task = stats_task(output_status=output_status)
    process, _ = run_task(run_exe, tmp_path, task)
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    check.is_false((tmp_path / "stats.json").exists(), "the scenario was run")
    check.is_true((tmp_path / "folder").is_dir())
    check.equal(json.loads((tmp_path / "task.json").read_text(encoding="utf-8")), task)


@pytest.mark.timeout(180)
def test_read_only_report_of_earlier_run_does_not_stay(run_exe, tmp_path):
    # removed or refused, as the system lets; never a success beside the old report
    old = tmp_path / "report.json"
    old.write_text(json.dumps(OLD_REPORT), encoding="utf-8")
    old.chmod(0o444)
    process, report = run_task(run_exe, tmp_path, stats_task())
    assert process.returncode in (SUCCESS, WRONG_ARGUMENTS), output_text(process)
    if process.returncode == SUCCESS:
        check.equal((report or {}).get("task"), "alveolar-stats")


@pytest.mark.timeout(180)
def test_report_that_cannot_be_removed_is_written_over(run_exe, tmp_path):
    # held open, a file is not removed on Windows, as one mounted into a container; it can still be written
    old = tmp_path / "report.json"
    old.write_text(json.dumps(OLD_REPORT), encoding="utf-8")
    with old.open(encoding="utf-8"):
        process, report = run_task(run_exe, tmp_path, stats_task())
    assert process.returncode == SUCCESS, output_text(process)
    check.equal((report or {}).get("task"), "alveolar-stats")


@pytest.mark.timeout(180)
def test_crashed_run_leaves_no_report_of_earlier_one(run_exe, tmp_path):
    # a value of a wrong type ends the process while the configuration is loaded
    (tmp_path / "report.json").write_text(json.dumps(OLD_REPORT), encoding="utf-8")
    process, report = run_task(run_exe, tmp_path, stats_task(
        config={"technical.Workflow.FastForward.Enabled.Orthodontical": 5}))
    assert process.returncode != SUCCESS, output_text(process)
    assert report != OLD_REPORT


@pytest.mark.timeout(180)
def test_output_directory_that_cannot_be_made_is_refused(run_exe, tmp_path):
    (tmp_path / "in_the_way").write_text("a file", encoding="utf-8")
    case = Path(__file__).parent / "cases" / "4_Matched.zip"
    process, report = run_task(run_exe, tmp_path, {
        "scenario": "reset", "no_sign_in": True, "case": str(case), "output_directory": "in_the_way/out",
        "output_status": "report.json"})
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    assert report is not None, "a refused task still writes its report"
    check.is_in("cannot create output directory", report.get("error", ""))
    check.is_in("in_the_way/out", report.get("error", ""))


@pytest.mark.timeout(300)
def test_report_lists_only_files_of_its_run(run_exe, tmp_path):
    # the output is not cleaned: what an earlier run left stays there and is not named, what is written over is
    output = tmp_path / "output"
    output.mkdir()
    hour_ago = time.time() - 3600
    for name in ("earlier.zip", "source.zip"):
        (output / name).write_bytes(b"of an earlier run")
        os.utime(output / name, (hour_ago, hour_ago))
    source = tmp_path / "source.zip"
    shutil.copy(Path(__file__).parent / "cases" / "4_Matched.zip", source)
    process, report = run_task(run_exe, tmp_path, {
        "scenario": "export-cases", "no_sign_in": True, "case": str(source), "output_directory": "output",
        "output_status": "report.json"})
    assert process.returncode == SUCCESS, output_text(process)
    check.is_in("source.zip", report.get("files", []))
    check.is_not_in("earlier.zip", report.get("files", []))
    check.equal((output / "earlier.zip").read_bytes(), b"of an earlier run")


def start_console(exe, folder: Path, task: dict) -> subprocess.Popen:
    """A run Ctrl+Break may be sent to; no keyboard, so it asks nothing."""
    task_file = folder / "task.json"
    task_file.write_text(json.dumps(task), encoding="utf-8")
    return subprocess.Popen(
        [str(exe), "--task", str(task_file)], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL, creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)


@pytest.mark.skipif(os.name != "nt", reason="the console event of Windows")
@pytest.mark.timeout(120)
def test_second_ctrl_break_ends_console_at_once(si_cli_exe_path, tmp_path):
    # the download never ends: the first event waits for the case, the second must not wait for the busy worker
    asked, release = threading.Event(), threading.Event()

    class SilentHandler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            asked.set()
            release.wait(100)

        def log_message(self, *args):
            pass

    (tmp_path / "report.json").write_text(json.dumps(OLD_REPORT), encoding="utf-8")
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), SilentHandler) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        process = start_console(si_cli_exe_path, tmp_path, {
            "scenario": "new", "no_sign_in": True, "output_directory": "output", "output_status": "report.json",
            "scan_upper": f"http://127.0.0.1:{server.server_port}/upper.stl", **NEW_CASE_NAMES})
        try:
            assert asked.wait(60), "the scan was not asked for"
            # held down: it repeats itself, and that is not the second one
            for _ in range(8):
                process.send_signal(signal.CTRL_BREAK_EVENT)
                time.sleep(0.25)
            time.sleep(1.5)
            check.is_none(process.poll(), "the case in work is not waited for")
            process.send_signal(signal.CTRL_BREAK_EVENT)
            check.not_equal(process.wait(10), SUCCESS)
        finally:
            process.kill()
            release.set()
            server.shutdown()
    check.is_false((tmp_path / "report.json").exists(), "the report of an earlier run is left")


@pytest.mark.skipif(os.name != "nt", reason="the console event of Windows")
@pytest.mark.timeout(300)
def test_ctrl_break_stops_batch_after_case(si_cli_exe_path, tmp_path):
    cases = tmp_path / "cases"
    cases.mkdir()
    names = [f"case{number:02}" for number in range(20)]
    for name in names:
        shutil.copy(Path(__file__).parent / "cases" / "4_Matched.zip", cases / f"{name}.zip")
    report_file = tmp_path / "report.json"
    process = start_console(si_cli_exe_path, tmp_path, {
        "scenario": "export-cases", "no_sign_in": True, "cases_root": str(cases), "output_directory": "output",
        "output_status": "report.json"})
    try:
        # written after each case
        deadline = time.time() + 100
        while not report_file.exists() and time.time() < deadline:
            time.sleep(0.02)
        assert report_file.exists(), "no case was done"
        process.send_signal(signal.CTRL_BREAK_EVENT)
        assert process.wait(60) == FAILURE
    finally:
        process.kill()
    report = json.loads(report_file.read_text(encoding="utf-8"))
    results = report.get("case_results", [])
    check.is_in(f"stopped on request: {len(results)} of {len(names)} cases done", report.get("error", ""))
    check.less(len(results), len(names))
    # every case begun is whole, none is begun after
    check.equal([(result["case"], result["status"]) for result in results],
                [(name, "ok") for name in names[:len(results)]])
    check.equal(sorted(path.stem for path in (tmp_path / "output").glob("*.zip")), names[:len(results)])


NEW_CASE_NAMES = {"caseName": "x", "patientFirstName": "a", "patientLastName": "b"}


@pytest.mark.timeout(180)
@pytest.mark.parametrize("name, overrides, dropped, error", [
    ("console_save_ml.json", {"scenario": "new", "output_directory": "output", **NEW_CASE_NAMES}, (),
     "new takes NEW cases"),
    ("console_save_ml.json", {"scenario": "new", "output_directory": "output", **NEW_CASE_NAMES}, ("case",),
     "new requires a case: give case_id, case_ids or scan_upper / scan_lower"),
    ("console_save_ml.json", {"scenario": "new", "scan_upper": "upper.stl", **NEW_CASE_NAMES}, ("case",),
     "result goes nowhere"),
    ("console_save_ml.json", {"scenario": "new", "scan_upper": "upper.stl", "create_cms_case": True, **NEW_CASE_NAMES},
     ("case",), "result cannot go to the CMS"),
    ("fast_forward_segmentation.json", {"upper_scan": "other.stl"}, (), "differ: give one of them"),
    ("console_save_ml.json", {"scenario": "reset", "case_id": "1", "no_sign_in": False}, ("case",),
     "result goes nowhere"),
    ("console_save_ml.json", {"scenario": "reset", "upload_result": True, "no_sign_in": False}, (),
     "needs a case there"),
    ("fast_forward_segmentation.json", {"case_id": "1", "lock_case": False, "upload_result": True},
     ("scan_upper", "scan_lower"), "its case is always locked"),
    ("fast_forward_segmentation.json", {"case": "../cases/4_Matched.zip"}, (),
     "scans are only for case made of them"),
    ("console_save_ml.json", {"scenario": "export-cases"}, (), "requires output_directory"),
], ids=["new-of-file", "new-of-nothing", "new-to-nowhere", "new-to-cms-without-sign-in", "two-pairs-of-scans",
        "cms-case-to-nowhere", "file-to-cms-without-record", "to-cms-unlocked", "file-and-scans", "export-to-nowhere"])
def test_run_keys_refused(run_exe, tmp_path, name, overrides, dropped, error):
    # a run takes any case in any scenario: only keys that contradict each other are refused, before signing in
    task = example_task(name, **overrides)
    for key in dropped:
        task.pop(key, None)
    process, report = run_task(run_exe, tmp_path, task)
    assert process.returncode == WRONG_ARGUMENTS, output_text(process)
    assert report is not None, "a refused task still writes its report"
    check.is_in(error, report.get("error", ""))


@pytest.mark.timeout(300)
def test_reset_of_folder_of_cases(run_exe, tmp_path):
    # any scenario goes over several cases: each saved into the output folder, the one that does not open told in the
    # report, the sources left as they were
    cases = tmp_path / "cases"
    cases.mkdir()
    source = Path(__file__).parent / "cases" / "4_Matched.zip"
    for name in ("a.zip", "c.zip"):
        shutil.copy(source, cases / name)
    (cases / "b.zip").write_bytes(b"not a case")
    process, report = run_task(run_exe, tmp_path, {
        "scenario": "reset", "no_sign_in": True, "cases_root": str(cases), "output_directory": "output",
        "output_status": "report.json"})
    assert process.returncode == FAILURE, output_text(process)
    check.is_in("1 of 3 cases failed: b:", report.get("error", ""))
    check.equal(report.get("cases"), {"ok": 2, "skipped": 0, "failed": 1})
    check.equal([(r["case"], r["status"]) for r in report.get("case_results", [])],
                [("a", "ok"), ("b", "error"), ("c", "ok")])
    for name in ("a.zip", "c.zip"):
        check.is_true((tmp_path / "output" / name).is_file(), f"{name} is not saved")
        check.equal((cases / name).read_bytes(), source.read_bytes(), f"{name} is changed")


@pytest.mark.timeout(300)
def test_export_cases_from_file(run_exe, tmp_path):
    # the case goes into the folder with its preview, the source is left as it was
    source = tmp_path / "source.zip"
    shutil.copy(Path(__file__).parent / "cases" / "4_Matched.zip", source)
    before = source.read_bytes()
    process, report = run_task(run_exe, tmp_path, {
        "scenario": "export-cases", "no_sign_in": True, "case": str(source), "output_directory": "output",
        "output_status": "report.json"})
    assert process.returncode == SUCCESS, output_text(process)
    check.equal(report.get("task"), "export-cases")
    assert_case_saved(tmp_path, report)
    check.is_true((tmp_path / "output" / "source.zip").is_file(), f"files: {report.get('files')}")
    check.equal(source.read_bytes(), before)


@pytest.mark.timeout(300)
def test_cases_of_one_name_are_not_mixed(run_exe, tmp_path):
    # two files of one name go to one folder: the second is an error, the first is not replaced by it
    source = Path(__file__).parent / "cases" / "4_Matched.zip"
    for folder in ("one", "two"):
        (tmp_path / folder).mkdir()
        shutil.copy(source, tmp_path / folder / "same.zip")
    process, report = run_task(run_exe, tmp_path, {
        "scenario": "export-cases", "no_sign_in": True, "case": str(tmp_path / "one" / "same.zip"),
        "cases_root": str(tmp_path / "two"), "output_directory": "output", "output_status": "report.json"})
    assert process.returncode == FAILURE, output_text(process)
    check.equal([r["status"] for r in report.get("case_results", [])], ["ok", "error"])
    check.is_in("output directory already has same.zip", report.get("error", ""))


@pytest.mark.timeout(300)
def test_fast_forward_in_place_keeps_comment(run_exe, tmp_path):
    # no output key: the case file is saved in place, its comment not replaced by the name of its folder
    source = Path(__file__).parent / "cases" / "4_Matched.zip"
    folder = tmp_path / "patient" / "case"
    folder.mkdir(parents=True)
    case_file = folder / "case.zip"
    shutil.copy(source, case_file)
    process, report = run_task(run_exe, tmp_path, {
        "scenario": "fast-forward", "no_sign_in": True, "case": str(case_file), "stop_after": "MatchTeeth",
        "output_status": "report.json",
        "config": {"technical.Workflow.FastForward.Enabled.Orthodontical": ["Segmentation", "MatchTeeth"]}})
    assert process.returncode == SUCCESS, output_text(process)
    check.not_equal(case_file.read_bytes(), source.read_bytes(), "the case is not saved")
    comments = []
    for path in (source, case_file):
        with zipfile.ZipFile(path) as case_zip:
            comments.append(re.findall(r'"comment"\s*:\s*"[^"]*"', case_zip.read("Root.json").decode("utf-8")))
    check.equal(comments[1], comments[0])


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
def test_fast_forward_does_not_split_segmentation(run_exe, tmp_path):
    # Articulation is listed first and gets its axes from the first jaw cut, yet both jaws are cut before it
    task = example_task(
        "fast_forward_segmentation.json",
        config={"technical.Workflow.FastForward.Enabled.Orthodontical": ["Articulation", "Segmentation"]})
    process, report = run_task(run_exe, tmp_path, task)
    output = output_text(process)
    assert process.returncode == SUCCESS, output
    check.equal(report.get("stopped_after"), "Segmentation")
    steps = [line.split("Workflow run: step ", 1)[1].strip() for line in output.splitlines()
             if "Workflow run: step " in line]
    check.equal(steps, ["Segmentation", "Articulation"])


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
    # Enabled lists Real Gingiva: the run builds it after Matching, with no dialog, though
    # technical.Workflow.Path does not have it and Next would not go through it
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
    # the run of the matching service with its result kept in output_directory, not uploaded: up to MatchTeeth, the
    # cloud articulation left out of the path. The case is still created in the CMS with its scans, as matching-service
    # does by default: the cloud AI works on a case of the CMS only, so a run with create_cms_case false would fail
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


# the account held the lock before the run, e.g. the cache service still sends files of the case: the run leaves it
HELD_BEFORE = "is already locked by current user"


def app_log_since(start: float) -> str:
    """Logs of the application written after `start`: a window application has no output to read them from."""
    logs = Path(tempfile.gettempdir()) / "MeshLib" / "Logs"
    files = sorted(p for p in logs.glob("MRLog_*.txt") if p.stat().st_mtime >= start)
    return "".join(p.read_text(encoding="utf-8", errors="replace") for p in files)


@online
@pytest.mark.timeout(4 * RUN_TIMEOUT)
def test_new_of_scans_and_of_cms_cases(run_exe, tmp_path):
    # scans become a NEW case of the CMS; its case file is made into a folder, the case left NEW, then into the case
    # itself, which goes IN_PROGRESS, is exported by its id and is no longer taken
    def run(folder: str, **keys):
        (tmp_path / folder).mkdir()
        return run_task(run_exe, tmp_path / folder, {"scenario": "new", "output_status": "report.json", **keys})

    scans_dir = Path(__file__).parent / "scans"
    process, report = run(
        "record", scan_upper=str(scans_dir / "P7235_upper.ctm"), scan_lower=str(scans_dir / "P7235_lower.ctm"),
        create_cms_case=True, caseName="console new", patientFirstName="CONSOLE", patientLastName="NEW")
    assert process.returncode == SUCCESS, output_text(process)
    case_id = report.get("case_id")
    assert case_id, f"no CMS case: {report}"

    # the local cache service hands uploaded scans over to the CMS after it has answered: wait until they are there
    for attempt in range(10):
        process, report = run(f"wait-{attempt}", case_id=case_id, output_directory="output")
        if "No jaw scans are found" not in report.get("error", ""):
            break
        time.sleep(3)

    for folder in ("local", "local-again"):
        process, report = run(folder, case_id=case_id, output_directory="output")
        assert process.returncode == SUCCESS, output_text(process)
        check.equal(report.get("files"), [f"case_si_{case_id}.zip"])
        assert_case_saved(tmp_path / folder, report)

    process, report = run("upload", case_ids=[case_id], upload_result=True)
    assert process.returncode == SUCCESS, output_text(process)
    check.equal(report.get("case_id"), case_id)
    # output_url is not checked: with the local cache service the file may not be in the CMS yet; the export opens it

    process, report = run("export", scenario="export-cases", case_id=case_id, output_directory="output")
    assert process.returncode == SUCCESS, output_text(process)
    check.is_in(f"case_si_{case_id}.zip", report.get("files", []))
    assert_case_saved(tmp_path / "export", report)

    process, report = run("taken", case_id=case_id, output_directory="output")
    assert process.returncode == FAILURE, output_text(process)
    check.is_in("status IN_PROGRESS, NEW is taken", report.get("error", ""))

    process, report = run(
        "both", scan_upper=str(scans_dir / "P7235_upper.ctm"), create_cms_case=True, upload_result=True,
        output_directory="output", caseName="console new", patientFirstName="CONSOLE", patientLastName="NEW")
    assert process.returncode == SUCCESS, output_text(process)
    check.not_equal(report.get("case_id"), case_id)
    assert_case_saved(tmp_path / "both", report)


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
            check.equal("CMS Unlock Case" in log, lock and HELD_BEFORE not in log, f"lock_case {lock}")


@online
@pytest.mark.timeout(4 * RUN_TIMEOUT)
def test_screenshots_go_to_cms_case(si_exe_path, tmp_path):
    # upload_result puts the shots into the Preview folder of the case, named as the window names them, and leaves the
    # status alone; output_directory is not needed, with it the same shots are in the folder too
    first_dir = tmp_path / "case"
    first_dir.mkdir()
    process, report = run_task(
        si_exe_path, first_dir,
        example_task(
            "fast_forward_segmentation.json", upload_result=True, case_status="IN_PROGRESS", charge_export=False))
    assert process.returncode == SUCCESS, output_text(process)
    case_id = report.get("case_id")
    assert case_id, f"the first run names no CMS case: {report}"

    for folder in (None, "output"):
        shots_dir = tmp_path / f"upload-{folder}"
        shots_dir.mkdir()
        task = cms_screenshots_task(case_id=case_id, upload_result=True, output_directory=folder)
        start = time.time()
        process, report = run_task(
            si_exe_path, shots_dir, {key: value for key, value in task.items() if value is not None})
        assert process.returncode == SUCCESS, output_text(process)
        check.equal(report.get("status"), "ok", report.get("error"))
        check.is_not_in("warning", report)
        check.is_not_in("unknown_fields", report)
        log = app_log_since(start)
        assert log, "no log of the run"
        uploaded = set(re.findall(rf"Preview/(\w+_{case_id}_[^\"\\?\n]+\.png)", log))
        check.greater(len(uploaded), 0, "no shot went to the Preview folder of the case")
        # locked while it is shot; given back when it closes, unless the account held the lock before the run
        check.is_in("CMS Lock Case", log)
        check.equal("CMS Unlock Case" in log, HELD_BEFORE not in log)
        check.is_not_in("CMS Case Set Status", log)
        check.is_not_in(f"case_si_{case_id}.zip", log.split("PreviewScreenshots: capturing")[-1])
        shots = {Path(f).name for f in report.get("files", [])}
        check.equal(shots, uploaded if folder else set())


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
