# The Configuration Service

An account does not get a build of its own. It gets the same application as everyone, and a handful
of files from the Configuration Service that bend it: its settings, its colours, its icons, its
libraries. This describes how those files arrive and how each of them joins what the build already
carries.

## Three scopes, merged before they are served

The same file name exists on the service in up to three scopes, and they are a hierarchy:

| scope | holds | needs |
| --- | --- | --- |
| `DEFAULT` | the global set, ours | nothing |
| `ACCOUNT` | what one account changed | an account uuid |
| `USER` | what one person changed | a user uuid |

They are not alternatives. **The service merges them before it answers** — `USER` over `ACCOUNT`
over `DEFAULT` — and the application asks for the result of that merge, never for a layer:
`v1/configurations/effective/<application>/<file name>`. One request, one document, and nothing on
our side knows which scope any particular value came from.

The record of each scope is also chosen by version: it is registered from an application version
onwards and served "up to maxVersion", so a build gets the newest record not above its own version.
A set seeded at a version higher than the build is invisible to it, and that is the lever by which
a change meant for a new build does not reach an old one.

What the log prints beside the file name is the version of what was served, with a mark when it is
a merge:

```
Response about configuration 'UserStyles.json' (version 0.0.0.1/merged, checksum d63bad73…)
Response about configuration 'IconsDiff.zip'   (version 0.0.0.1,        checksum a1b040cc…)
```

The mark only appears on documents that can be merged. An archive cannot be: the download url of
that `IconsDiff.zip` points into one scope's folder, so for a zip the highest scope that has one
wins whole, and an account that sends an icon archive replaces ours rather than adding to it.

The names an application asks for have to exist in `DEFAULT`, if only as empty documents: a start without
`IconsDiff.zip` ends in a dialog. The same empty ones sent to an `ACCOUNT` or a `USER` would wipe what that
account actually configured. What fills the scopes, the deploy script, is not in this repository.

**What `DEFAULT` holds, every signed-in user gets** — and registration is open (`smileinspector-auth`:
"Create Account for Free", plain Cognito sign-up, no invitation needed). A file it serves lands in the
user's cache in the clear. So what we do not hand to everyone - libraries, the preset - belongs in
`ACCOUNT` of the accounts that may have it, not in `DEFAULT`.

## One sync, below the plugins

`ConfigServiceSync` (DataModelUtils) fetches what the start waits for. It is a singleton the setup
hands the main thread and starts before the sign-in, so a token that comes at once - a saved one, a
handed over one - finds it listening. Each layer registers the files it applies (`registerFile`: a
name, a TaskManager priority, whether it is required, an `apply` on the main thread, which answers
whether the file was applied):

* `start()` itself registers `AppConfigDiff.json`, the only file a run without a window needs;
* `PreloadPlugin::start()` registers the look - the theme, the icons, the styles, the marks - and
  the dialog of a required file that never came. The setup calls it before the sync starts, and
  not at all for a console run (`--run` of the application, whose window is hidden, and
  `SmileInspectorConsole`, which has none).

It starts on the token - and in wasm on the folder sync too, since the data folder exists there only
after IndexedDB is read; on the desktop the files are fetched while the window is being made.

* `manifest.json` and the archives it lists go through `ConfigServiceManager`. The archives are
  megabytes, and the point of the checksum below is to fetch them as rarely as possible.
* The files registered are asked about by **one request**, `POST v1/configurations/bulk` (at most
  `cMaxConfigurationsAtOnce` = 50 items, each with a status of its own, matched back by the name it
  repeats through `orderByRequestedFilePaths`), then each is taken from the cache or downloaded by a
  `TaskDownload` of its own into a `UniqueTemporaryFolder` and applied as it lands. A service without
  the bulk request, or an item that failed, leaves the file to ask
  `v1/configurations/effective/…` by itself, with its own attempts. The service is asked at every
  start, because what an account changed through the portal has to show up without a word from
  anyone — but only the answer is fetched each time; the file itself comes from the cache below
  while its checksum stays the same.

Once every file is settled - applied, not provided, or an optional one given up on - and the folders
are synchronized, the sync calls `Application::markInitialized`, and the splash goes.

## Two ways to ask for a file, and which one applies

Everything on the service is fetched one of two ways, and which one depends on a single question:
**does the code know the name in advance?**

* **It does** — then the name is a constant and the file is asked for by it. Six such files, plus
  `manifest.json` itself. No type is involved; the code knows what it wants.
* **It does not** — then the manifest names it, and a `CMSFileType` stands in place of the name.
  The libraries are these: `Simple.zip` and `sample_attachments_lib.zip` appear only as the default
  names of the configuration, and all a manager has to go on is `desc.type != LibraryAttachments`.

So the manifest is the catalogue of files whose names we cannot know — because an account chooses
them, or adds its own. Adding a kind of file to the service means answering that question first: a
new constant if the name is fixed, a new type if it is not.

## The files fetched by name

Each is asked for by a name the code holds, and none of them is in the manifest:

| file | what it carries | where it goes |
| --- | --- | --- |
| `AppConfigDiff.json` | settings over the defaults | a layer of the config chain |
| `UserTheme.json` | the palette an account brands itself with | laid over our theme |
| `UserStyles.json` | the look of widgets | a layer of the style stack |
| `IconsDiff.zip` | icons replacing ours by file name | unpacked into the user resource folder |
| `SquareLogo.svg` | the mark in a square slot | a resource file, written after the icons |
| `WideLogo.svg` | the mark with its wording | a resource file, written after the icons |

**Nothing to take is not an error.** The service answers 404 both for a name it does not know and
for one this account never set, so `downloadConfigurationFile` has a third outcome beside the file
and the failure — `NotProvided`. The start waits for that answer as it waits for a file: an
account that sends no mark keeps ours, and no colour of ours is seen twice because the start went
ahead without waiting.

**A file fetched by name is cached the way a library is.** `downloadConfigurationFile` takes a
`cacheFolder` — `Application::folderConfiguration()`, i.e. `Data/Configuration` beside the user
config — and names the copy there with `Libraries::composeCachedFileName`, the token being the
first sixteen characters of the checksum the service answered with: `IconsDiff.a1b040cc7e3f19d2.zip`.
A copy of that name is taken without downloading (`TakenFromCache`), but only after it is hashed
again: the name alone is not trusted, because the folder is one IndexedDB that every tab and iframe
of the origin writes, persisted after every write, and a start that read it while another was
writing took a copy cut short (SI-4568). A copy that does not match is removed and the file is
downloaded; for the same reason a copy is written under a name of its own,
`IconsDiff.writing<random>.zip`, and renamed. A download that does not match
is used for this run and not cached. A new checksum leaves the old copy behind, and
`removeOtherCachedCopies` drops it once the new one is stored; `NotProvided` drops every copy, so
a file the account took away does not come back from the cache. An answer without a checksum
caches nothing and the file is fetched every time, as before.

**`AppConfigDiff.json` is parsed before it is applied.** `AppConfig::load` throws on a file it
cannot read and wasm catches nothing, so `GlobalConfig::jsonFileError` reads it first with the
reader `loadFromJson` uses. A file that does not parse is logged, its copy leaves the cache, `apply`
answers false and the application starts on its own configuration - settled as any other file, on
purpose: the next start downloads it again. Only the syntax and the root being an object are
checked. A file that parses still throws when it names a field the code reads and the files of the
application lack, or a member unknown to an object the code reads whole; any other name is ignored.

## How each one joins ours

The shape is the same everywhere it can be: **ours is the ground, an account's file is a difference
over it, and what it says nothing about stays ours.** None of them replaces anything wholesale.

* **The config** is an ordered chain of sources, later overriding earlier, built by `buildSources`:
  the json files from the resources directory, then the downloaded `AppConfigDiff.json`, then
  whatever the command line passed. `AppConfig::load` reads the chain anew and raises
  `ConfigParamsChanged`, so a value that arrives late reaches whoever is already running.
  The files an application passes to `AppConfig::Files::setConfig` may add fields the ones before them
  lack (`Source::mayAddFields`): an application built on this repository, OraCAD first of all, keeps
  what only it reads in its own file. The account's file and the command line may only override: a
  field the code reads and the files of the application lack fails the loading, and in wasm with
  nothing but `Uncaught <number>`. So does a required field that is in no file at all.
  No file, that of the application included, may add a member to an object the code reads whole into
  a reflected struct (`technical.personal.InitialScansCleanUp`): the struct has to declare it.
  The applications of this repository still keep every field in `GeneralConfig.json`, their own files
  overriding it; `scripts/check_config_chains.py` holds them to this on CI, which also catches a
  misspelled name.
  A field of an own file that neither the code nor the files before it know ends the application at start, in wasm
  too, when it asks for that, `AppConfig::load( true, true )`, as every application of this repository does; the log
  names the field. A field `GeneralConfig.json` has never does, read or not: `EnvironmentWasm` is read by a wasm build only.
* **The theme** of ours is set at start and stands where the account sends none, or nobody signs in; once the
  account's comes, ours is read anew, the account's palette overlaid name by name, and the references resolved
  afterwards — so a name an account did not brand is worked out from the accent it did brand, and
  does not keep our colour underneath its own. The colour semantics are a subject of their own:
  see [branding.md](branding.md).
* **The styles** are layers. `readStyles` appends the document and rebuilds, laying later over
  earlier key by key, so the built-in styles file is read first at viewer setup and the account's
  over it. A style the account leaves alone is painted as the application painted it.
* **The icons are not merged.** The archive is unpacked into a temporary folder first, so a broken
  one leaves everything as it was; then the user resource folder is cleared and the contents copied
  in. Replacement is by file name at lookup time, not key by key — an account's `logo.svg` inside
  that archive therefore hides ours, which is a way to lose a mark without noticing.
* **The marks** are written as resources and deliberately applied *after* the icons, since the icons
  step clears the folder they live in.
* **The engraving font** travels in the same archive, under `fonts/`. `FontPath` of a preset is a
  file name (`Roboto-Bold.ttf`), and `Utils::Platform::findFontFile` looks for it in
  `userResourceDir()/fonts/` first, then in our `resource/fonts/`, then among the fonts of the application
  (`fontsDir()`, where MeshLib puts its own - Noto Sans, Cousine and the rest). Only the file name counts,
  so a preset saved with the older `resource/Roboto-Bold.ttf` still finds its font. The interface
  fonts ask with `FontSource::BuiltIn` and skip the account's folder: they load at start, before the
  account's arrive, and would differ by platform and by run. So an account's
  `fonts/Roboto-Bold.ttf` replaces ours with no config change, and a font of its own name needs
  `FontPath` in `AppConfigDiff.json` as well. The
  lookup runs once per export, in `ExportDataSupplier::prepareExportContext_`, into the unserialized
  `fontFile` of the params: `DentalGeometry` takes a file and knows no resource folder, and a preset
  keeps the name. A font sent later as a file of its own would go to the same folder, after the
  icons, like the marks.

## The manifest

A library is not part of the build. The application asks the Configuration Service for
`manifest.json`, reads what it lists, and fetches the archives it names — teeth libraries,
attachment libraries. None of them is in this repository, nor built into an application, and neither is
the `manifest.json` we publish. Without a manifest from the service an application has no
library but those of its look-up folders - a cached copy is listed only when the manifest names it.

The service is the only source, and it is asked with the access token of the user. There used to be a
fallback to a bucket of our own, read with a password compiled into the application - in every
installer and every wasm build, so no secret at all (SI-4604). With the service off, or
`Manifest.LoadFromConfigurationService` false, no manifest is fetched and only the built-in libraries
are there (none, but in OraCAD's installer); a kind whose own `LoadFromConfigurationService` is false still takes the copies it has
cached, but downloads nothing. The log says why in both cases.

## A cached copy is named after its checksum

`LibrariesTeethManager` and `LibrariesAttachmentsManager` store a download under
`<name>.<token>.zip` and skip the file when one of that name is already there. The token is the
cache key, and everything turns on it: a library whose token does not change is never fetched
again, however different the bytes on the service.

The token used to be the `version` of the record, raised by hand. Replace an archive and forget
the number, and every client that already holds it keeps the old one — with no error, no warning
and nothing in the log beyond `already exists. No need to download.` That is how the attachments
library of 24.09.26 nearly shipped unseen.

So a record carries a `checksum`, the sha256 of the file, and the token is its first sixteen
characters — enough to tell copies apart, short enough to keep the path well inside the Windows
limit. Content that changes changes the name, and nothing has to be remembered.

`Libraries::composeCachedFileName` falls back to the version whenever the field is empty, so a
manifest written before checksums existed keeps working exactly as it did.

**The checksum is computed, never written by hand.** The deploy script takes it
from the very bytes it is about to upload, and says so when what it finds in the file disagrees.
A number nobody maintains cannot drift from its file.

`version` stays in the record, and it is not a leftover: it answers a different question —
whether the *format* of the archive changed, its layout, what the application should expect
inside — which a hash of the content cannot express.

**Two things are called a version here, and they are unrelated.** The record on the service has
one, an application version from which the configuration applies, served "up to maxVersion" — that
is the `-v` of the deploy script, and the log prints it beside the configuration name. The
`version` inside a manifest record is the other, and it belongs to the file. Mixing them up seeds a
set nobody reads.

## What the manifest may say, and what it must not

The deploy script cuts the manifest down to the libraries that run actually uploads. A record for
a file the service does not hold is a promise the client can only answer with a failed download
and a fall back to the built-in copy, if there is one. It warns the other way round too, naming an
archive that is uploaded and mentioned by no record: nothing will ever ask for it.

A record that names no case type — no `descriptionJson`, an empty object, an empty list — is read
as meaning **every** type rather than none. It used to land in no list at all, which made the
library invisible: neither offered to the user nor fetched.

A downloaded file is checked against its checksum *before* it is moved into place, so a damaged
download never becomes a cached copy, and the copies left by earlier manifests are dropped once a
new one lands, since nothing names them any more.

## The type is read strictly

`CMSFileType` has no reflection macro: it is parsed by name through `magic_enum`, and an unknown
name **throws**. The per-member handler in `Utils/JsonReflections.h` logs and rethrows, the call in
`initDataFromServer` catches nothing, and the exception leaves a `CommandLoop` lambda — which means
terminate on the desktop and abort in wasm, with no dialog and nothing for the user to read.

So a record whose `type` a build does not know does not get skipped. It takes the build down, and
the whole manifest with it. A manifest that names a newly added type therefore belongs only in a
set seeded at the version of the build that knows it; builds below resolve to the earlier record
and never see it.

Making the parse tolerant — reading `type` as a string and mapping it ourselves, with an `Unknown`
for anything else — would end that fragility for good. It has not been done.

## FixtureBase

`CMSFileType::FixtureBase` names the base plate archive an account may keep on the service beside
its libraries: a settings json at the root and the meshes it names. `Libraries::LibrariesFixtureBase`
fetches the ones the manifest lists into `Data/LibrariesFixtureBase` beside the user config and offers them per case
type; nothing is built in, so what the service sends is all there is, and a record without
`descriptionJson` serves every case type. `technical.FixtureBase` switches the fetching like the other
kinds - `LoadFromServer`, `LoadFromConfigurationService`, `LoadFromServerOnlyForCaseTypes` - and the
viewers and OraCAD turn it off, having no export that adds a base.

An archive is read only when one is picked: `Libraries::loadFixtureBaseArchive` (and
`loadFixtureBaseJson` for a json naming its meshes by path) unpacks it, reads the settings into
`DataModel::FixtureBase::Settings` and loads every operation mesh, handing back what the json left out
as warnings. It sits in DataModelUtils and the types in DataModel, so a run without the plugins can take
a base as well; `ExportLazyPlugin` only lists the bases, keeps Load library (an archive) for a file from
disk - and Load JSON in developer mode, a json naming its meshes by paths on disk being a tool to build a
base rather than a way to deliver one - and shows what went wrong.

## Four sources of a library, one order

Every kind - teeth, attachments, fixture bases - lists its files the same way, in
`LibrariesManager::getAvailableLibrariesForCaseType`, highest priority first:

| priority | source | where it comes from |
| --- | --- | --- |
| 1 (highest) | picked by hand | `addFromDisk`, this session only: Load library (and Load JSON in developer mode) of the export, Load library of the attachments |
| 2 | look-up folders | `*.zip` lying directly in `technical.<Kind>.LibrariesLookUpFolders`, read anew on every listing |
| 3 | the service | what the manifest names, cached by checksum |
| 4 (lowest) | built-in | `technical.<Kind>.AvailableLibraries`, files shipped in the resources - only OraCAD ships any |

A file of a higher source replaces one of the same file name from a lower one; picking by hand a file of
a name picked before replaces it too. `AvailableLibraries` lists built-in files only: a case type it does
not list gets none of them, but fetched files name their case types themselves, in the manifest (no
`caseType` - every one), and `LoadFromServerOnlyForCaseTypes` decides which are fetched; files from disk a
case type gets all the same. It once filtered the fetched ones too, and a retainer, absent from it, lost
the `Simple.zip` the service sent for it (SI-4282).
`<Kind>` is `Libraries` for the teeth, `Attachments` and `FixtureBase`. The attachments used to read
folders of loose meshes from their look-up folders; only archives are read now, as for the others.

The name of the archive is not ours to fix - an account calls it whatever it likes - which is why the
type exists rather than a constant file name.

## Every kind is one manager

`Libraries::LibrariesManager` holds what the three kinds share: walking the manifest for the records of
its type, the cache named by checksum, the download from the configuration service, the
checksum before a file is moved into place, dropping copies earlier manifests named, and the list a case
type may take (fetched first, then the built-in ones the configuration lists, for a kind that has such a
list). A kind says only what is its own: `fileType_`, `cacheFolder_`, its configuration keys, and the
hooks - the teeth reset the current library on a new manifest and reload it when the default arrives.
`ConfigServiceManager` hands the manifest to every manager that may fetch. The case type is always the
caller's to pass: no manager asks for the active pair.

## The keys of third-party services

The Jira account bugs are filed with and the key of DentalMesh are not in the code or in the
configuration: `WebServices::requestServiceKeys()` (`WebServices/ServiceKeys.h`) asks
`GET v1/configurations/smileinspector-keys` for them with the access token of the user, each time
they are needed. The service answers a map of names to values. `jira_api_user` and `jira_api_key`
come only together and are kept only together, as `JiraAccount`: a login and its password, never
one from here and the other from there. `dentalmesh_api_key` is there only for a user with the
`allow_ai_cbct_segmentation` or `root_admin` permission.

Nothing of that answer is logged, at any level: the function reads the response itself, past
`parseResponse` - whose error may quote the body - and an error it returns names the HTTP code and
nothing more. `Logs::Sensitive` masks such keys anyway, should a dump of the response reach it: a
key with `apikey`, `password`, `secret` or `token` anywhere in it, and `jira_api_user`. The DentalMesh
key is kept in memory by `DMAPI` for the user who asked it, `signedInEmail()`: another user signed
in, or none, asks again. `forgetApiKey` drops it - the check of the key does so when DentalMesh
refuses it, as after a rotation - and raises a generation, so an answer asked before is not cached
over the forget. The Jira account is asked for first on every report and dropped with it.

The fields that used to hold the keys - `JiraCredentials.email` / `token` and
`DentalMeshAIParams.apiToken` - are gone. No account's config diff ever set them (checked in
the configuration repositories of the clients, every branch and its history); a diff that did
would now stop the application right after signing in, since the reflection refuses an unknown
member.
