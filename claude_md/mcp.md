# MCP: an agent drives the running application

An AI agent - Claude Code, Claude Desktop, MCP Inspector - reads and drives a running SmileInspector over the
Model Context Protocol. The server is MeshLib's; what is ours is a set of tools in it and a gate in front of
MeshLib's own.

## The server is MeshLib's

`MRMcp` (`thirdparty/MeshLib/source/MRMcp/MRMcp.h`) is an HTTP+SSE server on fastmcpp, on `127.0.0.1`, port
7887 by default, with no authorization. MRViewer registers 38 tools in it - `scene_*`, `tools_*`, `ui_*`,
`viewer_*`, `system_*` - and `ViewerSetup::setupMcp()` starts it once the libraries are loaded:

- `-mcpPort N` on the command line starts it on port N;
- otherwise it starts only if `mcp.enableByDefault` is set in MeshLib's `MR::Config`, on `mcp.port`. We have no
  switch for it in our settings yet, so without the flag it stays off.

Only the desktop build has it: the `.vcxproj` build links `MRMcp`, and the root `CMakeLists.txt` defines
`MESHLIB_NO_MCP` for wasm, Linux and mac. Our MCP code sits under `#ifndef MESHLIB_NO_MCP`, so it is compiled
out there, and `-p:MESHLIB_BUILD_MCP=OFF` compiles it out of the `.vcxproj` build too, as it does MeshLib's.
`MRMcp.dll` and `fastmcpp_core.dll` are in `build\Release_x64`, so the installer takes them.

Of MeshLib's tools, `ui_listEntries` / `ui_pressButton` see the buttons our widgets draw through
`UI::TestEngine::createButton` - the ribbon, the quick access bar, our dialogs - and only what is drawn, so an
agent reaches what a user sees. `tools_listAll` / `tools_getInfo` list every item of `RibbonSchemaHolder`: ours,
and MeshLib's that the application links but does not show (Open files, Save scene, ...). `viewer_*` but
`viewer_shutdown`, and `system_log`, work as they do in MeshInspector.

A control reaches the `ui_*` tools only by registering in `MR::UI::TestEngine` each frame it is drawn. `SI::UI`
and `ImGuiHelpers` widgets do it; a raw ImGui widget does not, so a button, selectable, invisible button or
collapsing header goes through `ImGuiHelpers::plainButton` / `selectable` / `invisibleButton` /
`collapsingHeader`, which draw what ImGui draws. A control drawn by hand calls `createButton` / `createValue`
itself, as the tabs of the bottom panel (`BottomPanel/…`) and the stage scale (`StagePlayer/Stage`) do. The engine
knows a control by its name within its group, not by `PushID`: rows that repeat a label take a
`TestEngine::TreeGuard` each, or Debug asserts and a press lands on the first. The header of a dialog gives
`Close dialog`, `Dialog help` and `Collapse dialog` in the dialog's group. A name made of a translated caption
changes with `ui_setLanguage`; a control that has a stable key registers by it and passes the translation as
`caption`.

## The gate

`Mcp/McpToolGate.cpp` gives the server a validator (`Server::setToolValidator`), asked before every call:

| tool | refused | why |
|---|---|---|
| `scene_addObject`, `scene_removeObject`, `scene_setObjectState` | always | a case keeps its objects in a structure of its own: an object added or removed past it, or a tooth moved by its xf, leaves the case broken |
| `tools_action` | always | it runs any item of `RibbonSchemaHolder`, MeshLib's hidden ones too: Open files loads a mesh past the case. `ui_pressButton` presses only what is drawn |
| `tools_reset` | always | it replaces the plugin with a new instance, while `PluginsManager` keeps raw pointers to the old one in static lists (relations, locked revisions, autosave) and `instance()` turns null: the next availability check reads freed memory, and the new instance is missing from the locked-revision list |
| `viewer_shutdown` | while a case is open | it closes the application without the prompt to save the case and leaves the case locked in the CMS |

A refusal is an error of the call with the reason, which tells the agent what to do instead. The validator sees
the id of the tool and nothing of its arguments, so a tool is refused whole: `scene_setObjectState` takes away
selecting and hiding objects too, which the agent does through the application (a click, the visibility widget)
until a tool of ours does it. `tools_action` can come back once the validator sees the arguments, or the items
MeshLib's tools see are only those the application shows - a change in MeshLib; `tools_reset` once our plugins
stop keeping pointers to themselves past a reset.

The check of `viewer_shutdown` and the stop it lets through are two commands on the main thread, not one: a case
whose opening was queued before, without a progress bar, can still open between them. Only a tool of ours that
checks and stops in one command closes that.

The validator is called outside MRMcp's own `try`, so it may not throw: it catches the busy error of
`MR::Mcp::runOnMainThread` and returns it. The server keeps one validator, and `setToolValidator` replaces it
without a word: a new rule goes into `sCheckToolAllowed`, never into a second validator.

## Our tools

| tool | file | |
|---|---|---|
| `case_getInfo` | `Mcp/CaseMcp.cpp` | the open case: name, type, cloud id, status, file name, setups |
| `case_validate` | `Mcp/CaseMcp.cpp` | the checks of the data along the workflow path, on the active setup only: `AttachmentsCorrectness` reads the stages of `StageController` |
| `case_getSummary` | `Mcp/CaseMcp.cpp` | the Case Summary json, built in memory without the personal fields: `CaseSummaryJson::buildSummaryJson` |
| `teeth_list` | `Mcp/TeethMcp.cpp` | the tooth positions of a setup by FDI: status, crown, library match, movement from the initial to the final position |
| `staging_getInfo` | `Mcp/StagingMcp.cpp` | aligners and passive aligners per jaw, IPR by stage, attachments with their stages; the shown stage for the active setup only, as `StageController` holds that one |
| `workflow_getState` | `Mcp/WorkflowMcp.cpp` | the workflow path of the active setup as the Next button walks it - the plugin's `disableReason()` and `hasWork`, the step's own where there is no plugin: each step done, current, to do, in progress or unavailable with the reason, the ribbon key of its plugin, and whether Fast Forward runs it |
| `collisions_measure` | `Mcp/CollisionsMcp.cpp` | collisions between neighbouring teeth over the stages of the active setup and in its final position, with the problem teeth per jaw: `StagingCollisions::detectStageCollisions`, as the console report, and `StagingPlanState::summarize`, as the resolver |
| `video_startRecording`, `video_stopRecording` | `Mcp/VideoMcp.cpp` | an H.264 mp4 of the whole window into the user's Videos folder, by `ScreenRecorder`: a frame is read by a callback an ImGui `RenderPre` hook puts last into the foreground draw list, so the frame is complete, UI included, and not yet swapped; at stop a frame not read yet comes from the front buffer; the deadline of a still window is a `SetTimer` message; an existing file is refused, never overwritten; the window title says a recording is going, and the title is not in the video; Windows only, Media Foundation (`Mp4Encoder`) on a `SerialWorker` |
| `case_open`, `case_save`, `case_close` | `Mcp/CaseSessionMcp.cpp` | a case from a file, a CMS id or scans, stored locally or to the CMS, closed as Don't save of Close Case: the steps of `ConsoleTask::CaseSession`, the one a console run goes through; see below |
| `workflow_fastForward` | `Mcp/FastForwardMcp.cpp` | the steps of the active setup without dialogs up to a target, by `ConsoleTask::FastForwardRun`, the run of the console's `fast-forward`; not the Fast Forward button, which opens the dialogs; see below |
| `export_case` | `Mcp/ExportMcp.cpp` | the Final Position ML pack of the open case, as the console's `save` writes it: `ConsoleTask::exportOpenCaseForMl`; written under `MR::ProgressBar`; the files are those written since the start, by the clock of the file system as the report of a run takes it (`fileSystemNow`), but listed through the folders (`filesWrittenSince`); the case file and its viewer preview are `case_save` |
| `case_importData`, `case_addRevision`, `case_resetToNew` | `Mcp/CaseImportMcp.cpp` | gingiva, teeth and landmarks loaded as the console's `open` loads them (`ConsoleTask::importIntoOpenCase`), a setup copied from the first, the case put back to its scans as `reset` does; these functions change the case around `MR::HistoryStore`, so the tools clear the history and say so; they run in the main thread, without a progress dialog, and answer when done; the console's functions skip a missing file with a warning and take a case as fresh, so the tools check every path, load into the main setup made active, refuse `teeth` where the main setup has teeth, a locked setup, the doctor viewer and a tool that keeps the case from saving (`checkSaveAvailable`) |
| `case_screenshots` | `Mcp/ScreenshotsMcp.cpp` | the preview views of the open case, as the console's `screenshots` takes them: `PreviewScreenshots::capturePreviewLook`, shared with it; written into `folder`, or without it the main setup only, its images in the answer as `image` content beside `structuredContent`; the setup, the stage, the camera and the visibility of every object - containers included, which `Visibility::` switches - are put back after; a setup opened for the shots clears the undo history, as `openSetup` does; without `folder` the answer holds at most four images, the final stage from Facial unless asked otherwise; one image alone comes over the REST `/api/` path of MeshLib as raw bytes, without `files` |

## Adding a tool

MeshLib's rules hold for ours - `thirdparty/MeshLib/.claude/mcp-tooling.md`: ids `<area>_<lowerCamelCase>`,
the body through `MR::Mcp::runOnMainThread`, a failure thrown as `std::runtime_error`, state collapsed into one
`status` string for the agent. On top of them:

- A file `<Area>Mcp.cpp` in `source/SmileInspectorCommonPlugins/Mcp/`, its whole body under
  `#ifndef MESHLIB_NO_MCP`, the tools registered in `MR_ON_INIT` inside its anonymous namespace; listed in the
  `.vcxproj` and under the `MCP` filter of the `.vcxproj.filters`. CommonPlugins is linked by every desktop
  application - the main one, the doctor viewer, the patient viewer - and the test programs, so each gets the
  tools and the gate.
- The handler only translates: arguments to a call of DataModelUtils / DentalGeometry, its result to json. A
  computation the agent needs and the application does not have yet goes there, not into the handler.
- The handler runs on a thread of the server. The model is read and changed only inside `runOnMainThread`, which
  gives up after 20 s with an error that tells the agent to wait; a long operation is started there and the
  agent waits for it through `ui_progressStatus`. `McpHelpers::runOnMainThreadOrThrow` is that call for a body
  that answers `MR::Expected<json>`; `McpHelpers` also has the no-case error, the arguments the tools share -
  `revision`, a setup by its index in `case_getInfo`, and `jaw`, `upper` or `lower`, in lower case as the answer
  writes it (`jawName`) - and `rounded`, which keeps float noise out of a measure.
- Nothing about the patient or the doctor goes out - names, birth dates, comments: what a tool answers goes to
  the cloud of the agent's model. A path goes out as a file name, without the folders, which name the user and
  often the patient. MeshLib's tools left open are not held to this: a screenshot shows what the screen shows,
  `ui_listEntries` reads the labels of Case info, `scene_getObject` hands out the scans, and the gate does not close
  them yet.
- A tool that changes nothing passes `readOnly = true` to `addTool`. The MeshLib we pin takes a `bool`; its
  master has `ToolEffect` instead (`ReadOnly` / `NonDestructive` / `Destructive`), so the calls change when
  MeshLib is bumped past #7870.
- Errors and descriptions are English and untranslated: they are for the agent. A reason the application gives
  the user - a disabled plugin, a failed check - is passed on as it is, and the description says it may be translated.

## Long operations on the case

`case_open`, `case_save`, `case_close`, `workflow_fastForward`, `export_case` and the tools of `CaseImportMcp.cpp` go through `McpCaseOperation::run`: the operation is started on the main
thread, the tool waits 20 s for it and answers its result or `busy`; the last one, with its error, is
`lastOperation` of `case_getInfo`. One runs at a time, and none while a progress dialog is up. The steps that wait
run under `MR::ProgressBar` - the session's background runner - so `ui_progressStatus` sees them and the user sees
a dialog; a step that throws there fails the operation instead of leaving it running. The changes of `CaseImportMcp.cpp` and the shots of `case_screenshots`
are the exception: they touch the scene, so they run in the main thread to the end and never answer `busy`.

`case_open` makes a `CaseSession` with `lockCases` (not in the doctor viewer, whose close never unlocks) and
`setKeepsLockAfterStore`: a save to the CMS keeps the lock. The session lives as long as its case: whoever closes
the case - `case_close`, the user, the autosave - ends it on `CasePostClosed`, and the session gives its lock back
itself where `closeCaseSync` does not, as for a case of the CMS saved into a folder, which is then no longer
`isFromCMS`. `case_save` and the other tools that need the session refuse a case the user opened.
`isCaseHasUnsavedChanges()` is true for any case that can be edited, so `case_close` asks for `discardChanges`
unless `case_save` saved the case since it opened or a tool last changed it (`setSavedByAgent`).

`workflow_fastForward` holds a modal `MR::ProgressBar` while the steps run on the main thread: the user can neither
close the case nor open a step beside them, `ui_progressStatus` sees the run, and Cancel stops it before the next step
(`HeadlessRun::stopRequested`). `runSteps` also ends a walk whose jaw pair is no longer the active one, so a step never
reads, or bills, another case. The target is checked before any work as the console checks it
(`resolveFastForwardTarget`). A step on the way that asks AI of the cloud (`asksCloudAi`) needs a sign-in before the
run starts - without one it is not permitted, and the run would walk past it to fail short of the target - and, when
permitted, a case opened from the CMS (`isCaseOpenedFromCMS`, the condition the steps bill under): the console run
may let AI go unbilled, the agent may not. An open dialog of a step refuses the run.

## nlohmann json is the one MRMcp is built with

`MRMcp`'s API passes `nlohmann::json` - the tool function is `std::function<json( const json& )>` - and nlohmann
puts its version into an inline namespace (`json_abi_v3_12_0`): code compiled against another version calls
`addTool` with other types, and it does not link (unresolved external that names the namespace). So there is no
copy of our own. The MSBuild build takes the header from the vcpkg tree, as MRMcp does - `nlohmann-json` comes
with MeshLib's `fastmcpp` and our `inja`; the CMake builds, where MCP is off, take the submodule of MeshLib
(`thirdparty/MeshLib/thirdparty/nlohmann-json`). Never put another `nlohmann/include` on the include path.

## Checking a tool

Start the application with `-mcpPort 7887`, then either

- the REST routes of MRMcp: `GET http://127.0.0.1:7887/api/tools/list`,
  `POST http://127.0.0.1:7887/api/tools/call/case_getInfo` with a json body of the arguments (`{}`); or
- MCP Inspector (`npx @modelcontextprotocol/inspector`), transport SSE, `http://localhost:7887/sse`, as
  `thirdparty/MeshLib/docs/testing_mcp.md` describes.

A refused or failed call answers HTTP 500 with the message on the REST route, an `isError` result over MCP.
