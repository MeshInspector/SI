# Autotests

## UI tests: C++, `source/SmileInspectorUiTests`

The UI scenarios - open a case, a new case, the workflow from segmentation to staging, Final Position, export -
are gtest tests in `source/SmileInspectorUiTests`. `SmileInspectorUiTests.exe` starts the real application and
runs the tests against it, all of them in one run of the application. The project is in `SmileInspector.sln`
only, Windows only.

Run it from the build folder, signed in to the application beforehand (it exits with code 3 when nobody is):

```bat
cd build\Release_x64
SmileInspectorUiTests.exe
SmileInspectorUiTests.exe --gtest_list_tests
SmileInspectorUiTests.exe --gtest_filter=*FinalPosition*
```

- Exit codes: 0 and 1 are gtest's own; 3 - the application did not initialize; 4 - its window was closed before
  the tests finished; 5 - the main thread did not run a command in 30 s (a native dialog nobody answers, a hang).
  On 5 the run ends at once, without the xml report: a command that timed out cannot be taken back, and run
  later it would write into the stack of a test that has moved on.
- The cases and the references are read from `test_suite/cases`; `SI_UI_TEST_CASES` points it elsewhere.
- The tests press the ribbon the Classic interface shows: with Lite chosen in the settings most of them fail on
  their first step.
- When a change to the final positions is meant, `SI_UI_TEST_WRITE_REFERENCES=1` makes a Final Position test
  write its reference in `test_suite/cases/ref_fipos` instead of comparing with it. Run only the tests the
  change is about, with `--gtest_filter`, and read the diff before committing.

## Python tests

What is left in python starts an executable with command line arguments and looks at what it wrote; nothing
runs inside the application any more.

`pip install -r .\test_suite\requirements.txt`, then from `test_suite`:

```bat
python -m pytest test_batch.py test_ui_links.py
```

`SI_APP_DIR` is the folder of `SmileInspectorApp.exe`, `..\build\Release_x64` by default.

## ML console tests (disabled by default)

Tests in `test_ml_console.py` are disabled by default to avoid long-running CLI scenarios in standard runs.
To enable and run them explicitly, set the environment variable `RUN_ML_CONSOLE_TESTS=1` and execute pytest for that file:

- Windows (PowerShell):
  `$env:RUN_ML_CONSOLE_TESTS = "1"; python -m pytest .\test_suite\test_ml_console.py -q`

- Windows (cmd):
  `set RUN_ML_CONSOLE_TESTS=1 && python -m pytest test_suite\test_ml_console.py -q`

- Linux/macOS (bash/zsh):
  `RUN_ML_CONSOLE_TESTS=1 python -m pytest test_suite/test_ml_console.py -q`

You can also combine with markers/selection, e.g.:
`RUN_ML_CONSOLE_TESTS=1 python -m pytest test_suite/test_ml_console.py -k "save or open" -q`

## Console run tests (disabled by default)

The keys of a task, the scenarios, the report and the exit codes are described on the public page
[Console applications](https://meshinspector.atlassian.net/wiki/external/ZDY1ZjliOGNkOGI2NGU3YThhNDdkNGE2YjAxMDJjMGI);
how a run goes inside, in [claude_md/console.md](../claude_md/console.md). Before the tests below, run
`SmileInspectorTests`: it covers what lies below the applications - the task reader, the arguments of a run, the rules
of the keys of cases and results, the loop over cases and the result of a run (`ConsoleTaskTest`), the steps of the
workflow that run with no dialog.

### Example tasks

`console_tasks/` holds tasks with a known outcome; each runs by hand as it is, its paths taken from its own folder and
its output written under `console_tasks/output` (ignored by git). The tasks that start from scans take the P7235 pair
of `scans`. Every task but `screenshots.json` runs the same through both executables; the application, which takes
no log level, names `log_level` of `console_save_ml.json` under `unknown_fields` of its report.

| File | Runs | Expected |
|---|---|---|
| `fast_forward_segmentation.json` | `fast-forward` up to Segmentation, a CMS case created | `0`, `stopped_after: Segmentation`, a `.zip` |
| `fast_forward_attachments.json` | `fast-forward` along the whole path, Segmentation to Attachments | `0`, `stopped_after: Attachments`, a `.zip` |
| `fast_forward_real_gingiva.json` | `fast-forward` to Attachments with Real Gingiva listed in `technical.Workflow.FastForward.Enabled.Orthodontical`, though the path of Next (`technical.Workflow.Path`) has none | `0`, Real Gingiva run between Matching and Final Position |
| `cloud_matching.json` | `fast-forward` up to Matching with the settings of a cloud run: a CMS case created, the result uploaded, no charge; the scans are local files | `0`, `stopped_after: MatchTeeth`, `case_id` of a case that is `DONE` |
| `cloud_attachments.json` | the same along the whole path, to Attachments | `0`, `stopped_after: Attachments`, `case_id` of a case that is `DONE` |
| `matching_service_local.json` | `matching-service` with its result kept in a folder: not uploaded, no charge, the cloud articulation left out. The case is still created in the CMS with its scans (the default of `matching-service`): the cloud AI works on a case of the CMS only | `0`, `stopped_after: MatchTeeth`, a `.zip` |
| `screenshots.json` | the preview shots of the one case in `console_tasks/screenshots_case` (the application only) | `0`, `status: ok`, the shots under `files` |
| `neg_stop_after_not_enabled.json` | `stop_after` a step not listed in `Enabled` | `1`, "is not in technical.Workflow.FastForward.Enabled" |
| `neg_stop_after_export.json` | `stop_after` a step with no automatic part | `1`, "has no automatic part" |
| `neg_unknown_scenario.json` | an unknown scenario | `2`, "Unknown scenario" |
| `console_save_ml.json` | the ML export (`save`), `no_sign_in` | `0`, the export under `output/console_save_ml` |

The same task through the application, with its window hidden, and through the console, with no window:

```bat
build\Release_x64\SmileInspectorApp.exe --task test_suite\console_tasks\matching_service_local.json
build\Release_x64\SmileInspectorConsole.exe --task test_suite\console_tasks\matching_service_local.json --log-level info
build\Release_x64\SmileInspectorApp.exe --task test_suite\console_tasks\screenshots.json
build\Release_x64\SmileInspectorConsole.exe --task test_suite\console_tasks\console_save_ml.json
```

`--log-level info` shows the steps (`Workflow run: step ...`). Check the exit code and `report.json` of each, not only
the log.

### Tests on those tasks

`test_console_run.py` runs the same files but the two `cloud_*.json`, which are run by hand, its output sent into a
temp folder, and checks the exit code and the report. It adds:

- the refusals made before sign-in: a parameter flag beside `--task`, an unknown `stop_after`, a missing `cases_root`,
  keys that contradict each other, a result that goes nowhere, `--import-cases`, `--export-for-ml`, `--alveolar-stats`
  given to the application;
- screenshots: a folder with no case, no shot taken and a case that does not open (code `1`), the look of the shots
  (size, background, no view cube), a `Size` that is too large (code `1`), shots of scans named by `caseName`;
- `save` and `alveolar-stats` of a folder with no case (code `1`), a case of `new` with a dot in its name, `reset` of a
  folder of cases, `export-cases` of a case file and of two files with one name, `fast-forward` saving a case file in
  place, a scan URL that fails, a mode run from a task, the report and the output folder checked before the run,
  Ctrl+Break (Windows);
- online: `new` of scans and of the NEW case it made - into a folder, to the CMS, exported by its id and then skipped
  as no longer NEW; a case of the CMS continued (`fast-forward` up to MatchTeeth saved `IN_PROGRESS`, then the same
  `case_id` on to Attachments without the steps already done); scans beside a saved case refused; screenshots of a
  case of the CMS with and without the lock, and into the case itself with `upload_result`; `save` /
  `alveolar-stats` / `collisions` of a case of the CMS by its id.

Every test but those of the screenshots and of Ctrl+Break runs twice, `[app]` and `[console]`; a few that check one
executable only - a batch flag given to the application, `--log-level` over a task, a folder of configs - run once. They are not run in
CI:

- `RUN_CONSOLE_RUN_TESTS=1` - the checks of the arguments and the local runs, no network;
- `RUN_CONSOLE_RUN_ONLINE=1` as well - the runs that sign in: they use the session the application saved (sign in
  once in its window) and create cases in the CMS of that account, so run them signed in to dev. About 16 minutes
  for both executables.

The paths of the executables are relative to the folder the tests start from: `SI_APP_DIR` (default
`..\build\Release_x64`) and `SI_CLI_APP_DIR` (default `..\build\Release_x64_console`). In a local build the console
lies beside the application, so start from `source` and point both at the build:

```bat
cd source
set SI_CLI_APP_DIR=..\build\Release_x64
set RUN_CONSOLE_RUN_TESTS=1
set RUN_ML_CONSOLE_TESTS=1
set RUN_CONSOLE_RUN_ONLINE=1
python -m pytest ..\test_suite\test_console_run.py ..\test_suite\test_ml_console.py -q
```

`-k console` or `-k app` runs one executable only.

### Comparing results

A saved case is a `.zip`: unpack both and compare the files byte for byte. `Root.json` differs by its creation time
and the UUIDs; the meshes must not. The ML export of `save` is byte-identical between builds and between the two
executables, `alveolar-stats` within float rounding (1e-4). The `.zip` of a scenario from the application and from the
console compare the same way.

**Cloud AI is not deterministic.** Segmentation, articulation and AI Final Position are answered by cloud services, and
a service may answer the same input slightly differently from one request to the next (a few micrometres, a different
count of contacts); everything after it then differs by as much. To compare two builds, or the two executables, every
cloud step of the run must get the same answer both times:

- Segmentation has a local cache: `technical.SegmentationCache.cacheFolderPath` (default `C:\segmentationCache`) is
  used when that folder exists - create it, the first run fills it, the next ones read their answer from it.
- Articulation and AI Final Position have none: take them out of the run in the `config` of the task
  (`"Enabled.Orthodontical": [ "Segmentation", "MatchTeeth" ]`, as `matching_service_local.json` does), or compare
  runs that got the same answer - the log has the articulation under `Articulation report`.

The tests in `test_console_run.py` check only the outcome of a run, so they do not depend on this.

### Side effects

A run with `create_cms_case` or `upload_result` - `import-cases` and `matching-service` have both by default - changes
cases in the CMS of the account it signs in to: test on dev, and note the case ids the report gives.
