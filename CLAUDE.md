# CLAUDE.md — SmileInspector

Working notes for Claude Code in this repository.

## Project at a glance

- **SmileInspector** — dental orthodontic CAD / case management application.
- Built on top of **MeshLib** (public, submodule in `thirdparty/MeshLib/`).
- Plugin host: each `.cpp` under `source/SmileInspectorPlugins/` is a UI plugin registered via `MR_REGISTER_RIBBON_ITEM(...)`.

## Topical playbooks

Read on-demand when the area is in scope:

| When working on | Read |
|---|---|
| Which project may depend on which, the known violations, moving code between layers | [claude_md/architecture.md](claude_md/architecture.md) |
| clang-format, the ignore list, the CI gate, JSON / .editorconfig | [claude_md/formatting.md](claude_md/formatting.md) |
| Asyncify, the wasm async function list, ADVISE | [claude_md/asyncify.md](claude_md/asyncify.md) |
| Console runs: `--task` in both applications, sign-in, the run context, the cases a scenario takes, opening and closing a case, the lock, the end of a run | [claude_md/console.md](claude_md/console.md) |
| Translations / i18n macros / .po editing | [claude_md/i18n-workflow.md](claude_md/i18n-workflow.md) |
| `bom.txt`, the SPDX SBOMs of Windows, macOS, wasm and the Linux console (`scripts/sbom/`), which library versions a build actually used | [claude_md/build-provenance.md](claude_md/build-provenance.md) |
| CI/CD: draft releases and their tags, environments, PR labels, autotests on CI, the self-hosted runners | [claude_md/ci-cd.md](claude_md/ci-cd.md) |
| The MSI installers: what goes in, why `Assembly.wxs` is never edited | [claude_md/installer.md](claude_md/installer.md) |
| Attachment presets: the table, its round trip, the profiles | [claude_md/attachment-presets.md](claude_md/attachment-presets.md) |
| The Configuration Service: what an account's files bend, the manifest, checksums, caching | [claude_md/config-service.md](claude_md/config-service.md) |
| Brand colours, the theme palette, `UserTheme.json` per account | [claude_md/branding.md](claude_md/branding.md) |
| Customizing `GeneralConfig.json` via the config service: the DIFF workflow and merge rules | [claude_md/config-customization.md](claude_md/config-customization.md) — the per-field reference is the annotated [GeneralConfig.json](source/Settings/GeneralConfig.json) itself; the full per-group reference is the client-facing Confluence guide it links |
| MCP: MeshLib's server in the desktop app, our tools in it, the gate in front of MeshLib's, adding and checking a tool | [claude_md/mcp.md](claude_md/mcp.md) |
| Glossary for Russian translation | [locale_tr/ru/GLOSSARY.md](locale_tr/ru/GLOSSARY.md) |

## General patterns

- **Everything that becomes public is written in English.** This repository is public, so that covers code comments, code reviews and comments on GitHub, whatever language the conversation with the programmer is in.
- **`temp/` in the repository root is for temporary files exchanged with the programmer** — reports, drafts, logs, screenshots, intermediate results. It is in `.gitignore`, so nothing in it is committed; don't reference its files from code or documentation.
- **Do not modify `thirdparty/MeshLib/`** — it is an external submodule controlled by the platform team.
- **Never reformat a file a change does not otherwise touch.** The tree is deliberately unformatted; a file gets formatted when a commit already touches it. Use `scripts\apply_clang_format.ps1 -Changed`, never the whole-tree default. See [claude_md/formatting.md](claude_md/formatting.md).
- **Plugin names in constructors** (`SmileBasePlugin("X", ...)`, `RibbonMenuItem("X")`) are ribbon registration keys, matched by the `"Name"` field in `source/SmileInspectorApp/SmileInspectorItems.json` and the `OraCADItems.json` of the OraCad repository (the `*UI.json` layout files reference the same key). Never translate at the constructor site — the user-visible text is the separate `"Caption"` field. The key must also be unique against the items of the libraries we link: `RibbonSchemaHolder::addItem` keeps whichever registers first and drops the other with a `spdlog::warn`, which is how our "Nightguards Generator" once silently lost to a library's plugin and had to become "SI Nightguards Generator".
- **OraCAD lives in its own repository, [MeshInspector/OraCad](https://github.com/MeshInspector/OraCad), and builds on
  this one as a submodule.** It took the application, `VeneerPlugins` (Veneer Generator and the rest), the veneer
  generator itself (once `Geometry/SnapOnSmile`), its installer, mac packaging and CI. What stays here is what a
  veneer case is made of and what our plugins do with one: `Utils::CaseType::Veneer`, `DataModel/Veneer*`, and the
  branches of the shared plugins on that case type - OraCAD runs through those plugins, so removing one breaks it.
  The repository builds our projects from its own solution and CMake tree, which holds this one to three things:
  a `.vcxproj` names the PCH as `$(SmileInspectorSourceDir)Precompiled\Precompiled.h` (`common.props`), never
  through `$(SolutionDir)`; `source/BuildFolder.props` puts the output of every project - MeshLib's too, through `thirdparty/CustomMRProps.props` -
  under `$(SIBuildDir)`, `build\` of this repository unless an `SIBuildDir.props` above its root names another; and the
  root `CMakeLists.txt` includes the file named by `SI_EXTERNAL_APPLICATION` after our plugins, calls its
  `si_external_application_assets()` where the assets are copied, and makes the targets it lists in
  `SI_EXTERNAL_APPLICATION_TARGETS` wait for the translations; the file sets `SI_EXTERNAL_APPLICATION_SOURCE_DIR` to
  its own source folder and adds its targets from subdirectories of it, and only those get our PCH. A function OraCAD calls is exported API: renaming or
  dropping one breaks that repository, which CI here does not build.
- **Every build lands on a draft release, and drafts are never published.** A build that uploads creates the draft
  `Release v1.2.3.4-<env>` and attaches its output there; "the release" of a version means that draft, and nothing
  in this repository is a release in GitHub's sense - so `--exclude-drafts`, `releases/latest` and the `release`
  trigger find nothing, and a script looks a build up among drafts. The git tag on the commit is the draft's tag
  plus `d` (`v1.2.3.4-devd`), production has no environment suffix, and every commit of `main` has a tag and a
  `dev` draft. A pull request reaches a draft of its own (`-pr-test-`) only with the `full-ci` label. Labels,
  environments, the autotests CI runs and the runners: [claude_md/ci-cd.md](claude_md/ci-cd.md).
- **`source/DataModelUtils/i18n.h`** redefines `_tr`/`s_tr`/`f_tr` to route to the "SmileInspector" gettext domain. It is in the PCH, so every `.cpp` of DataModelUtils and above has them without an include; an explicit include left in older files is redundant and goes when a change touches the file. It stays in the PCH on purpose: a file without it would still compile on MeshLib's `_tr` from MRViewer and silently look its strings up in the MeshLib domain. The macros call `Utils::translate` (`Utils/Translator.h`), which hands the text to the translator the application installed: `AppUtils::ViewerSetupBase` installs `MR::Locale`, the console none, and gets the English original. Nothing below DataModelUtils translates: DataModel marks its user-visible errors with `_t` and returns them untranslated, and the caller that shows one passes it through `translateError`, which leaves `MR::stringOperationCanceled()` untouched because callers compare against it.
- **Translation catalogs** are extracted into `locale_tr/ru/*.po` by a GitHub Action that is dispatched by hand and lands its result on a branch of its own, never on yours — so a string translated on the branch that introduces it needs its `msgid` added by hand, and the stale `#:` line numbers are not yours to fix. Do not hand-edit `.pot` templates; only fill in `msgstr` in the `.po` files. See [claude_md/i18n-workflow.md](claude_md/i18n-workflow.md).
- **Avoid `try`/`catch`** — the WASM build is compiled without exception support. Don't use `try`/`catch` unless a critical library API genuinely requires it; when unavoidable, guard the block with `#ifndef __EMSCRIPTEN__ ... #endif` so it is excluded from the WASM build.
- **Do not use `std::thread`** — use `tbb::task_group` for background/async work (established pattern: an async-task member, e.g. `tbb::task_group aiTaskExecutor_;` in `SegmentationPlugin.h` / `ArticulationPlugin.h`). The WASM build is **multithreaded** (emscripten pthreads, `-mt` targets), and there every `std::thread` takes a Worker of the pthread pool (`PTHREAD_POOL_SIZE=navigator.hardwareConcurrency`) on top of the ones tbb already holds: when the pool ran out, the application hung, and finding why took long. A task group runs on the threads tbb has, and takes none. MeshLib's `ProgressBar` still runs its task on a `std::thread`, so during an operation the pool has one Worker less. A request nobody waits for is `WebServices::sendRequestWithoutWaiting`. Back onto the main thread go by `Threading::MainThread` (`DataModelUtils/MainThread.h`): `post` does not wait, `runAndWait` blocks the caller until done and runs inline when already on the main thread. Never `MR::CommandLoop::runCommandFromGUIThread`: it throws when the command cannot run, and MeshLib keeps it for python bindings and MCP tools.
- **A request a thread waits for goes through `WebServices::sendRequestAndWait`.** A request is a `WebServices::Request` (`Request.h`): it has no `send` and no `setAsync` of its own, only the functions of `RequestSending.h` send it, and which one is called says whether the caller waits. Those functions are written twice, once per platform, with no `#ifdef` inside: `RequestDesktop.cpp` sends on cpr, always synchronously; `RequestWasm.cpp` goes through `MR::WebRequest` and is the only file that knows that class. A change of one is looked at against the other. The helper (`source/DataModelUtils/WebServices/RequestSending.h`) sends asynchronously and waits with deadlines of its own when it is called off the main thread in wasm, and stays synchronous everywhere else, so desktop and console keep the behaviour they had. Its deadline is confirmed by the loop that delivers the response: past it, one empty command through `MR::CommandLoop` shows the loop has run and a second, sent a second later, that JS has had its turn to queue the response ahead of it - so a background tab or a sleeping laptop, where the loop stands still for minutes, is waited out instead of failed. A synchronous request, which the helper sends in wasm only where it cannot wait, does not wait on its thread there: `MR::WebRequest` proxies the call to the main thread - the browser's own thread, the one that draws, since nothing is built with `PROXY_TO_PTHREAD` - and runs a **synchronous XHR** there. That XHR blocks inside JS instead of unwinding through asyncify, so the browser runs no event loop while it waits: no frames, no input, and no timeout at all — `MeshLib/wasm/web_request.js` sets one only for an asynchronous request. When the network drops, `send()` throws out of the proxied call, the response callback never runs, the task never finishes and the thread that sent it waits forever; repeat that on a timer and the application dies (SI-4203). Where the request is a plain json call, `WebServices::RequestSync` (`WebApi.h`) already is that wrapper: it holds a `WebServices::Request` for the caller to fill, keeps the timeout the wait needs, and answers with `post()` / `get()` - `makeAuthorizedRequest` hands one back with the token and the headers already on it, or an error when there is no token - web authorization off included - and then nothing is sent. A download is `WebServices::downloadFileSync`. Some still wait on the main thread of a window, and the helper says so in the log at each, "cannot wait here" in wasm, "on the main thread of the window" on the desktop: the log is the list of what is left to move off it. How a request moves off the main thread of a window, and which are left, is in [claude_md/architecture.md](claude_md/architecture.md). Where no thread may wait at all - the single threaded wasm build, whose only thread is the main one - `WebServices::sendRequestAsync` sends the request asynchronously and hands the response to a callback on the main thread, as `WebLogService` does there; elsewhere it keeps waiting on its worker. On the desktop `sendRequestAsync` is `sendRequestWithoutWaiting`.

  **The access token: one sign-in at a time, and a caller that does not wait asks `getAccessTokenAsync`.** A refresh is a whole sign-in - `/auth/refresh`, then the rights - and `WebAuthorization` runs one at a time per refresh token (`SignInInFlight`, `joinSignIn_`): a worker that finds one under way waits for its result, an asynchronous caller is told by its end, so the same request is never sent twice. An answer is taken only while the session it was sent for is still the session - checked under the lock its state is written under (`acceptSignInTokens_`, `takeSignInPermissions_`, `setUpdatedPermissions_`): a sign-out, another account or a token handed over ends it, and a late answer is dropped, never written over the new session. Whether one was dropped is told by that state, never by the text of the error, which may be translated. `getAccessTokenAsync( onToken )` is the pair of `getAccessTokenRefreshIfNeeded()` for whoever does not wait: a token that needs no sign-in at once, an expired one renewed without waiting in wasm and on a worker on the desktop. **Still deferred:** the main thread never waits for a sign-in under way on a worker - its answer may need the main loop - and sends its own, with a warning; and a synchronous caller on the main thread still renews the token synchronously, with "cannot wait here" in wasm ("on the main thread of the window" on the desktop). A timer in `WebAuthorization` refreshing before the token expires would end both; `asyncAuthorizationTask_` is not it, it runs only while unauthorized.

  **A download into a file waits for nobody in wasm, a synchronous one included.** `MR::WebRequest` sends it with `fetch` through `web_req_async_download`, which reports with `async` hard-coded to true, and the branch that would download synchronously is compiled out of a pthreads build - the log says so and the call returns at once, before the file exists. So a download is waited for by `WebServices::sendRequestAndWait`, or by `WebServices::downloadFile` (`CMSCommunication.h`), which does the waiting itself; a response callback must never capture a local by reference and be read right after `send`, as `SegmentCBCTWithAINetworkUtils.cpp` still does - there the reference is dangling by the time the file arrives.

  Two things to remember when a request becomes asynchronous in wasm. Its response comes back through `MR::CommandLoop`, and `addCommand_` posts an empty event that draws a frame; `LastActivityTime` counts any frame as work on the case, so a background sender has to keep its own frames out of that count with `skipCaseActivityFrames()`, or a case left alone never reaches the inactivity that closes it. `RequestWaitSettings::wakeViewer` is there for a request nobody draws: it drops the extra event the helper itself posts, though not the one the command loop posts, and has the frame of that one skipped through `Threading::setOwnEventHandler` (`DataModelUtils/MainThread.h`), which `LastActivityTime` registers - the pings of the wait are skipped the same way, and so is a command posted by `MainThread::postOwn`; a plugin that redraws for the background asks `LastActivityTime::redrawWithoutActivity()`. So a sender through `sendRequestAndWait` only sets `wakeViewer = false`, as `WebAuthorization` does, and `sendRequestAsync` skips the frame of its response the same way; the autosave, which goes another way, still calls `skipCaseActivityFrames()` itself.
- **`MLHelpers::fatalError` never comes back, so nothing is written after it.** It is `[[noreturn]]` (`source/Utils/FatalErrors.h`) and ends in `std::terminate()`, the same in Debug and in Release — unlike `assert( false )`, which vanishes from Release and leaves the function to carry on with the state it just called impossible. The compiler knows the call does not return: it will not ask for a value on that path, so a `return` after it is dead code, and a `switch` over an enum needs no fallback branch beyond the `fatalError`. Twenty such leftover `return`s are still scattered around (`ToothStages.cpp`, `CaseManagement.cpp`, `Reflection.h`, `global_config.*`) — don't copy them, and prefer `fatalError` with a message over a bare `assert( false )` where the state is genuinely impossible rather than merely unexpected.
- **A mesh object's mesh is read through `meshPtr()`, never `mesh()`.** Since MI v2.5.9.437d MeshLib deprecates `ObjectMeshHolder::mesh()` (#6820): it hands out a `shared_ptr<const Mesh>` through a `reinterpret_cast`, which is undefined behaviour. `meshPtr()` gives a raw pointer instead - fine wherever the mesh is used on the spot (`*obj->meshPtr()`, `obj->meshPtr()->…`, `if ( obj->meshPtr() )`). A function that takes a `shared_ptr<const Mesh>` only to dereference it takes a `const MR::Mesh&` instead. Where a `shared_ptr` is really kept - past the call, in a lambda, as a `weak_ptr` - `DentalMeshObject::sharedMesh()` gives one, read-only. Never `data().mesh`: it is a `shared_ptr<Mesh>`, and a mesh is shared between objects - `DentalMeshObject::varMesh()` copies it before a change, counting the owners in `LinksMeshesCounter` - so that pointer changes it under all of them; `varMeshPtr()` skips the copy the same way, so a change goes through `varMesh()`. No old call remains, and a deprecated call is an error - C4996 with warnings as errors on Windows, `-Werror=deprecated-declarations` on Linux and wasm: a `mesh()` does not build, and neither does any other call MeshLib marks deprecated - `polyline()` of a lines object, `MR::GetExeDirectory()` (ours is `Utils::Platform::exeDir()`). A new one, a `varMeshPtr()`, and a `data().mesh` outside `DentalMeshObject.h` are flagged by `scripts/check_deprecated_calls.py`, which format-check runs over the lines a branch adds.
- **A path and a string convert through `PathUtils`, never through MeshLib's helpers.** `PathUtils::stringToPath` (`source/Utils/PathUtils.h`) replaces `MR::pathFromUtf8` - it also makes the separators native - and `PathUtils::pathToString` replaces `MR::utf8string` and `generic_u8string()`, giving forward slashes by default, the way a key on the server is written. Some 270 older calls still go to MeshLib directly; don't copy them, and switch the ones a change already touches.
- **Runtime logs (local Windows build)** are written to `%LOCALAPPDATA%\Temp\MeshLib\Logs` (e.g. `C:\Users\<user>\AppData\Local\Temp\MeshLib\Logs`), one `MRLog_<date>_<time>.txt` per run; the newest file is the current session.
- **In wasm `Application::dataFolder()` holds only what every tab writes the same.** It is one IDBFS mount point with `autoPersist`, and a tab writes it back whole: IDBFS `reconcile` deletes from IndexedDB whatever the tab does not hold (`src/lib/libidbfs.js`), so a file another tab wrote after this one had read the folder is gone at this tab's next write. Fetched configuration and libraries survive that - they come again - but a folder each tab fills with its own does not. Such a folder is a `Utils::PersistentFolder` outside `Data`: a mount point of its own, with a database of its own, written back only when asked, in one transaction. The copies of autosave are kept so (`Application::folderAutosave()`, `backup<case>`). What a running instance has in hand, as opposed to what one left behind when it ended, is marked by a `Utils::InstanceLock` - a file locked by the OS on the desktop, a Web Lock in wasm - which goes with the instance, crashed or not.
- **A serialized field added or removed means a new case format version, bumped in two places.** The reflection that reads a case (`Utils/JsonReflections.h`) treats both a member it cannot find and a member it does not know as an error, not as something to default or skip — so a field you add stops old builds from opening new cases, and old cases from opening at all unless the field is a `std::optional`. An enum field has a second way out: an `adl_defaultDeserializedEnumValue( YourEnum )` overload declared beside the enum lets it deserialize from a null, so a case saved before the field reads it as the value that overload returns instead of failing — no `allowMissingItems` needed at the call site. Neither escape helps in the other direction: an old build still rejects the new member outright, which is what the version bump is for. Raise `ApplicationDataModelVersion` in `source/DataModel/Case.h` **and** add an entry to `validateMethods` in `source/DataModel/Validating.cpp`: that table is indexed by the version being left behind, so without the entry every case of the previous version reads past the end of it. Keep the changelog comment above the constant current — it is the only place the reason for a version is written down.

  **This is about the reflection, and not every serialized field goes through it.** An object of the scene writes its own fields by hand — `Jaw::serializeFields_` puts `root["Articulation"]` there, and `Jaw::deserializeFieldsDental_` reads every key under `if ( !root["X"].empty() )`. A key that is missing is skipped and a key that is unknown is never looked at, so a field added there costs no version at all: an old case opens, and an old build opens a new case. `alignedToCbct_` was added that way. The rule to go by is what an old build does with a new case: **if it cannot open one without failing, the version is raised, no argument.** If it opens one and only drops the field when it saves, weigh what is lost — a silent loss can still be worth a version, a note that nobody reads may not be.
- **Don't re-`#include` headers already in the PCH** (source/Precompiled/Precompiled.h) from `.cpp` files of PCH projects — they're redundant, `DataModelUtils/i18n.h` included. The reverse holds too: a header that goes into the PCH must not pull in the `exports.h` of a project that consumes the PCH (DataModelUtils and everything above it). The PCH is built once by `Precompiled`, where no `*_EXPORTS` is defined, so the macro is baked in as `dllimport` and the project defining those functions fails with C4273. That is why `DataModelUtils/i18n.h` is header-only and the exported dictionary lives in `DataModelUtils/L10nDictionary.h`. CMake puts the same PCH in front of every target, the lower ones too: under Clang (wasm, Linux, mac) each target compiles it into a PCH of its own (`target_precompile_headers`, root `CMakeLists.txt`), under GCC it is read as text through `-include`, which costs ~20 s in every unit.
- **Include order: blocks separated by a blank line, strictly alphabetical inside each block.** The file's own header comes first, then the blocks follow the solution hierarchy, from the current project outwards:

  ```
  own header (a .h starts with its "exports.h" instead, right after #pragma once)

  current project

  SmileInspectorCommonPlugins

  SmileInspectorBasicUtils

  DataModelUtils

  DentalGeometry

  DataModel

  Geometry

  JiraAPI, Settings, Utils   // the Core projects are peers: one alphabetical block

  MRCommonPlugins

  MRIOExtras, MRMcp, MRMesh, MRSymbolMesh, MRViewer, MRVoxels   // peers too: one alphabetical block

  the rest of the third-party libraries in <>, alphabetical

  boost

  standard library in <>, strictly last
  ```

  When adding an include, sort the whole block you put it into — don't just append to it. In a header
  `#include "exports.h"` (or `"../exports.h"`) is a block of its own: it goes first, right after `#pragma once`,
  followed by a blank line — it carries the export macro the declarations below need, and nothing else.
  `scripts\sort_includes.py --changed` does all of this, under the same rule as the formatter — only the
  files a commit already touches. It leaves a file whose include region holds a preprocessor condition to
  hand and says so. See [claude_md/formatting.md](claude_md/formatting.md).

  DataModelUtils stands above DentalGeometry since 2026-12-08 (see [claude_md/architecture.md](claude_md/architecture.md)),
  so its block comes first. Files written before keep DentalGeometry first: they are not resorted in a sweep, only
  when a change touches them, as anything else of the formatting; a new file is written in this order.
- **`SmileInspectorCommonPlugins` is not in the patient viewer's wasm build, and wasm is what that
  application is for.** Its `CMakeLists.txt` links `SmileInspectorBasicUtils` and
  `SmileInspectorPatientViewerPlugins` and nothing else of ours; `Utils`, `DataModel` and the rest come
  transitively through BasicUtils, which links them `PUBLIC`. The desktop `.vcxproj` does reference
  CommonPlugins, so a thing put there compiles and links on Windows and breaks the web build nobody runs
  locally. The wasm link sets, which decide where shared code may live:

  | application | links (ours) |
  |---|---|
  | `SmileInspectorApp` | BasicUtils, CommonPlugins, Plugins, DataModel, DataModelUtils, DentalGeometry, Geometry, Settings, Utils |
  | `SmileInspectorViewer` | BasicUtils, CommonPlugins, ViewerPlugins |
  | `SmileInspectorPatientViewer` | **BasicUtils, PatientViewerPlugins** |

  So `SmileInspectorBasicUtils` is the highest layer all three applications reach, and anything the
  patient viewer calls belongs there or below - `AppTheme` is there for that reason. CommonPlugins is
  for what only the main application and the doctor viewer need.

- **The `Coloring::` family sits in BasicUtils because `MR::Palette` is a colour ramp and a legend
  widget in one class.** `PaletteColoringUtils` and `ScansColoringComputer` (and
  OraCAD's `VeneerThicknessColourMap`) compute vertex colours - and the very same `MR::Palette` object they interpolate through
  (`palette_->getColor( … )`) is what four plugins draw as a legend (`palette_->draw( … )`), after the
  labels and the discretization were set during `updateSettings`. Computation and drawing therefore
  cannot be separated by moving files: the object is shared. Since `MR::Palette` belongs to MRViewer,
  the family cannot sit in a computational project without dragging a viewer widget into it, which is
  why it lives beside `ColorTeeth` and `ColorGingiva` rather than in `Geometry`, where it used to be.

  The cost is that a non-GUI consumer cannot reach it. `SmileInspectorConsole` links
  `DataModelUtils DentalGeometry Geometry Settings Utils` and nothing of ours above that; today it
  touches no colour at all, and `-collisions` reports signed distances as numbers. If a console mode
  ever needs colouring, there are two ways out, in this order:

  1. **Split `DistanceColorMap` from `MR::Palette`.** Our own type is already the wrapper - it just
     delegates everything to the palette today. Let it own the colours and the mapping, and let the
     plugins build an `MR::Palette` from its labels only to draw the legend. This is the right fix and
     it frees the computation to live anywhere. It is not free: `MR::Palette::getColor` has to be
     reproduced exactly, discretization and `FilterType::Linear` / `Discrete` included, or the
     occlusogram and the veneer thickness shift in colour silently, with nothing failing to compile.
  2. **Move the family to `DentalGeometry`**, which the console and both plugin projects all link.
     Cheap and mechanical, but it puts a viewer widget back into a computational project - the same
     objection one floor up.

- **A UI element lives in `ImGuiHelpers` and its styled wrapper in `SI::UI`.** `source/SmileInspectorCommonPlugins/UIUtils.h` holds the drawing and nothing about the look: it pushes no style of its own, so a caller that has already pushed one — a widget under `HelpersUI::WithStyle`, a table cell, a toolbar — gets what it asked for. `SIUIElements.h` holds what the design names: `sectionHeaderInline` is `ImGuiHelpers::separator` under the `SectionHeaderInline` style, `SI::UI::button( ButtonType, … )` is `ImGuiHelpers::button` under the look of that type. The pair of `buttonIconicSvg` below is the same rule said for icons. When an element exists in both, the `SI::UI` one is a one-line forward into `ImGuiHelpers` plus a style guard — if it is doing more than that, the drawing has leaked into the wrong layer. Colours and sizes come from `SmileInspectorStyles.json` through `SI::UI::styleColor` / `styleFloat`, never from literals at the call site; before adding a style, look for one that already says the same thing — the headers of a dialog block are already described by `SectionHeaderInline` and `SectionHeaderTitle`.
- **A message to the user is our modal, never MeshLib's.** `MR::showError` and `MR::showModal` are not used in this repository: an error or a warning the user has to read goes through `HelpersUI::ImGuiShowModalDialog` (`source/SmileInspectorCommonPlugins/UIShowModal.h`) with a `ModalDialogType`, a translated `name` and its `texts`, and the log gets the English line beside it. Code that still calls MeshLib's is replaced when a change touches it.
- **Icons are SVG; PNG is deprecated.** New icons go to `source/SmileInspectorBasicUtils/resource/svg/` (shared by every app) and are drawn with `buttonIconicSvg`, which comes in two layers. `SI::UI::buttonIconicSvg( ButtonType, … )` is for a button that carries its own look — a dialog button. `ImGuiHelpers::buttonIconicSvg( … )` is the unstyled one, for a button inside a widget that already pushed its style (`HelpersUI::WithStyle`, a header toolbar, a table cell) or whose palette lives outside the styles json, such as the ribbon's `MR::ColorTheme`: the `ButtonType` guard would otherwise override the surrounding style and draw a frame over it. A group of which one is on is `SI::UI::buttonIconicUniqueSvg`, a button that stays on or off is `SI::UI::pushButtonIconicSvg`. Don't add new PNGs, and prefer moving a button to SVG when a change already touches it.

  **A ribbon item's icon is an SVG too.** MeshLib's `RibbonIcons` reads `.svg` beside `.png` since `5127376`: a drawing made for the size of its folder (`X0_5` - 16 px, `X0_75` - 24, `X1` - 32, `X3` - 96), rasterized at the width asked for. A new ribbon icon is `resource/icons/X1/<Name>.svg`, and that alone draws it at every size; add `X0_5` only when 16 px needs a simpler drawing. The old PNGs are replaced one item at a time, when a change touches the item, all its sizes in one commit: a PNG within 100-105% of the width still wins over an SVG of the same name, so an icon in both formats looks different at each UI scale, and `scripts/pack_si_icons.py` fails the build on one. The drawing must pass MeshLib's rasterizer (`MRIOExtras/MRSvg.h`), which is not lunasvg: `<text>`, `<image>`, `mask` and `filter` are errors, `clip-path` is ignored, and an icon it cannot draw is an empty button with `Cannot rasterize icon` in the log. `scripts/SI_icons_update.py`, which files the designer's icons by size, still takes PNG only.

  `resource/icons/` holds only the icons of ribbon items, and it reaches the build only inside `resource/icons-<app>.zip`, which `scripts/pack_si_icons.py` packs for every build - CMake's `si_pack_icons` and `source/PackIconsWithApp.targets`, which every `.vcxproj` of an application imports - an application's own icons over the shared ones by name: `RibbonIcons` reads nothing else once a zip is there, so every `.vcxproj` Content item and every CMake `file(COPY …/resource …)` leaves the folder out. There is no `independent_icons` any more. The project `SmileInspectorBasicUtils` copies the shared `resource` folder beside every program, as `PreserveNewest`; an application copies its own `resource` as `Always`, which lands later, so its file of the same name replaces the shared one (both `png/splash.png` and `svg/splash.svg` for the splash). Never mark the shared folder `Always`: the two would be copied at once, in any order. A picture the code opens by path - the tooth chart atlases and schemas, the logo of the PDF report, the splash, a layout texture - lives in `resource/png/`, in a subfolder of its own when one widget owns several (`png/toothchart/`), and its path comes from `ImGuiHelpers::getPngFileByNameFromResource( "toothchart/upper.png" )`, the pair of `getSvgFileByNameFromResource`; never build `Utils::Platform::resourceDir() / "resource/…"` by hand. The name of an svg the code draws is a constant in `SIUIElements.h` (`cMouseLeftIcon`, `cInfoIcon`, …), so a renamed file fails to compile instead of drawing nothing.
