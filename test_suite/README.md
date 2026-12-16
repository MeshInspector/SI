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

`console_tasks/` holds examples of `task.json`; each runs by hand as it is, its paths taken from its own folder and its
output written under `console_tasks/output` (ignored by git):

```bat
build\Release_x64\SmileInspectorApp.exe --task test_suite\console_tasks\matching_service_local.json
build\Release_x64\SmileInspectorConsole.exe --task test_suite\console_tasks\console_save_ml.json
build\Release_x64\SmileInspectorApp.exe --task test_suite\console_tasks\screenshots.json
```

`screenshots.json` takes the shots of the one case in `console_tasks/screenshots_case`.

`test_console_run.py` runs the same files, its output sent into a temp folder, and checks the exit code and
`report.json`. The keys, the report and the exit codes are described on the Confluence page "Console applications:
types, scenarios, task.json and testing". They are not run in CI.

- `RUN_CONSOLE_RUN_TESTS=1` - the checks of the arguments, refused before the application signs in.
- `RUN_CONSOLE_RUN_ONLINE=1` as well - the runs: they use the session the application saved (sign in once in its
  window) and create cases in the CMS of that account, so run them signed in to dev.

`$env:RUN_CONSOLE_RUN_TESTS = "1"; $env:RUN_CONSOLE_RUN_ONLINE = "1"; python -m pytest .\test_suite\test_console_run.py -q`
