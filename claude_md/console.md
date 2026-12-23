# Console run: how a run goes

One mechanism runs a task in both applications: `SmileInspectorApp --task <task.json>` in a hidden window and
`SmileInspectorConsole --task <task.json>` without one. They differ only in the host of the run (`RunHost`) and in
how it waits for the account. The keys of a task and of each scenario are in the README, section "Headless console
run"; this page is how a run goes through them.

A run is given by a task: the scenario is its `scenario` key, the parameters are its keys. `--run <scenario>` with
parameter flags is the older form, kept as an alias for callers that still pass flags; it is read into the same
`RunRequest`. A parameter flag beside `--task` is refused. `--screenshots <dir>` is an alias of the `screenshots`
scenario with `cases_root`.

Code: `source/DataModelUtils/Console/` (`ConsoleRun.*`, `ConsoleScenario.*`, `ConsoleTask.*`, the scenarios), the
hosts in `SmileInspectorApp/ConsoleRunMode.cpp` and `SmileInspectorConsole/RunScenarioMode.cpp`.

## The run from start to end

```
 task.json (--task)        [alias: --run <scenario> + flags]
        |
        v
 finishRunArgs -> checkRunRequest -----------------------------+ refused: report output_status, exit 2
        |          - scenario is in the registry                |
        |          - sTakeCases: case keys against the          |
        |            scenario's caseInput() -> params.cases     |
        |          - scenario->validate( params )               |
        |          - no_sign_in without tokens                  |
        |                                                       |
        +-- no_sign_in -> turnOffWebAuthorization()             |
        v                                                       |
 host: setRunHost{ beforeWorkflow, exit }                       |
        |                                                       |
        +-- with account ----> sign-in + configuration of the --+ sign-in refused -> exit 3
        |                      account (whenAccountReady,       | configuration did not come -> exit 1 / 3
        |                      up to 5 min)                     |
        +-- without account -> at once (console) /              |
        |                      once the window is initialized   |
        v                                                       |
 startRun                                                       |
        |  - cases_root -> its *.zip into params.cases          | no folder -> exit 1
        |  - with account: sAuthorizeHeadless                   | -> exit 3
        |  - RunContext( params, caseInput, host )              |
        v                                                       |
 scenario->run( ctx )                                           |
        |   for each case (runOverCases):                       |
        |     ctx.openCase( source )                            |
        |     work of the scenario on the open case             |
        |     ctx.closeCase()  -> lock given back               |
        v                                                       v
 ctx.succeed / ctx.fail / failOnHungWork                      endRun
        |                                                       - report, exit( code )
        v
 finish_ (the single exit)
   - case_id into the report
   - report output_status, log line
   - safety net: unlock the lock the run still holds
   - close the case if open
   - host.exit( code )
```

Exit codes: 0 success, 1 failure, 2 wrong arguments, 3 authorization failed, 4 not completed (crash or abnormal
exit).

## Hosts

| | `SmileInspectorApp` | `SmileInspectorConsole` |
|---|---|---|
| main thread | loop of the hidden window (real GL context) | `ConsoleTask::Loop`: a queue drained while the console waits for its work |
| who installs its loop | `ViewerSetup`, through `AppUtils::ViewerSetupBase` | `ConsoleTask::Loop`, made in `main` |
| configuration files | those of the application | `GeneralConfig.json`, then `SmileInspectorConsoleConfig.json` over it (`--config-dir`) |
| `beforeWorkflow` | 2 s for window, DPI and ribbon to settle | none |
| `exit` | ends the process with the code | nothing: the loop ends on `runExitCode()` |
| sign-in | the application signs in with the session of the arguments (`setStartupSession`), then `whenAccountReady` | `startSignInWithConfiguration`, then `whenAccountReady` |
| without account | `whenAccountReady` waits only for the application to initialize | `startRun` is posted to the loop at once |

The main thread is not a parameter of a run. Its loop is installed once per process (`Threading::installMainLoop`), and
every scenario, service and workflow step reaches it through `Threading::MainThread` (`post`, `runAndWait`) or
`Threading::runInBackground`, the same in both applications. A command posted before the loop is installed is a
`fatalError`, so each host makes its `ViewerSetup` or `ConsoleTask::Loop` before it schedules a run. More in
[architecture.md](architecture.md).

`SmileInspectorConsoleConfig.json` holds only what differs in the console. A key both applications share, such as the
clean-up of new scans (`technical.personal.InitialScansCleanUp`), stays in `GeneralConfig.json` alone.

## With an account and without (`no_sign_in`)

| | with account | without account |
|---|---|---|
| check | tokens and email checked (`checkSession`) | tokens, email, `case_id`, `case_ids` refused |
| sign-in | refresh, access or service token, then the rights of the account | web authorization off for the process |
| configuration | files of the account from the configuration service, or its cache; a required file that fails ends the run, exit 1 | local: `config` of the task, the cache |
| waits before the scenario | configuration and rights, up to 5 min | console nothing, window its initialization |
| cases | case files, `cases_root`, `case_id`, `case_ids` | case files and `cases_root` |
| libraries | fast-forward and matching-service wait for those their steps need, up to 5 min | the same |
| CMS | open, lock, save the result, status, charge | none |

## The run context

`RunContext` is made by `startRun`, one per run. A scenario is stateless and registered once; whatever lives for the
run lives in the context:

- `params()`: keys of the run, `cases` already resolved into `CaseSource { file | cmsId }`, and `lockCases`;
- `openCase` / `closeCase`: open and close a case; the lock the run took is held in `heldLock_`;
- `afterHostSettles`: wait for the host before drawing or running steps;
- `runFastForwardUntil`: workflow steps, after the libraries they need;
- `storeResult`, `uploadCaseScansToCms`, `finalizeCmsExport`: the result of a run;
- `report()`: fields of the report; `succeed`, `fail` and `failOnHungWork` end the run through `finish_`.

## Cases a scenario takes

`IConsoleScenario::caseInput()` declares them, and `checkRunRequest` checks the case keys against it before sign-in.
The keys are the same for every scenario: `case`, `cases_root`, `case_id`, `case_ids`, `lock_case`.

| scenario | cases | of the CMS | writes to the CMS |
|---|---|---|---|
| `new` | none | - | - |
| `open`, `reset` | one | case file only | - |
| `import-cases` | many | case files only | puts the files into the CMS itself |
| `collisions` | one | file or `case_id` | no |
| `save`, `alveolar-stats` | many | files and ids | no |
| `screenshots` (window only) | many | files and ids | no |
| `fast-forward`, `matching-service` | at most one, or scans | file or `case_id` | yes |

A case is locked when the scenario writes to the CMS (`lock_case: false` is refused then) or when `lock_case` asks.

## Opening a case

```
 case file   -> openCaseSync( file ) on the main thread; work goes on from the first step with work left

 case of CMS -> worker: getCaseInfo( id )
     status not NEW -> openCaseFromServerSync( ignoreLock = !lockCases )
                       - lock if asked, download, merge the revisions of other people
                       - the merge is written to the server only while holding the lock
                       - scans beside it are refused
                       its status and type are kept; work goes on from the first step with work left
     NEW, scenario builds no case -> error: no saved case to open
     NEW, fast-forward / matching-service -> lockCase, case made of the scans of the CMS
                       (or of upper_scan / lower_scan), type ModelPreparation
  -> main thread: the lock the run took becomes heldLock_; for a scenario that writes to the CMS a lock the
     account already held counts as the run's too, so it is given back at the end
```

## The scenario

- One case: the mode opens it through the context, does its work, and the case closes.
- Many cases: `runOverCases` opens a case, does the work, closes it and posts the next one, so the stack does not
  grow; the tally is `CaseTally { ok, skipped, failed }`.
- Workflow (`fast-forward`, `matching-service`): `runFastForwardUntil( stopAfter )`, waiting for libraries, then
  `afterHostSettles`, `Workflow::runSteps`, and `storeResult`.

## Result, status and the end

```
 storeResult
   export_folder -> the case saved into the folder
   upload_result / case of CMS -> finalizeCmsExport on a worker:
       - case saved to the CMS
       - status = case_status (DONE where not given; IN_PROGRESS for a case a later run goes on with)
       - charge when charge_export
       - unlock when the lock is the run's on this case
       - link to the case into the report

 closeCase
   - CaseManagement::closeCase( false )
   - the lock the run still holds given back on a worker

 finish_ (whatever the end, once)
   - report output_status { status, error, files, ... } and the log line
   - a lock the run still holds is given back
   - the case is closed unless work hangs on it
   - host.exit( code ): the window ends the process; the console loop sees the code and stops the background
     (work that hangs: the process ends without destructors)
```
