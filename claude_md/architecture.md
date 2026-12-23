# Architecture — project layers and what each may depend on

The rules below are the **target**. Where the tree does not meet one yet, the section at the end names the
place and the plan; a change must not add a new violation, and a change that touches a listed one is a good
moment to remove it.

## The layers, bottom up

| project | may depend on (ours) | may depend on (MeshLib / third party) | must not |
|---|---|---|---|
| `Utils` | — | MRMesh, MRPch | anything of ours, MRVoxels |
| `Settings` | Utils | MRMesh | |
| `Geometry` | Utils | MRMesh, MRVoxels | Settings, DataModel and above |
| `DataModel` | Geometry, Settings, Utils | MRMesh, MRVoxels, MRIOExtras | **MRViewer**, DentalGeometry, DataModelUtils |
| `DentalGeometry` | DataModel, Geometry, Settings, Utils | MRMesh, MRVoxels, MRSymbolMesh | **DataModelUtils**, **MRViewer** |
| `DataModelUtils` | DentalGeometry, DataModel, Geometry, Settings, Utils | MRMesh, MRViewer, MRIOExtras, boost.interprocess | JiraAPI |
| `SmileInspectorBasicUtils` and up | see the wasm link sets in [CLAUDE.md](../CLAUDE.md) | | |

`DataModelUtils` sits above `DentalGeometry`, one way only (2026-12-08, SI-4578): a step of the workflow, which
lives in DataModelUtils because it needs the web, the main thread and the case, calls the algorithm it runs rather
than having it handed in by each application. `DentalGeometry` still knows nothing of DataModelUtils - that half
is what keeps the algorithms usable by a console and a test with no application around them. Every target that
links DataModelUtils linked DentalGeometry already, so the edge adds nothing to any link set. Until 2026-12-08 the
two were peers.

What the split means in practice:

- **DataModel is the case and nothing else.** It stores, loads and saves objects. It does not translate
  (`_tr`/`s_tr`/`f_tr` call MRViewer): a user-visible string it returns is an `_t`-marked msgid, and the caller
  that shows it passes it through `translateError`. It does not marshal onto the GUI thread either.
- **DentalGeometry is algorithms over the case.** It computes; it does not talk to the web, the UI or the
  viewer, so a console tool can link it without dragging the web stack and MRViewer along.
- **DataModelUtils is the lowest layer that may know about a running application**: translation, the web
  services, the main thread - which it reaches through the `Threading::MainThread` it is handed, implemented over
  `MR::CommandLoop` for a viewer and over a queue of its own for a console. It orders no progress dialog and shows
  no notification: those are the screen's, above it. It drives the algorithms of DentalGeometry and computes none
  itself: what it adds is the loading, the configuration, the web, the main thread and the objects of the case; a
  computation it needs goes into DentalGeometry, as `AttachmentPlacement` does for the attachments step.

## Rules that follow from the table

- **No include points upward**, not even header-only. A header-only upward include still creates a cycle
  between projects and makes the lower one unbuildable without the upper one's include path.
- **Nothing below the plugins says anything to the user.** Below `DataModelUtils` there is not a single
  `MRViewer` include today - DataModel, DentalGeometry, Geometry, Settings and Utils are clean, and they stay
  that way. `DataModelUtils` does link MRViewer, and may take from it only what is not the screen:
  `MRCommandLoop` (getting back onto the main thread) and `MRWebRequest` (the network). `MRProgressBar` is not
  among them: the dialog is a `…WithProgress` in SmileInspectorCommonPlugins, and a Cancel reaches the `…Sync`
  as its progress callback returning false. Submitting a bug, which screenshots the scene and describes the machine, is
  `SmileInspectorPlugins/SubmitBug`, beside the plugin that asks for it.
  `MRViewerFwd.h` is not on that list and needs no permission: it is a hundred lines of forward declarations
  and nothing else. `MRRibbonMenu` and everything behind it - a ribbon item, `pushNotification`, `showModal`,
  a dialog, an ImGui call, any widget - do not belong there.
  The window is the screen too: no glfw call below the plugins, not even to bring the window forward. When an
  event down here wants an answer on screen - a deep link handed over by another process, say - the function
  takes a callback named after the event (`afterTakeCaseRequest`), and the application, which knows the window,
  passes the action (`runDeepLinkListener` and `SmileInspectorViewerSetup.cpp`).
  A layer that reports a failure by popping a toast cannot be called by the console, by a test, or by a step
  of the workflow that runs without a window: it logs and returns the error, and whoever has a screen decides
  what to show. The same reason keeps `_tr` out of what only reaches the log - a log line is English.
- **The undo history belongs to the plugins.** A console that opens a case, edits it and saves it has no undo,
  so `DataModelUtils` and everything below it define no history action, append none and do not touch the
  `HistoryStore`. A function there that changes the case lets the caller record the change first: it names what
  it will change (`ToothChartUtils::teethExtractedPastStage`) or calls back once the change is certain and before
  it is made (`beforeChange` of `ToothChartUtils::changeToothStatus`). The actions, and the wrappers that record
  them around such a function, are `SmileInspectorCommonPlugins/HistoryActions.h`, namespace `SI::HistoryActions`.
- **Below the plugins nothing that computes picks what is active.** A function that computes - an algorithm
  of DentalGeometry or Geometry, the logic of DataModel - takes the `JawPair` (the stage, the jaw) it works on
  as a parameter; `getActiveJawPair()`, `getActiveStageIndex()` and `Case::instance()` are called by the
  caller, which is the UI. DentalGeometry above all: an algorithm knows nothing of the case, of its state or
  of which setup is on screen. DataModel may offer those accessors, and overloads that pass what is active
  to such a function, as a convenience for the UI: they compute nothing themselves.
- **An algorithm never creates a scene object.** Geometry and DentalGeometry compute - meshes, contours,
  transforms, parameters - and return them; they do not `make_shared` an object of DataModel (or any
  `MR::Object`), do not `addChild`, do not attach, detach or replace anything in a tree. What an algorithm
  hands back for an object is a `{Type}Geometry` struct of DataModel, beside the type (`AlignerGeometry`,
  `PrintableModelGeometry`); `make{Type}` of `DataModel/CaseObjects.h` makes the object from it and
  `add{Type}` puts it into the case, both called by the plugin that asked for it. A step over an object that
  exists already reads it and hands back what it changed, a `{Type}Extension` (`PrintableModelExtension`);
  `makeExtended{Type}` makes the copy, the step never clones the object itself. Every `add` sends
  `ObjectAdded`, so whoever keeps objects in order - visibility, colour, material - sees each one arrive.
- **The objects of the case are added, removed and found in one place: `DataModel/CaseObjects.h`.** A block per
  kind, the blocks in alphabetical order, and inside a block `make{Type}` (an object not yet in the case, from
  what an algorithm computed), `add{Type}`, `remove{Type}`, the getters that find the objects in the tree and the
  `has{Type}` that answer with a `bool`. A container (`Teeth`, `Crowns`, `Stages`...) is a kind of its own, with
  its `remove*Tree` and `get*Tree`. `add` and `remove` send `ObjectAdded` and `ObjectRemoved`; `remove` detaches,
  it does not destroy, hence not `delete`. One event per root of what came or went: a tooth arrives and leaves
  with its attachments, a container with its objects, and `remove` does not cascade into a `remove{Type}` per
  child. `ObjectRemoved` comes after the detach, with the subtree still whole, so a subscriber that cares about
  the children walks the subtree itself, on `ObjectAdded` as on `ObjectRemoved`. A new kind of case object starts
  with its block there. What is computed from the objects - a tooth's status, its presence on a stage, its
  transforms - is logic and lives elsewhere (`DataModelUtils`, `ToothStagesUtils`), and so is a selection over a
  range of stages (`get*Map`, `listStagesAndJaws`). The checks - `has{Type}`, and those that return a translated
  error for the UI - are `DataModelUtils/DataModelCheckers.h`, one floor up. Only what DataModel itself asks
  stays below: `isCaseLocked` (the objects' `setXf`), `isCaseOpened`, `isCaseOpenedFromCMS` and `hasJawPairs`.
- **Parameters shared by DataModel and an algorithm live in DataModel.** When a DataModel object serializes
  the settings of an algorithm in DentalGeometry, the settings struct goes to DataModel and the algorithm
  includes it from there. `DataModel/CrowdingDetectionSettings.h`, `CrowdingGingivaSettings.h` and
  `CrowdingTrimlineSettings.h` and `FakeGingivaHeuristicsSettings.h` are the pattern.
- **Conversions into an algorithm's own types live with the algorithm.** DataModel does not return or build
  a DentalGeometry type; DentalGeometry converts the DataModel struct where it calls the algorithm.
- **What may move from DataModelUtils down to DataModel: logic over the case.** A function that reads or
  changes the DataModel objects it is given and depends on nothing else - not the undo history, not the
  application's settings or directories, not files on disk, and none of translation, the web or the GUI
  thread. The test: it would mean the same in a console that opens a case, edits it and saves it.
  `ToothStagesUtils`, `TeethTransforms` and `TeethIPRUtils` pass and moved down whole; `Application` (its
  paths), `RecognizeFiles` (files), `LoadDLL` and `L10nDictionary` do not. It needs no consumer below to
  move, but moves when a change touches it anyway, not in a sweep. A file that mixes the two is split along that line:
  `DataModel/AttachmentPresets.h` holds the types and the choice, `DataModelUtils/AttachmentPresetsText.h`
  the explanation and the customer table, both of which translate.
- **DataModelUtils is not split into "pure" and "application" halves.** Its clean part does not form a
  project of its own. If it is ever divided, the seam is `WebServices/`, the one self-contained piece
  (the server), and only when there is a concrete reason: a console without the web, wasm size.
- **A rule about exporting belongs to whoever exports, not to the serializer.** DataModel writes the objects
  it is given; which objects a particular export adds or leaves out is decided above it.
- **The PCH is not a dependency.** CMake puts `Precompiled/Precompiled.h` in front of every target - a PCH of
  its own per target under Clang, `-include` under GCC - and the PCH includes MRViewer headers, so every
  project *sees* MRViewer declarations. That is
  allowed; *using* a symbol from them is what the table forbids. See also the PCH rule in CLAUDE.md about
  `exports.h`.
- **A long operation comes in two forms: `…Sync` and `…WithProgress`, and nothing in between.**
  - `…Sync` (`saveCaseSync`, `saveFilesToCaseSync`, `openNewCaseFromScansOnServerSync`, `closeCaseSync`)
    blocks and returns `MR::Expected`. What to do comes in a params struct (`SaveCaseParams`, `NewCaseFromScansOnServerParams`); the
    stages go out through `onStage` - an `OnProgressStage` (`DataModelUtils/ProgressStages.h`: a msgid and
    whether it may be stopped there), or, where a service names its own, a string - and the progress through the
    `MR::ProgressCallback`, which is always the last parameter. It weighs its stages itself (`MR::subprogress`).
    What has to happen on the main thread it does through the `Threading::MainThread` it is handed
    (`runAndWait`), never through `MR::CommandLoop` of its own accord. It touches no `MR::ProgressBar` - not
    even the task name.
  - `…WithProgress` is the same for the main thread of a window: one `MR::ProgressBar` task with the `…Sync`
    inside, `ProgressBarStages` turning its stages into the title and into Cancel shown only while a stage may be
    stopped, the callbacks on the main thread. It lives in SmileInspectorCommonPlugins, `CaseManagementWithProgress.h`
    for the case, with `ProgressBarStages` beside it - DataModelUtils keeps only the `…Sync`. Where the single-threaded
    build may not wait on the main thread - its only thread is the main one - DataModelUtils offers an `…Async` with
    `onDone` beside the `…Sync` (`openCaseFromServerAsync`, `exportRevisionAsync`, `savePreviewPatientAsync`), and the
    wrapper, for that build only, orders `MR::ProgressBar::orderWithManualFinish` and finishes its dialog in `onDone`.
    An `…Async` writes its files at once - that is work of the processor - and puts every request into a callback:
    the urls, the files one after another, the completion, each on the main thread. A function that waits is named
    `…Sync` wherever an `…Async` stands beside it (`uploadFilesToServerSync` / `uploadFilesToServerAsync`).
  - A `TaskManager` task that may not wait says so: `runsAsync()` and `runAsync( onDone )` beside `run()`
    (`TaskDownload` in wasm, both builds - a fetch waits for nobody). It keeps its place among the tasks in work until
    `onDone`, while its worker goes on to the next task: `technical.TaskManager.MaxCountThreads` limits the workers
    (one in the single-threaded build), and the tasks in work are `MaxCountThreads * MaxAsyncCallsPerThread`.
  - Work done one after another is one task, not two dialogs in a row: a case saved and then closed is
    `saveAndCloseCaseWithProgress` - `saveCaseSync`, then `closeCaseSync` on the same worker, the lock and the status
    sent from there (SI-4463). What follows a close - the next case, the end of the application - goes in its
    `onDone`, after the server was told. `closeCase` stays the in-place form, for the consoles and the library editor.
  - No function decides by the thread it is on whether to block or to order a dialog: the caller says which
    by what it calls. `saveFilesToCase` used to report success at once on the main thread and drop the error.
  - Background work without a dialog is `Threading::runInBackground( mainThread, work, onDone )` - not a
    `tbb::task_group` of one's own with `CommandLoop::appendCommand` for the answer.
- **No `setAsync( true )` of one's own; on the desktop the network goes through `Threading::runInBackground`
  (SI-4461).** `MR::WebRequest` with `setAsync( true )`, and every `…Async` built on it, runs a `std::thread` of its
  own per request on the desktop - past the rule against `std::thread` and past the stop at exit - and a token taken
  on the main thread may be renewed there synchronously. In wasm, both builds, the same request is a `fetch` that runs
  no thread, and a token taken by `WebAuthorization::getAccessTokenAsync` is renewed without waiting: there the
  `…Async` are right - the downloads of `TaskManager` take them in the multithreaded build too. What to call, by what
  the caller does:
  - **waits for the answer on a worker or in a console:** `WebServices::sendRequestAndWait`, or the `…Sync` of the
    service (`chargeCaseExportSync`, `updatePermissionsSync`);
  - **does not wait - the main thread of a window:** `WebServices::sendRequestWithoutWaiting( makeRequest, settings,
    onResponse )` (`WebRequestFuture.h`). A request with the session's token takes it as the parameter of
    `makeRequest( accessToken )`, which builds the request whole - the headers of `MR::WebRequest` are set all at
    once: the token is renewed without waiting in wasm, both builds, holding no worker, and on the worker that waits
    for the request on the desktop (the comments, `CommentsApi.cpp`). A `makeRequest()` without it takes its token
    itself and runs where the request is sent from - a worker on the desktop, the calling thread in wasm, where it
    must not wait; `onResponse` comes
    on the main thread, and `settings.isCanceled` is asked before the request goes and when its answer comes. A
    service function that does not wait (`chargeCaseExportAsync`, `resetCaseExportCounterAsync`,
    `updatePermissionsAsync`, `getCaseInfoAsync`, `getCaseFilesListAsync`) is one call of it, with no branch on the
    build - and none at its caller: `CaseManagement::findCaseFilesOnServerAsync`, built on the last, lists the files
    of a case in every build (Case info);
  - **more than one request, or work around it:** the `…Sync` inside `Threading::runInBackground`;
  - **wasm only** - the single threaded build, whose only thread is the main one, and the downloads of `TaskManager`
    (`TaskDownload::runsAsync`) in both builds: the `…Async` of CaseManagement and WebServices
    (`openCaseFromServerAsync`, `downloadConfigurationFileAsync`, …) and
    `WebServices::sendRequestAsync`, chosen by `Threading::isSingleThread()` or `__EMSCRIPTEN__` where the caller
    tells the builds apart; never on the desktop.

  `setAsync( true )` stands in those single-threaded `…Async` and in the transport itself (`WebRequestFuture.cpp`),
  nowhere else. Long background work stops at exit: it asks `Threading::stopRequested()`, or is handed
  `Threading::stoppable( progressCb )`; `AppStatePlugin::shutdown` calls `requestStop` and `waitBackground`.

  Still waiting on the main thread of a window: the case list and its searches; in New Case, the checks of
  the case name and of the external id against the server as Create is pressed (`getCasesByName`,
  `getCasesByExternalId`) and the card of a parent case (`getCaseInfo`). Each says so in the log, "cannot
  wait here" in wasm, "on the main thread of the window" on the desktop.

  The import of New Case no longer does. It is the pattern for whatever is moved next: the main-thread
  callback of one progress only prepares the case and orders the next `…WithProgress`, and the requests go
  on its worker. A request waited for is never added to such a callback because one already waits there -
  the one that waits is the thing to move. And where an operation exists as a `…Sync` already, the plugin
  calls it rather than repeat its steps: the import calls `createCaseWithProgress`, as creating a case does.

## Console applications link nothing of `SmileInspector*`

A console is a run without a screen: `SmileInspectorConsole` and the `--run` mode of `SmileInspectorApp`
(`ConsoleRunMode.cpp`), both running the scenarios of `DataModelUtils/Console`. It stands on `DataModelUtils`,
`DentalGeometry`, `Geometry`, `Settings` and `Utils` and on nothing above them - not `SmileInspectorBasicUtils`,
not `SmileInspectorCommonPlugins`, not `SmileInspectorPlugins`, not even header-only.

- **What a console needs from a plugin moves below it.** The algorithm goes to DentalGeometry, the case logic to
  DataModelUtils (`CaseManagement::completeCaseInCmsSync` came down from the export plugin that way); the plugin keeps
  its dialog and calls the same function. A console never reaches into a plugin to borrow a helper.
- **A console never calls a `…WithProgress`.** It calls the `…Sync` form on a worker - through
  `Threading::runInBackground` with the `MainThread` it owns: `MainThread::viewer()` in `--run`,
  `MainThread::viewer()` as well in `SmileInspectorConsole`, whose loop is its `Threading::QueueMainLoop` - and gets the result on its main
  thread. A progress dialog there would order a task only a frame of the viewer starts. What a console still
  reaches a progress bar through is the exception below and nothing else.
- **A console never relies on `MR::CommandLoop`.** No asynchronous `MR::WebRequest` (`setAsync( true )`), no `…Async`
  of CaseManagement or WebServices (`openCaseFromServerAsync`, `exportRevisionAsync`, `savePreviewPatientAsync`,
  `getFileFromCaseOnServerAsync`, `saveFile(s)ToCaseOnServerAsync`, `downloadFile(s)FromServerAsync`,
  `uploadFile(s)ToServerAsync`, `setCaseStatusAsync`, `PatientService::getFilesDataAsync` / `uploadFilesAsync`,
  `sendRequestAsync`, `chargeCaseExportAsync`, `resetCaseExportCounterAsync`, `updatePermissionsAsync`,
  `ConfigService::downloadConfigurationFileAsync`), no
  `CommandLoop::appendCommand`: they answer through the queue only the viewer's loop
  drains, so in `SmileInspectorConsole`, which closes it, the answer is dropped and whoever waits for it waits
  forever. A console calls the `…Sync` forms; a request waits through `sendRequestAndWait`, which off wasm is
  synchronous on the calling thread - `completeCaseInCmsSync` charges through `chargeCaseExportSync`, and
  `--run` runs it on a worker, where the export plugin keeps `chargeCaseExportAsync` for its window.
- **A scenario that draws is not a console's.** `screenshots` renders the scene, so it is a scenario of the
  application (`SmileInspectorApp/ScreenshotsScenario`, `--screenshots <dir>` said short for `--run screenshots
  --cases-root <dir>`) and may use BasicUtils and the plugins it renders through. Such a scenario is registered by the
  application only, never by `SmileInspectorConsole`. A batch that only measures is a console mode once its computation is below the plugins:
  `alveolar-stats` calls `AlveolarDiscrepancy` (DentalGeometry) for a given setup and stage, the plugins' calculator
  only caches it for the screen, and `save --cases-root` exports for ML.
- **Every console mode is a scenario, and both applications run every scenario from one core.** The modes - `new`,
  `open`, `reset`, `save`, `collisions`, `alveolar-stats`, `import-cases` - and the scenarios of the workflow -
  `fast-forward`, `matching-service` - live in `DataModelUtils/Console`, `screenshots` in the application (`ConsoleScenario`, `ConsoleRun`,
  `ModeScenarios`): the arguments and the task (`findRunScenario`, `takeRunArg`, `finishRunArgs`), the case,
  `Workflow::runSteps`, the CMS and the report are there, and each application registers the scenarios it runs and
  gives a `ConsoleTask::RunHost` - its main thread, a pause before the steps, its exit. A scenario is asked for by
  `--run <name>`, by `-<name>`, the same thing said short, or by `"scenario"` in a `--task` file; a mode takes only its
  own options (`ConsoleScenarioWithOptions`), as flags or as keys of the task. `--run` of `SmileInspectorApp` keeps a
  hidden window, settles it for 2 s and ends by `TerminateProcess`; `SmileInspectorConsole` runs on
  `ConsoleTask::Loop`, with no window and no Xvfb. Every step of a run is below the plugins; one that has a dialog
  only ends the run with an error and is moved below, never handed to its dialog - `FastForwardPlugin` takes no part
  in a run.
- **A scenario declares the cases it takes, and the run opens them.** The keys of a case - `case`, `cases_root`,
  `case_id`, `case_ids`, `lock_case` - are the same for every scenario; `IConsoleScenario::caseInput` says how many it
  works on, whether a case of the CMS is one of them and whether it writes to the CMS, and `checkRunRequest` refuses
  what does not fit before any work. A scenario does not open a case itself: `ConsoleScenarioContext::openCase` does,
  `closeCase` closes it, `runOverCases` goes over the cases of the run one by one. A case of the CMS opens as Open Case
  opens it, by the status of its card (`CaseManagement::isNewCase`): a NEW one is made of its scans only where the
  scenario builds one (the workflow) and set IN_PROGRESS, any other is its saved case, opened through
  `openCaseFromServerSync` with the revisions of others merged. It is locked where the scenario writes to the CMS or
  `lock_case` asks, and only then is the merge saved; the context keeps the lock it took and gives it back when the
  case is closed and, whatever happened, when the run ends. A workflow continues a saved case from the first step
  that has work, its status and type kept; scans beside it are refused. A scenario that writes into the case file
  (`open`, `reset`) or puts files into the CMS (`import-cases`) takes case files only.
- **A run signs in unless told not to, and nothing decides that for it.** By default each application signs in and
  applies the account's configuration the way the start of the application does - the console on a queue of its own
  it drains (`startSignInWithConfiguration`), the run starting once `whenAccountReady` says so. `--no-sign-in`
  (`"no_sign_in"` in the task) is taken by every scenario: `finishRunArgs` calls
  `WebServices::turnOffWebAuthorization()`, which holds for the whole process and makes `isWebAuthorizationEnabled()`
  answer no whatever the configuration says, so the application initializes on the local config files and nothing
  asks for a token - LCS included, which then hands none over. `--email` and the tokens beside it are refused. A
  scenario that needs the server still runs with it and fails at its first request: the caller chose. A mode that
  only reads and writes local files is called with `--no-sign-in`, the example task of `save` included.

## Which instance holds a case: two marks, neither a file of data

Two questions are asked about a case open in some running instance, and each has its own mark.

- **"Does a live instance hold this case?"** - `Utils::InstanceLock`, taken by `AutosavePlugin` (SI-4329). On the
  desktop it is an OS lock on a `.lock` file in the `Autosave` folder beside the copy `backup<key>`: the file holds
  nothing, the lock is the sign, and the OS lets it go when the process ends or crashes - the file stays behind. In
  wasm it is a Web Lock of the same name. Autosave, the offer of a copy left behind and the "open in another window
  or tab" check go by it. **It is taken with autosave off too** (`technical.Plugins.Autosave.active`): then there is
  no copy and no folder, only the lock - `getBackupData` for a case answers with the lock or `openElsewhere`, and
  `CaseOpened` takes it, `CaseSaved` moves it to the case's key when a save gave a local case its code - so a second
  window or tab of the same user cannot open the case either way. The CMS lock would not stop it: "locked by the
  current user" counts as success. The doctor viewer is the exception: it writes no copy, opens a case without the
  CMS lock on purpose, and a portal link clicked again must open in a second tab, so it takes no lock with autosave
  off - which is its setting.
- **"Which window has it?"** - the mark for deep links (`ProcessDeepLinkWin.cpp`, desktop only): a named file
  mapping `Local\<shared memory>.case-<code>` on the paging file, eight bytes, the HWND of the window. Taken at
  `CasePreload`, so a second click during the opening finds it, and let go at `CasePostClosed`, which a failed
  opening sends too; nothing on disk, and gone with the process. A process a link started reads it first and brings
  that window forward instead of handing the link over. It is set from `SmileInspectorViewerSetup` and **does not
  depend on autosave**.

The lock file cannot carry the window: its holder opens it sharing nothing, so no other process can read it
(`InstanceLock.cpp`). Hence the second mark, rather than one more thing written into the first.

## Tests live in the test project, not in the code they test

A `TEST(...)` belongs in `SmileInspectorTests`, one `<Module>Test.cpp` per module under test, the way MeshLib
keeps its tests in `MRTest` and none in `MRMesh`. A test inside a production `.cpp` compiles gtest into the
shipped DLL, runs only because the test executable happens to load that DLL, and cannot be told apart from the
code when reading it.

Since 2026-09-25 no production project holds a test or includes gtest. The tests include `<gtest/gtest.h>`
directly: `Utils/SIGTest.h`, which stubbed gtest out for builds without it, had nothing left to stub and is
gone. `XfTestAssertions.h`, the gtest helper that used to sit in Geometry, lives in `SmileInspectorTests`.

- **`SmileInspectorTests` is in `SmileInspector.sln` only**, not in `SmileInspectorDental.sln`: whatever that one
  builds gets into the zip and the installer. CI builds and runs the tests after both are made.
- **No test and no gtest include goes into a production project.** Add the test to `SmileInspectorTests`.
- **A test that needs a function the DLL does not export** tests it through the public API, or the function
  gets its export when it is worth one on its own. The move of the embedded tests exported three:
  `DentalBitset::Iterator::operator bool` and `createBSplineArch` (the siblings were exported, these were
  missed), `CaseExport::buildUniqueFillerPaths` (a self-contained algorithm). A file-local helper the test
  needs is copied into the test, as `toVerticalIndex` in `DentalBitsetTest.cpp`, and has to follow the original.

## How to check

- Includes: `grep -rhoE '#include\s*["<](Utils|Settings|Geometry|DataModel|DataModelUtils|DentalGeometry|MR\w+)/' <Project>`
  and compare with the table.
- Links: the import table of the built DLL is the ground truth, since MSVC drops an import nothing uses. A
  `MRViewer.lib` listed in `common.props` for every project therefore proves nothing either way. Read the
  imports with `dumpbin /imports`, or a few lines of Python over the PE import directory.

## Where the tree does not meet the rules yet

| violation | where | plan |
|---|---|---|
| Picking the active setup below the plugins | DentalGeometry: 8 `getActiveJawPair()` in 5 files, 23 `Case::instance()` in 3 files (2026-11-12) | take the `JawPair` as a parameter, one file at a time, the caller passing `getActiveJawPair()` where it did so before |
| History actions defined below the plugins | DataModelUtils: `Workflow/WorkflowStepArticulation.cpp` defines `ChangeXfToCBCTAction` and `ChangeJawArticulationAction` and fills a vector of MRMesh actions the caller passes to `applyAiArticulation`, `pushJawXfActions` and `bakeArticulationIntoScan`; only `ArticulationPlugin` appends them | the functions say what they will change, and `ArticulationPlugin` builds the actions, the two classes moving to `SI::HistoryActions` |
| Main loop asked and woken through the viewer hard-wired | DataModelUtils (2026-11-27): `WebAuthorization` and `WebRequestFuture` ask `MainThread::viewer().isLoopRunning()`, `WebRequestFuture` wakes through `MainThread::viewer().wake()`, and `CMSCommunication` posts by `MainThread::viewer().postOwn()` - a request has no `MainThread` handed to it | a request is given the `MainThread` of whoever sends it, as the services are; for an asynchronous `MR::WebRequest` the viewer's stays right, its response comes back through `MR::CommandLoop` |
| Main thread reached through the viewer's loop of its own accord, not through a `MainThread` it is handed | DataModelUtils (2026-11-27): `ExternalStorage` (`sRunOnMainThreadAndWait`) and `CommentsService` (`pollComments_`) post to `Threading::MainThread::viewer()` hard-wired - no longer to `MR::CommandLoop` directly, so the loop is called from `MainThread.cpp` alone, but still not to a `MainThread` the application hands them: neither has a `setMainThread` yet. `ExternalStorage` cannot use `MainThread::runAndWait`: its deadline counts from when the loop starts the command, not from when it is queued (a background tab of the browser runs the loop once a minute). `TaskManager`, the libraries, `ConfigServiceManager`, `WebLogService` and `WebAuthorization` are done: they post through the `MainThread` the application sets right after start (`TaskManager::setMainThread`, `Libraries::setMainThread`, `WebLogService::setMainThread`, `WebAuthorization::setMainThread`); when nobody set it, `WebAuthorization` posts to the viewer's loop, the others do it in place; `WebAuthorization::signOut` is for the main thread only and says so with `fatalError` | each service is given the `MainThread` once, where the application sets it up, and posts through it; in `SmileInspectorConsole` an `appendCommand` is dropped, so until then those services do not answer a console |

Asking and waking the viewer outside `MainThread`: closed (2026-11-27). Whether the loop runs and waking it
are `MainThread::isLoopRunning()` and `wake()`, and whether its thread may stand still is
`MainThread::drawsWindow()`, which ask the loop of the main thread installed by the host
(`Threading::IMainLoop`, `installMainLoop`) and do nothing for the kinds without one (`Threading::isViewerLaunched` / `isViewerLoopLaunched` are gone).
Own events - frames of the viewer drawn for the background, not counted as user's activity - left `WebServices` for
`Threading` with them: `setOwnEventHandler`, `notifyOwnEvent`, `MainThread::postOwn` (was `postOwnCommand`).
Redrawing is not asked from below at all (2026-11-29): `MainThread::redraw` is gone, a service tells that its
state has changed - `LCS::onCaseSyncStateChanged`, as `CommentsService::addListener` - and the plugin layer redraws
by `LastActivityTime::redrawWithoutActivity()`, which keeps those frames out of user's activity. The loop of the
window is installed by the application: every `ViewerSetup` derives from `AppUtils::ViewerSetupBase`
(`SmileInspectorBasicUtils`), whose constructor installs `MR::CommandLoop` and `MR::Viewer` behind `IMainLoop`;
what is posted before goes to it once installed. The console installs its queue, `Threading::QueueMainLoop`, through
`ConsoleTask::Loop`, made in its `main` before anything is posted, and calls no MRViewer itself; a process with no
loop at all, a test reading a case, declares so (`Threading::setMainThreadWithoutLoop()`: a command posted to
`viewer()` is dropped and logged). What is left of MRViewer in DataModelUtils: `WebRequest`, i18n,
and the PCH, which includes MRViewer headers for every project.

History store cleared below the plugins: closed (2026-11-27). `closeCaseSync()` cleared the global `HistoryStore`
of the viewer before `CaseClosed`, guarded for the console, which has none. `CaseHistoryCleaner`, a viewer plugin of
`SmileInspectorBasicUtils`, clears it now - BasicUtils, because the patient viewer has no CommonPlugins in its wasm
build and `AppStatePlugin` listens under `#ifndef PATIENT_VIEWER`. It clears twice: at `CaseClosed`, so that
nothing of the closed case is undone while the close goes on (the server is told on a worker meanwhile), and at
`CasePostClosed`, which `closeCaseSync()` sends last for every case, local or of the CMS, so that what the handlers
of `CaseClosed` recorded goes too - with no order among them to rely on (`at_front` does not promise one). A
failed opening sends `CasePostClosed` as well, and leaves no steps of a case half opened.

Undo appended below the plugins: closed (2026-10-30). `ToothChartUtils` changes tooth statuses without
history, and `HistoryActions` left DataModelUtils for `SmileInspectorCommonPlugins` as `SI::HistoryActions`.

Algorithms creating or copying scene objects: closed (2026-09-28). DentalGeometry returns a `{Type}Geometry`
or a `PrintableModelExtension`, and no longer calls `shallowClone` or `addChild`.

DataModel → MRViewer is closed (2026-09-24): saving edited the live scene - it hid
nodes with `setAncillary`, swapped the fake gingiva mesh, and attached the Print OTP stage gingiva through
`MR::CommandLoop` - and undid it all afterwards. Saving now writes a snapshot, see below.

## Plan: a workflow walked without the plugins

Where we are going: a console runs a case from the scans to the export without linking
`SmileInspectorPlugins` or `SmileInspectorCommonPlugins` at all. Most of the way is done: Occlusal/Facial,
Segmentation, Articulation, MatchTeeth, Final Position, Staging and Attachments are steps below the plugins
(`DataModelUtils/Workflow/WorkflowStep*.cpp`), RealGingiva too since SI-4598, and a run walks them with
`Workflow::runSteps` and no dialog - in `SmileInspectorConsole` as well (SI-4600). What is left is the steps no run
takes yet, Export first.

A step of the workflow is a step and not a stage: a stage is what a treatment is broken into, and the
two would read as one. The vocabulary is already in the right place - `Workflow::IWorkflowState` in
`DataModelUtils/Workflow/WorkflowState.h` asks a step whether it has work and hands back a callback to do
it, and `getWorkflowPath` says which steps a case type goes through.

**The walk itself is down there now** (2026-09-30). The interface asks a step for `isAvailable()`, its
`stepName()` and its `getWorkflowType()`; `registerStep` / `getStep` hold the registry the plugins fill as
they register; `findFirstStepReadyToWork` is what Next walks and `findFirstStepForFastForward` what a run
walks - not the same step, because a run passes by what it may not drive rather than stopping there.

**Where a run ends is data too** (2026-10-23, SI-4303). The last step of
`technical.Workflow.FastForward.Enabled.<CaseType>` is the landing: `Workflow::getFastForwardLanding`. A
step with an entry in `FastForward.Steps` is automatic (`Workflow::isAutomaticStep`) and is the only kind
`findFirstStepForFastForward` returns; any other step listed - Export, VeneerTrimLine,
NightguardsGenerator - is never work of the run, only where it ends. Staging has an entry since SI-4579 and
stands in no `Enabled` list by default: a product that lists it has a run stage a setup not staged yet by the
Simple strategy (`Workflow::Staging::Step`, which calls `DataModel/StagingStrategies.h` itself and needs no
plugin), and one that does not keeps Staging a step of the user's. A run that went to its end opens the
landing whether it has work or not, as long as it is available: what the run left undone keeps it shut.
Neither `isActive()` of a plugin nor the presence of a callback decides it, so the rule outlives the walk
moving below the plugins. It replaced a tail that opened the first step of the path with work, which took
an orthodontic run from Final Position on to Staging.

Which steps a run drives itself is the product's answer, not the step's, so it is data:
`technical.Workflow.FastForward.Enabled.<CaseType>` lists them and
`technical.Workflow.FastForward.Steps.<Step>.Permission` names the right each one needs. A step asks about
itself through `permissionDisabledReason()` (why this user may not press the button) and
`fastForwardDisabledReason( caseType )` (why a run walks past), both members of `WorkflowStateWithProgress`
that delegate to `Workflow::checkStepPermission` / `checkFastForwardEnabled`. The virtual
`isSupportFastForward()` that used to answer the first question is gone: it lived on the plugin, and the
same `SegmentationPlugin` must answer differently for a retainer and for an orthodontic case.

**`OcclusalFacialSetup` is deliberately in none of those lists** (2026-10-01), and it is worth knowing why
before anyone puts it back. The step has no automatic part: the three points are placed by hand. The
directions a run needs are set by the segmentation that follows it anyway -
`SegmentationPlugin` computes them from the crown centres with
`SegmentationUtils::findGlobalDentalOrientation` and calls `transformJawPairToDefaultFacialOcclusalAxis`.
While the step was listed, a run opened its dialog, found nothing to apply and had to remember the pair it
stepped aside on, which is how the plugin came to ask `FastForwardPlugin::isInProgress()` in three places.
It asks nothing of the sort now. The step goes back into the lists when it can find the directions itself,
and not before - `Geometry::OcclusalDirectionDetector` already can, it is simply not wired to a run.

What does not move by itself is the two-pass habit of a step: `hasWork()` reports work but hands out the
callback only once `isActive()`, and the caller opens the dialog to make that true - see
`SegmentationPlugin::hasWork`. A step that has no dialog has nothing to activate, so each workflow plugin
has to be cut in two, the step (the algorithm and the model, no ImGui) and the dialog that drives it -
the same cut as "algorithms return geometry, DataModel makes the object". The steps cut so far show the
shape: the step runs `runHeadless` through the `HeadlessRun` it is given, and the plugin is its dialog.

The rest of the way, shortest first: the export permission is the one still read inside a plugin
(`ExportLazyPlugin::checkExportPermissions_`); every `hasWork()` asks `isAvailable()` again although the
walk has just asked it, which runs the checkers twice a frame; `SmileBasePlugin::disableReason()` is five
questions glued together and only the model ones belong below; and the order of the steps is still code
rather than a per-case-type key.

The traversal itself needs no geometry, so it belongs in `DataModelUtils/Workflow/` beside the path, not
in BasicUtils: what needs DentalGeometry is the steps, and they stay where they are.

## Plan: one runtime for the main thread, chosen by the application

Partly done, in a different shape than sketched below: instead of a global `Runtime`, the main thread is a value,
`Threading::MainThread` (`DataModelUtils/MainThread.h`), handed to whoever needs it - `viewer()` (the loop the
window installs), the same in the console, whose installed loop is a `QueueMainLoop` it drains with
`QueueMainLoop::drain()`; a `MainThread` over a loop not installed, for tests; `inPlace()` - with
`Threading::runInBackground( mainThread, work, onDone )` beside it. Opening, creating and saving a case, the
revisions and the console run already go through it, and DataModelUtils orders no `MR::ProgressBar` any more.
What is left: the services that still call `MR::CommandLoop` themselves and the questions of the loop (whether it
runs, how to wake it) - both rows of the table above; and choosing the mode by flags. Console applications are
multiplying and each has to run with MR::Viewer and without it, with a GUI and without one - set by flags.

Two axes are mixed today and must be kept apart:

- **Linking**: whether `MRViewer.dll` is loaded. It carries not only the window but `CommandLoop`,
  `WebRequest`, `Locale` and `ProgressBar`, so the console links it although it opens no window
  (`DataModelUtils.dll` imports 34 MRViewer symbols, 2026-11-05). Decided by what an application links, never by a flag.
- **Run time**: whether an `MR::Viewer` window runs, and who drains the main-thread queue - the viewer's
  loop, a loop of our own, or nobody. This is what the flags choose.

The first sketch was a global `Runtime` in DataModelUtils; `MainThread` took over its first half, and its
second half - the mode picked once from the flags - still stands:

```cpp
namespace Runtime
{
enum class MainLoop { Viewer, Own, None };   // who drains the main-thread queue
struct Options { MainLoop mainLoop; bool gui; };
void init( const Options& );                 // once at startup, from the flags

bool isMainThread();
void runOnMainThread( std::function<void()> );  // Viewer: CommandLoop; Own: our queue; None: inline
void post( std::function<void()> );             // deferred; None: refused and logged
void drain();                                   // Own: the application's loop calls it
// ordering a task with main-thread post-processing, progress, notifications - the same way
}
```

- **DataModelUtils goes through `MainThread` only**, not `MR::CommandLoop` directly (`MR::ProgressBar` is gone
  from it since SI-4428; the services left are listed in the table above).
- **An application only picks the mode**, from flags parsed in one shared place (`-mainLoop viewer|own|none`,
  `-gui` / `-noGui`), so the next console application gets them for free. The window
  installs its loop through `AppUtils::ViewerSetupBase`; the console installs its queue
  through `ConsoleTask::Loop` and calls no MRViewer itself.
- **Nothing below DataModelUtils calls it.** DataModel no longer needs the main thread at all (see the
  snapshot below); this is not a hook for the lower layers.

Unlinking MRViewer only for a concrete reason (wasm size, shipping a console without it), since `WebRequest`
and `Locale` would need replacements - and an asynchronous `MR::WebRequest` answers through `MR::CommandLoop`,
which is why a console waits for its requests instead (see the console rules above).

## Saving writes a snapshot, never the live scene

`saveToFolder` serializes a copy of the tree (`sSnapshotTree` in `CaseUtils.cpp`): new nodes over the same
meshes, built by `shallowClone`, so the live scene is only read and no GUI thread is needed.

- **What the file leaves out is not copied**, and an empty ancillary node stands in its place: MeshLib numbers
  the children by position, and the keys and folder names of the file carry that number.
- **What the file changes is changed on the copy**: the lightweight gingiva of a Default case, the stage
  gingiva baked into the Print OTP. A mesh is put on a copy with `setSharedModel`, not `setMesh`, which would
  send `DentalGeometryChanged` about an object that is not in the scene; what `setMesh` would drop with the old
  mesh - selections, creases - is dropped by hand.
- **What is attached to the copy sends no signal.** The Print OTP stage gingiva is baked into the copy
  (`bakeStageGingivas`) past `addStageGingiva`, which tells the subscribers: the copy is not in the scene, and
  the save may run off the main thread.
- **Links to a shared mesh survive**: MeshLib groups by the mesh pointer, and a shallow copy holds the same one.
- **The autosave tree is written as it is.** It is already off the scene, and serialization writes
  `linkToModel_` back into it, which AutosavePlugin reads.
- **`SerializationGuard` carries only the file type and the mesh format**, for the `serializeFields_` that
  read them.

Checked on a case of 11 revisions: the Default file comes out byte for byte as before. The Print OTP with
`SaveStageGingivaToOtp` matches in all 72 stage gingivas and differs in two fields: the counter of case
openings, and the UV of one live gingiva - most likely because the old Default save, which runs first,
made the gingiva regenerate; not confirmed.
