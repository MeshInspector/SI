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
        |          - sTakeCases: keys over the scenario's       |
        |            settings() -> params.settings, cases       |
        |          - scenario->validate( params )               |
        |          - no_sign_in without tokens                  |
        |  - old report removed, new one proved writable        |
        |  - output_directory made                              |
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
        |  - cases_root -> its *.zip into params.cases          | unreadable folder -> exit 1
        |  - with account: sAuthorizeHeadless                   | -> exit 3
        |  - RunContext( params, host )                         |
        v                                                       |
 scenario->run( ctx )                                           |
        |   for each case, one that fails stops no other:       |
        |     ctx.openCase( source ) -> skipped by status       |
        |     ctx.prepareCase                                   |
        |     action of the scenario on the open case           |
        |     ctx.storeResult                                   |
        |     ctx.closeCase()  -> lock given back               |
        v                                                       v
 ctx.succeed / ctx.fail / failOnHungWork                      endRun
        |                                                       - report, exit( code )
        v
 finish_ (the single exit)
   - report output_status, log line
   - safety net: unlock the lock the run still holds
   - close the case if open
   - host.exit( code )
```

Exit codes: 0 success, 1 failure, 2 wrong arguments, 3 authorization failed, 4 not completed (crash or abnormal
exit).

The places the result goes to are checked before sign-in and the first step (`sPrepareOutput`): a report that cannot
be written, one whose path is the task, the case or a scan, and an `output_directory` that cannot be made are refused
with code 2. A report that could not be written at the end is an error of the log only: the result is there, and a
failure would have the caller run it again. The report of an earlier run is gone before the configuration is loaded, so
a run that crashed or was killed leaves none - or an empty file, where the report cannot be removed but can be
written, as one mounted into a container. Nothing else is removed from `output_directory`:
what earlier runs left there stays, and `files` of the report names only what was written since this run started.

Ctrl+C on Windows (`sOnCtrlEvent` of the console; Ctrl+Break is the same):

- A case is in work: the console asks, and the run goes on meanwhile; the log on the screen is silent till the
  answer, for 30 s at most, the log file is whole. `F` - `stopAfterCase()`: the case is finished,
  stored and unlocked, no other is started, and the run ends with code 1 and a report that says how many are done; with
  no case left it ends as usual. `K` or a second Ctrl+C ends the process at once. Any other key: the run goes on.
- No keyboard to answer from (a service, a script, CI): the first one is `F`, the second is `K`.
- No case in work, or the window of the console is closed: the process ends at once.

Ended at once it is as a crash: code 0xC000013A, the case in work stays locked in the CMS, and the report is what the
cases done before it left (written after each case: `status: error`, "interrupted after ..."); a run of one case leaves
none. That takes
`TerminateProcess`: the default handler hangs in the destructors that wait for background tasks. On Linux Ctrl+C always
ends the process at once.

## Hosts

| | `SmileInspectorApp` | `SmileInspectorConsole` |
|---|---|---|
| main thread | loop of the hidden window (real GL context) | `ConsoleTask::Loop`: a queue drained while the console waits for its work |
| who installs its loop | `ViewerSetup`, through `AppUtils::ViewerSetupBase` | `ConsoleTask::Loop`, made in `main` |
| configuration files | those of the application | `GeneralConfig.json`, then `SmileInspectorConsoleConfig.json` over it |
| `beforeWorkflow` | 2 s for window, DPI and ribbon to settle | none |
| `exit` | ends the process with the code | nothing: the loop ends on `runExitCode()` |
| sign-in | the application signs in with the session of the arguments (`setStartupSession`), then `whenAccountReady` | `startSignInWithConfiguration`, then `whenAccountReady` |
| without account | `whenAccountReady` waits only for the application to initialize | `startRun` is posted to the loop at once |

The main thread is not a parameter of a run. Its loop is installed once per process (`Threading::installMainLoop`), and
every scenario, service and workflow step reaches it through `Threading::MainThread` (`post`, `runAndWait`) or
`Threading::runInBackground`, the same in both applications. A command posted before the loop is installed is a
`fatalError`, so each host makes its `ViewerSetup` or `ConsoleTask::Loop` before it schedules a run. More in
[architecture.md](architecture.md).

`SmileInspectorConsoleConfig.json` holds only what differs in the console, and today nothing does: a key both
applications share, such as the clean-up of new scans (`technical.personal.InitialScansCleanUp`) or
`technical.NewCase.keepOriginalScansInCase`, stays in `GeneralConfig.json` alone, so a case made of scans is the same
from either. A task that wants the original scans kept, so that `reset` can bring them back, sets that key in its
`config`.

## The configuration of a run

Layers, each over the ones above it:

| layer | set by |
|---|---|
| files of the application, taken from beside the executable whatever the current folder | the build |
| files of the account from the configuration service; not with `no_sign_in` | the account |
| `-config.file <file>`, one or several | the command line |
| `config` of the task; then `config` of its `metadata`, which takes only `technical.GlobalOcclusalDirection` | the task |
| `-config.<key> <value>` | the command line |

A flag beside `--task` replaces its own key only and wins over it: `--log-level` over `log_level`, `--no-sign-in` over
`"no_sign_in": false`.

## With an account and without (`no_sign_in`)

| | with account | without account |
|---|---|---|
| check | tokens and email checked (`checkSession`) | tokens, email, `case_id`, `case_ids` refused |
| sign-in | refresh, access or service token, then the rights of the account | web authorization off for the process |
| configuration | files of the account from the configuration service, or its cache; a required file that fails ends the run, exit 1 | local: `config` of the task, the cache |
| waits before the scenario | configuration and rights, up to 5 min | console nothing, window its initialization |
| cases | case files, `cases_root`, `case_id`, `case_ids`, scans | case files, `cases_root`, scans |
| libraries | fast-forward and matching-service wait for those their steps need, up to 5 min | the same |
| CMS | open, lock, save the result, status, charge | none |

## The run context

`RunContext` is made by `startRun`, one per run. A scenario is stateless and registered once; whatever lives for the
run lives in the context:

- `params()`: keys of the run, `cases` already resolved into `CaseSource { file | cmsId | scans }`, and `settings`;
- `openCase` / `closeCase`: open and close a case; the lock the run took is held in `heldLock_`;
- `afterHostSettles`: wait for the host before drawing or running steps;
- `runFastForwardUntil`: workflow steps, after the libraries they need;
- `prepareCase`, `createCaseInCms`, `storeResult`: the case in the CMS and the result of a run;
- `uploadFiles`: files a scenario made of the case, into a folder of its case of the CMS, with `upload_result`;
- `report()`: fields of the report; `succeed`, `fail` and `failOnHungWork` end the run through `finish_`.

## Input, action, output

The three do not depend on each other. Any scenario takes any case and any number of them; a key is refused only when
it contradicts another one, never because of the scenario. What an action needs of a case the action itself checks:
`collisions` fails on a case without teeth.

A scenario declares `settings()`, `RunSettings`: what the run does where its keys do not say. `checkRunRequest` puts
the keys over them into `params().settings` before sign-in.

| setting | key | what for |
|---|---|---|
| `open` | - | status of the cases taken: `Any`, `New`, `InProgress`, `Done` |
| `storesCase` | - | the result is the case itself; the keys of output are read |
| `uploadsFiles` | - | the result is files made of a case; `upload_result` is read and puts them into its case of the CMS |
| `runsWorkflow` | - | steps of the workflow: a record the run creates is made before them, of the type of the case (ModelPreparation only in the charge); `stop_after` |
| `createCmsCase` | `create_cms_case` | a case not in the CMS is created there |
| `uploadResult` | `upload_result` | the result is saved to the CMS |
| `chargeExport` | `charge_export` | and charged; off in every scenario, the backend that calls the run charges it |
| `caseStatus` | `case_status` | and given this status (`resultStatus` where none) |
| `lockCases` | `lock_case` | a case of the CMS is locked; always with `uploadResult` |

What each scenario sets, the rest being off:

| scenario | action | settings |
|---|---|---|
| `new` | none | `open = New`, `storesCase` |
| `export-cases` | none; `output_directory` is required, not the folder of the case files | `storesCase` |
| `import-cases` | none; its two keys of the CMS cannot be `false` | `storesCase`, `createCmsCase`, `uploadResult` |
| `open` | fills the case from files | `storesCase` |
| `reset` | back to the scans: the meshes and axes only where the case kept its original scans (`keepOriginalScansInCase`), else teeth and setups dropped with a warning | `storesCase` |
| `fast-forward` | steps of the workflow up to `stop_after` | `storesCase`, `runsWorkflow`, `lockCases`, `caseStatus = DONE` |
| `matching-service` | the same steps, up to MatchTeeth | those of `fast-forward`, `createCmsCase`, `uploadResult`; the folder is not filled when the result goes to the CMS |
| `screenshots` | shots into a folder, with `upload_result` into the case | `uploadsFiles` |
| `save`, `collisions`, `alveolar-stats` | write files of their own | none |

A new scenario is its settings and its action: opening, the loop over cases, storing and the report are common.

NEW is a case that is only scans: scans given, always; a case of the CMS, by its card; a case file, never, whatever is
written in it. A case of a status not taken is skipped before it is locked or downloaded.

The keys of cases: `case`, `cases_root`, `case_id`, `case_ids`, `lock_case`, `scan_upper`, `scan_lower` (`upper_scan` /
`lower_scan` are their aliases), `scan_format`, `caseName` (alias `case_name`), `caseType` (alias `case_type`). A key
and its alias given with different values is an error.

A case made of scans is named by `caseName`, `console_run` where not given: the case file and the screenshots go by it,
characters a file cannot have replaced, a long name cut to 150 bytes; `new` requires the name and refuses such
characters. For any other case `caseName` only goes to the report.

A case made of local scans is of the type `caseType` names (`--case-type`): Orthodontical, Retainer, Veneer,
Nightguards, or ModelPreparation, as a card of the service - its revision and the clean-up of its scans are then of
`CaseManagement::productCaseType`. Not given, the case is of `productCaseType`: `technical.NewCase.defaultType`, else the
type of the application. Beside a case of the CMS or a case file, which have their type, and for any other value, it is
refused with code 2.

### How keys are named

The task follows `task.json` of DgmlService and the CMS:

- what moves files and cases, and every option of a scenario - snake_case: `case_id`, `scan_upper`,
  `output_directory`, `stop_after`, `case_status`;
- what the card of a case in the CMS holds - camelCase, as the CMS names it: `caseName`, `patientFirstName`,
  `patientLastName`; the same in `metadata` and in the report;
- a flag is the key in kebab-case: `--case-id`, `--case-name`.

A new key follows the rule; one that means the same as an existing key is not added. An old name is kept as an alias,
read by `sLoadByAlias`: `out_dir`, `patient_first`, `patient_last`, `doctor_first`, `doctor_last`, and the flag
`--outputDirectory`. Not renamed yet: `export_folder`, the flags `--accessToken`, `--upper-scan` / `--lower-scan`.

A case comes from one of three sources, `CaseSource`: a case file, a case of the CMS, jaw scans. `openCase` opens any
of them, the scenario does not know which. Scans beside `case_id` are files of that case, never a URL; beside `case` or
`cases_root` they are refused.

## Opening a case

```
 case file   -> openCaseSync( file ) on the main thread; work goes on from the first step with work left

 scans       -> worker: a URL is downloaded; main thread: case made in memory, nothing in the CMS

 case of CMS -> worker: getCaseInfo( id )
     status not taken -> skipped
     status not NEW -> openCaseFromServerSync( ignoreLock = !lockCases )
                       - lock if asked, download, merge the revisions of other people
                       - the merge is written to the server only while holding the lock
                       - scans beside it are refused
                       its status and type are kept; work goes on from the first step with work left
     NEW            -> lock if asked, case made of the scans of the CMS (or of scan_upper / scan_lower);
                       opening writes nothing to the CMS; the case keeps the type of its card, as Open Case
                       makes it, and its revision and the clean-up of its scans the product type of
                       CaseManagement::productCaseType: that of the card, else technical.NewCase.defaultType,
                       else the type of the application; with upload_result the case is set IN_PROGRESS before
                       the steps
  -> main thread: the lock the run took becomes heldLock_ and is given back; one the account already held stays,
     but for a run of the workflow, which takes over the lock a run that died has left: it is given back at the
     end, a case that did not open included
```

## The scenario

- `workOnCases` is the whole run of a scenario that has one action on an open case: over each case it opens, checks,
  prepares, does the action, stores and closes; it fails if any case failed or none was taken.
- `runOverCases` under it only opens and closes; `screenshots`, `save`, `alveolar-stats` and `import-cases`, which write
  output of their own over all cases, use it directly. The next case is posted, so the stack does not grow; the tally is
  `CaseTally`. With several cases the report gets `cases { ok, skipped, failed }` and `case_results`, for each case its
  name, status, the reason or the error; the report is written after each case.
- `screenshots` with `upload_result` puts the shots of each case into its case of the CMS where the window puts them: the
  folder `FolderName` of `PreviewScreenshots`, the same names. The case has to be there (`case_id`, `case_ids`) and is
  locked; the shots change neither its case file nor its status, a NEW case stays NEW (opening under the lock saves the
  merge of the revisions of other people, as always). `output_directory` is not needed then, given it
  gets the shots too. The visibility is the scenario's own - teeth and gingiva, scans only where there are no teeth -
  while the window shoots the scene as it is. A set of shots not taken whole is not uploaded; it, or an upload that
  failed, is an error of that case.
- The settings of the shots, with or without `upload_result`, are those of a save that closes the case
  (`PreviewScreenshots::optionsFromConfig`): `PreviewScreenshots`, or `PreviewScreenshotsOnSave` where only that one is
  enabled. With both disabled it is `PreviewScreenshots`: the run asked for the shots. `Size` there is the size of a
  shot, whatever the window; a task changes it through `config`; with a side above 8192 or an area above
  that of 3840 x 2160, unless it is the size of the window itself, nothing is shot and the case fails. The
  background is of our own theme: a run does not fetch the look of the account.
- `resultOfCases` is the result of a run over cases, one rule for every scenario: any failed case fails the run, the
  only one with its own error. A run with no case at all fails, a `cases_root` without a `.zip` included. A run that
  skipped every case fails too, but for `import-cases`, `alveolar-stats` and `save` of several cases.
- Workflow: `runFastForwardUntil( stopAfter )`, waiting for libraries, then `afterHostSettles` and `Workflow::runSteps`.

## Result, status and the end

```
 storeResult
   storesCase is off -> nothing: the scenario wrote its own output
   case not in the CMS, create_cms_case -> created there, locked, its scans uploaded
   output_directory -> case file and viewer preview saved into the folder; after the CMS where both are given;
                       a file name this run has already saved there is an error of the case
   neither, case file -> saved in place; a case of the CMS or of scans was refused by checkRunRequest
   upload_result -> saveToCms_ on a worker:
       - case saved to the CMS
       - status = case_status; not given, that of the settings, else the one the case had, IN_PROGRESS for a NEW one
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
