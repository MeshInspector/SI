Welcome to Smile Inspector!

## Build with VS2026 on Windows
### Ensure the following versions: MS Visual Studio 2026 (v18, toolset v145) or newer, MS Windows 11 SDK V10.0.26100 or newer 
### Download sources from GitHub
```sh
$ git clone --recurse-submodules https://github.com/MeshInspector/SI.git
```
### Preparing Third Parties
Some third parties are taken from vcpkg, while others (missing in vcpkg) are configured as git submodules.

### Vcpkg
1. Please install vcpkg, and integrate it into Visual Studio (note that vcpkg requires English laguage pack installed in Visual Studio):
    ```sh
    $ git clone https://github.com/Microsoft/vcpkg.git
    $ cd vcpkg
    $ git checkout 2026.10.16
    $ .\bootstrap-vcpkg.bat
    ```
    More details here: [vcpkg](https://github.com/microsoft/vcpkg).

2. Install Python3 (https://www.python.org/downloads/). Version 3.12 is recommended (please, refer to MeshLib requirements)

   Install [AWS CLI v2](https://awscli.amazonaws.com/AWSCLIV2.msi). Once installed, reopen PowerShell or CMD. This will allow you to use the vcpkg binary cache from our aws s3, which will speed up the installation process and reduce the required disk space.
 
4. Execute **SmileInspector/thirdparty/install.bat**. It chains MeshLib's script with our requirements added, so a single call installs the MeshLib and SmileInspector packages at once.
    ```sh
    $ cd vcpkg # unless you are not there (or add vcpkg to PATH)
    $ ../SmileInspector/thirdparty/install.bat
    ```
5. Open Power Shell or GitBash with **admin rights**. Integrate vcpkg with installed packages to Visual Studio 2026
    ```sh
    $ .\vcpkg.exe integrate install
    ```
6. Open solution file **SmileInspector/source/SmileInspector.sln** in Visual Studio 2026. Build it and run. The solution also includes **SmileInspectorConsole** (headless CLI) under *5. Applications*; set it as the startup project if you want to debug the console executable.

# Web version of the SmileInspector (Linux/WSL build)

## Install Emscripten SDK (once):

Install Emscripten (find more on [emscripten official page](https://emscripten.org/docs/getting_started/downloads.html))
```sh
git clone https://github.com/emscripten-core/emsdk.git
cd emsdk
git pull # optional
./emsdk install 4.0.19 # must match the emscripten/emsdk image of the wasm workflows; apply thirdparty/MeshLib/docker/patches/emscripten-26582.patch too (UpdateMeshLib.md)
./emsdk activate 4.0.19
```

### Check Python3

Check that Python 3 is installed to your system and available from shell:
```sh
python3 --version
```
If you don't have Python, install.
Installation instructions depends from your system, for example, for Debian
 based distributives like Ubuntu, following command should work:
```sh
sudo apt update
sudo apt get install python3
```

### CMake
Like a "Check Python3" chapter, check CMake existance:
```sh
cmake --version
```
And install it if this is required:
```sh
sudo apt install cmake
```

## Building the code:
First of all, go to the Emscripten SDK folder and invoke 
```sh
source ./emsdk_env.sh
```
This command is necessary to bring EMSDK settings prerequisites into the system environment and should 
be performed once on start for each terminal session, because these settings has session only living time.

Then go to the SmileInspector repository folder and invoke (from the root repository folder), consistenly:
```sh
scripts/build_wasm_thirdparty.sh
```
to build thirdparty libraries, and then, finally
```sh
scripts/build_wasm_source.sh
```

## `build_wasm_thirdparty.sh`

Builds all third-party libraries required by Segmentor for the WebAssembly target.

The script runs `build_thirdparty.sh` under a configured Emscripten environment. It accepts simple flags to control the WebAssembly target architecture and the threading model, then exports the corresponding environment variables and invokes the underlying build.

### Usage

```bash
./scripts/build_wasm_thirdparty.sh [options]
```

### Options

| Option           | Description                                              |
|------------------|----------------------------------------------------------|
| `-wasm32`        | Build for the `wasm32` target.                           |
| `-wasm64`        | Build for the `wasm64` target. **(default)**             |
| `-singlethread`  | Build a single-threaded version (no `pthread`).          |
| `-multithread`   | Build a multi-threaded version (uses `pthread`). **(default)** |
| `-h`, `--help`   | Print usage information and exit.                        |

Only one architecture flag (`-wasm32` or `-wasm64`) and one threading flag (`-singlethread` or `-multithread`) need to be provided. The flags can be combined in any order; later flags override earlier ones.

### Environment variables

The script reads the following environment variables before activating the Emscripten toolchain:

| Variable | Required | Description                                                              |
|----------|----------|--------------------------------------------------------------------------|
| `EMSDK`  | optional | Path to a pre-installed `emsdk`. If not set, the script tries `$HOME/emsdk`, then `/opt/emsdk`. |

The script then exports the following variables for the underlying `build_thirdparty.sh`:

| Variable                  | Values                              | Description                          |
|---------------------------|-------------------------------------|--------------------------------------|
| `EMSCRIPTEN_WASM64`       | `ON` / `OFF`                        | Set to `ON` when `-wasm64` is used.  |
| `EMSCRIPTEN_SINGLETHREAD` | `ON` / `OFF`                        | Set to `ON` when `-singlethread`.    |

## `build_wasm_source.sh`

Builds the Segmentor (or related) project source for the WebAssembly target.

The script optionally rebuilds the third-party libraries first, then activates the Emscripten environment and runs `build_source.sh` with the appropriate positional arguments derived from the provided flags.

### Usage

```bash
./scripts/build_wasm_source.sh [options]
```

### Build configuration options

| Option           | Description                                              |
|------------------|----------------------------------------------------------|
| `-wasm32`        | Build for the `wasm32` target.                           |
| `-wasm64`        | Build for the `wasm64` target. **(default)**             |
| `-singlethread`  | Build a single-threaded version (no `pthread`).          |
| `-multithread`   | Build a multi-threaded version (uses `pthread`). **(default)** |

### Project options

| Option                    | Description                                                                 |
|---------------------------|-----------------------------------------------------------------------------|
| `-rebuild-all`            | Run `build_wasm_thirdparty.sh` before the source build.                     |
| `-project <name>`         | Choose the project to build. Allowed values: `SmileInspector` **(default)**, `SmileInspectorViewer`, `SmilePatientViewer`. |
| `-h`, `--help`            | Print usage information and exit.                                           |

Flags can be combined in any order; later occurrences override earlier ones. The `-project` flag requires a value as the next argument.

### Environment variables

The script reads the following environment variables before activating the Emscripten toolchain:

| Variable | Required | Description                                                              |
|----------|----------|--------------------------------------------------------------------------|
| `EMSDK`  | optional | Path to a pre-installed `emsdk`. If not set, the script tries `$HOME/emsdk`, then `/opt/emsdk`. |

The script then exports the following variables for downstream scripts:

| Variable                  | Values                              | Description                          |
|---------------------------|-------------------------------------|--------------------------------------|
| `EMSCRIPTEN_WASM64`       | `ON` / `OFF`                        | Set to `ON` when `-wasm64` is used.  |
| `EMSCRIPTEN_SINGLETHREAD` | `ON` / `OFF`                        | Set to `ON` when `-singlethread`.    |

# Web version of the SmileInspector (Windows build via MSYS2)

## Install MSYS2
Run the installer:
```
SmileInspector/thirdparty/MeshLib/scripts/mrbind/install_deps_windows_msys2.bat
```
Open the MSYS2 shell at `C:\msys64_meshlib_mrbind\msys2.exe` and install `patch`:

```bash
pacman -S --noconfirm patch
```

## Install Emscripten SDK (once):

Install Emscripten from a Windows CMD shell (find more on [emscripten official page](https://emscripten.org/docs/getting_started/downloads.html))
```
git clone https://github.com/emscripten-core/emsdk.git
cd emsdk
git pull # optional
emsdk install 4.0.19 # must match the emscripten/emsdk image of the wasm workflows; apply thirdparty/MeshLib/docker/patches/emscripten-26582.patch too (UpdateMeshLib.md)
emsdk activate 4.0.19
```

## Install build tool (once):
In general, we need only an additional build utility - Ninja.

### Ninja
Download binary release for your platform:
https://github.com/ninja-build/ninja/releases

Extract ninja executable to some permanent directory and add path to it to the system PATH. (Must!)

Check Ninja availability from CMD shell:

```sh
ninja --version
```

### Python3
If you have Python3 already installed at your system, skip this chapter.
 
Visit Python web site and follow installation instructions from there. 
https://www.python.org/downloads/windows/

### CMake
If you have CMake already installed at your system, skip this chapter.
 
Visit CMake web site and follow installation instructions from there. 
https://cmake.org/download/ 


## Building the code:

## Windows MSYS2 build wrappers for developers (`build_*_via_msys2.bat`)

A family of Windows batch files located in the `wasm/` directory that activate the MSYS2 / Emscripten environment and invoke the corresponding `build_wasm_*.sh` script with preset flags. They are thin wrappers around the shell scripts and exist only to make builds runnable from a regular Windows `cmd.exe` (or by double-clicking the `.bat`).

### Common usage

```cmd
build_<variant>_via_msys2.bat [-emsdk <path>]
```

The `-emsdk` flag is optional; if omitted, the path from `_setup_paths.bat` (default `C:\emsdk`) is used.

### Available wrappers

| Script                                           | Underlying call                                                            | Purpose                                                       |
|--------------------------------------------------|----------------------------------------------------------------------------|---------------------------------------------------------------|
| `build_full_wasm32_via_msys2.bat`                | `build_wasm_source.sh -wasm32 -multithread -rebuild-all`                   | Rebuild third-parties, MeshLib and SmileInspector for `wasm32`. |
| `build_full_wasm64_via_msys2.bat`                | `build_wasm_source.sh -wasm64 -multithread -rebuild-all`                   | Rebuild third-parties, MeshLib and SmileInspector for `wasm64`. |
| `build_thirdparty_wasm32_via_msys2.bat`          | `build_wasm_thirdparty.sh -wasm32 -multithread`                            | Build third-party libraries and MeshLib for `wasm32`, multi-threaded.     |
| `build_thirdparty_wasm32_single_via_msys2.bat`   | `build_wasm_thirdparty.sh -wasm32 -singlethread`                           | Build third-party libraries and MeshLib for `wasm32`, single-threaded.    |
| `build_thirdparty_wasm64_via_msys2.bat`          | `build_wasm_thirdparty.sh -wasm64 -multithread`                            | Build third-party libraries and MeshLib for `wasm64`, multi-threaded.     |
| `build_source_wasm32_via_msys2.bat`              | `build_wasm_source.sh -wasm32 -multithread -project SmileInspector`        | Build MeshLib if not exists and SmileInspector for `wasm32`, multi-threaded.|
| `build_source_wasm64_via_msys2.bat`              | `build_wasm_source.sh -wasm64 -multithread -project SmileInspector`        | Build MeshLib if not exists and SmileInspector for `wasm64`, multi-threaded.|
| `build_source_viewer_wasm32_via_msys2.bat`       | `build_wasm_source.sh -wasm32 -multithread -project SmileInspectorViewer`  | Build MeshLib if not exists and SmileInspectorViewer for `wasm32`.          |
| `build_source_patient_wasm32_via_msys2.bat`      | `build_wasm_source.sh -wasm32 -multithread -project SmilePatientViewer`    | Build MeshLib if not exists and SmilePatientViewer for `wasm32`.            |

### Examples

```cmd
build_thirdparty_wasm32_via_msys2.bat
build_source_wasm32_via_msys2.bat
build_full_wasm32_via_msys2.bat -emsdk D:\tools\emsdk-3.1.45
build_source_viewer_wasm32_via_msys2.bat
```

# Run test web server from the build directory (both Windows and Linux):
Server runs as secure HTTPS server. To be able to reach application by the local domain name, add smileinspector.local to hosts file at your system.
See information related to your system at https://en.wikipedia.org/wiki/Hosts_(file) . 

```sh
cd ..\build\WebViewer\bin
python3 ./local_server.py
```

After server became running, you can open following page at a browser:
https://smileinspector.local:4443/
Note, first time (and may be occasionally later), browser will warn regarding unsecure SSL connection. It's because we are using
unverified selfmade SSL certificate for development purposes. You should ignore this warning and approve visiting this page.

The certificate is made by `local_server.py` itself on its first run, and again a day before it expires, as `~/.smileinspector/local_server_cert.pem` - outside
the folder it serves, so the key is never handed out - with `openssl` (WSL and Linux have it, on Windows the one of Git for
Windows is found even off PATH). Each machine has its own: a private key is never committed, and the server refuses to
serve any `.pem`, `.key`, `.p12` or `.pfx`. Your own certificate goes in with `--cert <file>` - one PEM file holding the
certificate and its unencrypted key.

There is the command line option to change https port:
python3 ./local_server.py --port 9000
But try avoid it to use it because CORS settings in backend targeted to serve exactly https://smileinspector.local:4443/ address.

# Building installer

### Prerequisites
Wix4 installer toolset should be installed first.
See https://wixtoolset.org/docs/intro/ for details and instructions.

### Build whole SmileInspector first.
Installer uses prebuilt files, so you have to buid SmileInspector solution at the Release configuration first.

#### Building MSI from Visual Studio:
To build msi installers go to the source\Installer folder, then open SmileInspectorInsptaller solution.
Check configuration (should to be 'Release') and target architecture (x64).
Perform build.

#### Alternate: buliding from command line
```sh
python ./scripts/make_installer.py
```

Compiled msi installer will be located at build\Installer.

# Running Local Cache Service for DEV / QA

The SmileInspector installer brings the Local Cache Service (LCS) of its own environment. A build from the
sources talks to the LCS of the environment set in `source\Settings\GeneralConfig.json`
(`WebServices.Environment`), so to work against DEV or QA install the service of that environment.

### Install

Every environment has an MSI of its own in `redist\`. They are kept in git-lfs:

```
git lfs pull --include "redist/LocalCacheServiceInstaller_v*_dev.msi"
```

Then run `redist\LocalCacheServiceInstaller_v<version>_dev.msi` (or `_qa`). It registers a Windows service that
starts with the computer. A newer MSI run over an older one replaces it.

The services of different environments live side by side: each has its own name, port, folder and data.

| Env  | MSI suffix | Port  | API base                    | Service id              |
|------|------------|-------|-----------------------------|-------------------------|
| PROD | *(none)*   | 33233 | `https://api.meshlib.io`    | `SmileInspectorCache`   |
| QA   | `_qa`      | 33234 | `https://api.qa.meshlib.io` | `SmileInspectorCacheQA` |
| DEV  | `_dev`     | 33235 | `https://api.dev.meshlib.io`| `SmileInspectorCacheDev`|

After this the LCS answers at `http://localhost:33235` (DEV) or `http://localhost:33234` (QA), and the
**Open LCS Panel** button in the application Settings (Features tab, *LCS settings* block) opens it.

<details>
<summary>LCS Details</summary>

#### Moving from the install scripts

`scripts\lcs\install-lcs-*.bat` are gone. They cloned the PROD binaries into a service of their own, with a
config of their own, which fell behind the one the MSI ships: the service wrapper died at every midnight
(SI-4158) and the data stayed in the profile of LocalSystem. A service they set up has the same name as the one
of the MSI, so remove it first:

```
scripts\lcs\uninstall-lcs-dev.bat
scripts\lcs\uninstall-lcs-qa.bat
```

#### Stop and start

```
scripts\lcs\stop-lcs-dev.bat
scripts\lcs\stop-lcs-qa.bat
```
The service stays registered; `sc start SmileInspectorCacheDev` (or `...QA`) from an elevated console starts it
again, and so does a restart of the computer.

#### Uninstall

An ordinary uninstall is **Apps & features** → *SmileInspector LCS Service (DEV)*. It removes the service and
its files in Program Files and keeps the cache, so a later install does not download the cases again.

To start from nothing - before testing a clean install, or when the service is stuck - run

```
scripts\lcs\uninstall-lcs-prod.bat
scripts\lcs\uninstall-lcs-dev.bat
scripts\lcs\uninstall-lcs-qa.bat
```

Each uninstalls the MSI of its environment and then removes what the MSI leaves behind: the cache of the cases
with the database of the service, the logs, and a process that still holds the port (the child of a wrapper
that died keeps answering while the service looks stopped). It ends with a list of `[PASS]` / `[FAIL]` checks.
The work is in `_uninstall-lcs.ps1`; run it with `-Environment dev -WhatIf` to see what it would remove.

#### Where things are

| | PROD | DEV / QA |
|---|---|---|
| binaries | `C:\Program Files\SmileInspector\SmileInspector LCS Service` | `...\SmileInspector LCS Service (DEV)` / `(QA)` |
| data, since 1.0.0.42 | `%ProgramData%\SmileInspector\data` | `%ProgramData%\SmileInspectorDev\data` / `SmileInspectorQa` |
| logs, since 1.0.0.42 | `%ProgramData%\SmileInspector\logs` | `%ProgramData%\SmileInspectorDev\logs` / `SmileInspectorQa` |
| data, before 1.0.0.42 | `C:\Windows\System32\config\systemprofile\SmileInspectorFiles` | `...\SmileInspectorFilesDEV` / `QA` |
| logs, before 1.0.0.42 | `%ProgramData%\SmileInspector\LCS\logs` | `%ProgramData%\SmileInspector\LCS-DEV\logs` / `LCS-QA` |

Where a service keeps its data and logs is written in `lcs-service.xml` beside its binaries (`LCS_DATA_DIR`,
`logpath`). A newer service does not take over the data of an older one: after an update from before 1.0.0.42
the old cache stays in the profile of LocalSystem until the uninstall script removes it.

The service runs as LocalSystem. Its data folder is open to SYSTEM and Administrators only, the copies of the
cases in `case-folders` included.

#### Troubleshooting

* Service status: `sc query SmileInspectorCacheDev` / `...QA`
* A service that looks stopped while the port answers: its wrapper died and left the child process. Stop the
  process that listens on the port, or run the uninstall script of the environment and install again.
* Per-env values (port, API base, Cognito clientId / domain, cache folder name) are baked into the MSI; they
  come from the [application-{env}.yaml](https://github.com/MeshInspector/local-cache-service/tree/main/src/main/resources)
  of the LCS repo.

</details>

# Headless console run (`--task`)

Headless automation of a SmileInspector workflow, given by a task file. `SmileInspectorConsole` runs it with no window, no display and no GL; `SmileInspector` takes the same task and runs it with a hidden window (on Linux under Xvfb + software GL). Both run the same steps, all of them below the plugins. Exit code is `0` only on explicit success; any error is non-zero.

`--run <scenario>` with parameter flags is the older form, kept as an alias for callers that still pass flags; it is
read into the same request as a task. `--screenshots <dir>` is an alias of `--run screenshots --cases-root <dir>`.
How a run goes - sign-in, the run context, opening and closing a case, the end - is in
[claude_md/console.md](claude_md/console.md).

<details>
<summary>Usage, scenarios, auth and config overrides</summary>

```
SmileInspector --task <task.json> [--window-mode hide|show] [auth] [-config.<key> <value> ...]

SmileInspectorConsole --task <task.json> [auth] [-config.<key> <value> ...] [--log-level <level>]

# older form, an alias: the keys of the task as flags
SmileInspector --run <scenario> --upper-scan <mesh-or-url> --lower-scan <mesh-or-url> \
    [--stop-after <step>] [--scan-format <ext>] [--outputDirectory <dir>] [--create-cms-case] [--upload-result] \
    [--case-status <status>] [--window-mode hide|show] [auth] [-config.<key> <value> ...]
```

### Task file (`--task`)
The parameters of the scenario as one json, for a service that writes it, laid out as the
task.json of DgmlService: what moves files and cases in snake_case, the case parameters in
camelCase. The scenario is named by `scenario` in the file; a `--run` given beside `--task` must name the same one.
`--task` together with a parameter flag is refused. The tokens stay on the command line (see
Authorization), never in the file, and so does `--window-mode`, which only an application with a window has: the
file is meant to be read the same by every application that runs a scenario.

```json
{
  "scenario": "fast-forward",
  "scan_upper": "input/upper.stl",
  "scan_lower": "input/lower.stl",
  "scan_format": "",
  "output_directory": "output",
  "output_status": "output.json",
  "case_id": "",
  "stop_after": "",
  "charge_export": false,
  "create_cms_case": false,
  "upload_result": false,
  "case_status": "DONE",
  "caseName": "demo",
  "patientFirstName": "", "patientLastName": "",
  "config": { "technical.Plugins.Save.SerializeMeshFormat": ".ply" },
  "metadata": { "caseName": "from the client", "config": { "technical": { "GlobalOcclusalDirection": [0, 1, 0] } } }
}
```

- Relative paths are taken from the folder of the task file; URLs and absolute paths as they are.
- The case is given the same way to every scenario, and every scenario takes any of them, one or several:
  `case` (also `--case`), a case file; `cases_root` (`--cases-root`), a folder, its `*.zip`; `case_id` (`--case-id`)
  or `case_ids` (`--case-ids <id,id,...>`), cases of the CMS; `scan_upper` / `scan_lower` (`--upper-scan` /
  `--lower-scan`; `upper_scan` / `lower_scan` are read too), a case made of the scans. Files and cases of the CMS may go
  together. Several cases are worked on one by one: one that fails does not stop the others, and the run fails if any
  did. Refused before any work are only keys that contradict each other: `case_id` beside `case_ids`, a case of the CMS
  beside `no_sign_in`, scans beside `case`, `cases_root` or several ids.
- A case of the CMS is opened as Open Case does. A NEW one is made of its scans: `scan_upper` / `scan_lower` beside
  `case_id` are paths of files in that case, taken as given instead of searched for by name. Any other is its saved
  case, continued from the first step with work left; scans beside it are refused.
- `new` takes only NEW cases: scans, and cases of the CMS that are NEW. A case of another status, and a case file, is
  skipped and told in the report; a run that skipped every case fails.
- `lock_case` (also `--lock-case`) locks a case of the CMS while the run works and gives the lock back after, never a
  lock somebody else held, nor one the account itself held before - only `fast-forward` and `matching-service` give that
  back too, as a run that died may have left it. Without the lock nothing is written to the CMS - the revisions of other people are merged
  into what the run sees (`technical.OpenCase.MergeRevisions` in `config` turns that off) and not saved. A run whose
  result goes to the CMS always locks, and so does one that creates the case there (`create_cms_case`);
  `fast-forward` and `matching-service` lock unless `lock_case` is `false`, the others, `new` included, only when it is
  `true`.
- A run over several cases goes on past one that fails and then fails itself, exit code `1`; so does a run with no case
  to take, a `cases_root` without a `.zip` included.
- Where the case goes, for the scenarios whose result is the case itself - `new`, `open`, `reset`, `fast-forward`,
  `matching-service`, `export-cases`, `import-cases`: into the folder of `output_directory` (`out_dir` is read too), to the CMS with
  `upload_result`, or both. Given neither, a case file is saved in place, and a case of the CMS or of scans is refused:
  its result would go nowhere. Of two cases with one file name in one run the second is an error, not saved over the
  first. The other scenarios write files of their own: `screenshots` with no `cases_root` to put
  them in need `output_directory` or `upload_result`, `alveolar-stats` without a case file needs `out_file`.
- `stop_after` (also `--stop-after`): the workflow step the run goes up to and including - `OcclusalFacialSetup`,
  `Articulation`, `Segmentation`, `MatchTeeth`, `RealGingiva`, `FinalPos`, `Staging`, `Attachments`, … as
  `WorkflowType` names them. `Attachments` is the automatic placement of the attachment preset
  (`technical.Attachments.AutoPlacement`): a tool rather than a step of the path, it is run only where the list names
  it, at the place the list gives it, and only on a pair that carries no attachment yet. Not given, `fast-forward`
  goes to the last step of `technical.Workflow.FastForward.Enabled.<CaseType>` on the path of the case that a run takes on its own - one with an entry in `technical.Workflow.FastForward.Steps`, the
  user allowed to start it; a step of the user's at the end of the list, such as `Export`, is left to the user. A
  `stop_after` step must be in the list and permitted to the user, else the run fails before any work: one with no
  automatic part before the case is touched; one off the path of the case, not listed or not permitted once the case
  is there - before a case made of scans goes to the CMS, before a `case_id` case is set IN_PROGRESS (it is locked to
  be read, and unlocked as the run ends). The run takes the steps in the order of the list - a step the list lacks
  stands after the listed ones the path puts before it - and stops after the target in that order. Which steps run is always that list:
  `stop_after` only stops earlier. `matching-service` stops after `MatchTeeth` and refuses another step.
- `charge_export` (default `false`): the case is saved to the CMS and its `case_status` set without charging the
  export - the service that calls the run charges it. `true` charges it as `MODEL_PREPARATION`, wherever the result goes
  to the CMS, as `upload_result` says. `matching-service` that saves to the CMS leaves
  `output_directory` alone; kept out of the CMS, it saves the case there instead. The flags only turn things on, so `false` is said in the task
  file.
- `create_cms_case` (also `--create-cms-case`; `true` for `matching-service` and `import-cases`, `false` for the others
  where not given): a case that is not in the CMS is created there, locked, the scans it is made of uploaded. A case file
  is created only together with `upload_result`. For `fast-forward` and `matching-service` it is created before the
  workflow starts: a cloud AI that takes only a case stored in the cloud needs it - where Segmentation and Articulation
  are such services, a run without it fails at the first of them that has no cached answer. For the others it is
  created when the result is saved. A case is created of its own type: that of the case file, or for a case made of
  scans the one `caseType` (also `--case-type`) names - Orthodontical, Retainer, Veneer, Nightguards or
  ModelPreparation, whose revision is then of `technical.NewCase.defaultType` - and `technical.NewCase.defaultType`,
  `Orthodontical` by default, where not given; a run writes `MODEL_PREPARATION` only where `caseType` asks it, and
  `charge_export` charges as it. A NEW case of the CMS keeps the type of its card, as Open Case makes it: its steps are
  those of `Enabled.<CaseType>` of that type, and a card of `MODEL_PREPARATION` or of no type runs those of
  `technical.NewCase.defaultType`. With `case_id` the case is in the CMS already and the field changes nothing.
- `upload_result` (also `--upload-result`; `true` for `matching-service` and `import-cases`, `false` for the others
  where not given): the result is saved to the CMS and the case is set to `case_status`, charged as `charge_export`
  says. It needs a case in the CMS: `case_id` or `create_cms_case`. `output_directory` is filled either way, when given -
  by `matching-service` only without the CMS. Without `upload_result` nothing is written to a case of the CMS: it keeps
  its status.
- `case_status` (also `--case-status`; where not given `DONE` for `fast-forward` and `matching-service`, for the others
  the status the case had, `IN_PROGRESS` for one that was NEW): the status a result saved to the CMS gets - any
  status of a case but `NEW`, today `IN_PROGRESS` or `DONE`. `IN_PROGRESS` is for a case a later run goes on with by
  `case_id`. The charge does not follow it: `charge_export` alone decides that.
- `config` is a config layer, nested objects and dotted keys alike. It goes over the configuration service and the
  `-config.file` files, and under the `-config.<key>` arguments. It is where a task picks the steps of the run - an
  array replaces the account's one whole:
  `"technical.Workflow.FastForward.Enabled.Orthodontical": [ "Segmentation", "MatchTeeth" ]` runs as the matching
  service does, without Articulation.
- `metadata` is what the caller of a service stated: `caseName`, `patientFirstName`, `patientLastName` and `config`,
  which override the task's field by field. The scans, the output and the case are not taken from it. Its `config`
  takes only `technical.GlobalOcclusalDirection`: any other key is dropped and named under `unknown_fields`, as the
  config is applied before sign-in and could send the service token elsewhere.
- A field the run does not read is not an error: it is named in the log and under `unknown_fields` of the report.

`output_status` gets the report of the run when it ends, a failure included, written before the application exits.
Its fields are those of the DgmlService report, plus what a scenario saved:

```json
{ "status": "ok", "task": "matching-service", "caseName": "demo",
  "unknown_fields": { "task": ["..."], "metadata": ["..."], "metadata.config": ["..."] },
  "files": ["case_si_….zip", "case_si_….otps"], "case_id": "...", "output_url": "...", "stopped_after": "MatchTeeth" }
```

`status` is `ok` or `error`, and then `error` holds the message; `warning` is there when a run that succeeded
left something undone - the result went to the CMS and its copy in `output_directory` could not be written, or a run
stopped before the teeth are matched saved the case `.zip` with no viewer preview `.otps`; `task` is the scenario; `files` lists what the run
saved into `output_directory`; `case_id` and `output_url` (a presigned link to the case `.zip`) are there when the
scenario saved to the CMS; `stopped_after` is the step the workflow reached, in a run that succeeded - without
`stop_after` it is the config's and the user's rights' to say. A run over several cases has `cases`, how many are
`ok`, `skipped` and `failed`, and `case_results`, one entry for each: `case`, `status` (`ok`, `skipped`, `error`),
`reason` or `error`, `case_id`, `output_url`, `stopped_after`; the report is written after each case, so a run that died tells
which cases it has done. A run over one case that crashes or is killed leaves no report: no report is a
failure. Ctrl+C on Windows asks whether to finish the case in work and stop, with a report and code `1`, or to kill the
run at once; a second Ctrl+C kills it, and a case of the CMS it worked on stays locked. The report of an earlier run is removed before the run starts. A report that cannot be written and an
`output_directory` that cannot be made are refused with exit code `2` before any work; the folder of `screenshots` is
made when the shots are taken, and one that cannot be made fails the run with code `1`.

### Scenarios
- `new` — the case file of a NEW case: of the scans, named by `caseName`, `patientFirstName` and `patientLastName` (required) and of the type `caseType` names, or of NEW cases of the CMS, named by their cards. Without `upload_result` a case of the CMS stays NEW. The original scans are kept in the case only with `"config": { "technical.NewCase.keepOriginalScansInCase": true }` in the task (off by default): only then can `reset` take the case back to them.
- `export-cases` — each case as it is into `output_directory` (required, not the folder the case files lie in), the case file `.zip` and, where a setup is ready for the viewer, the preview `.otps`; a case of the CMS is named `case_si_<id>`. The case is opened and saved anew: revisions of other people are merged into the file and an older format becomes the current one. Nothing is written to the CMS; the scans, CBCT and other files it keeps beside the case are not downloaded. The reverse is `import-cases`. (`save` is another thing: the export of a case for ML.)
- `fast-forward` — run the steps of `technical.Workflow.FastForward.Enabled.<CaseType>` that run on their own, or up to and including the step of `stop_after` - the one way to stop earlier; with `output_directory` save `.zip` + `.otps`. `create_cms_case` and `upload_result` say whether the case lives in the CMS and whether the result goes there (see the task file). A `stop_after` step the list does not hold, not permitted to the account or with no automatic part fails the run with code `1`; `matching-service` refuses a step other than `MatchTeeth` with code `2`. `Staging` is listed in none by default - a task that stops after it lists it in its `config`; it runs the Simple strategy on a setup not staged yet, and a setup with nothing to stage is past it.
- `matching-service` — `fast-forward` to `MatchTeeth` with the case created in the CMS and the result uploaded there, status `DONE` - what the matching service calls it for. The export is charged only with `charge_export`. Metadata keys: `patientFirstName` / `patientLastName` / `caseName` (defaults: `MATCHING` / `SERVICE` / current date).
- `screenshots` (`SmileInspector` only: it draws) — the PreviewScreenshots of each case of `cases_root`, `case`,
  `case_id` and `case_ids`, or of the case made of the scans, into `output_directory`, `<cases_root>/screenshots` by
  default. The scans are shown where a case has no teeth yet. The files are named by the id of a case of the CMS, else by
  the name of the case; for scans it is `caseName` (also `--case-name`), `console_run` where not given, so give it when
  several runs share one folder: a file of the same name is replaced. A case that does not open, or whose screenshots
  were not all taken, fails the run, the others are shot all the same. What is shot is set by
  `technical.Plugins.Save.PreviewScreenshots`, or by `PreviewScreenshotsOnSave` beside it where only that one is enabled,
  as in the window; a task overrides them in its `config`. `upload_result` (task only, `case_id` or `case_ids`) puts the
  shots into the case of the CMS, where the window puts them on closing a case: folder `Preview`, the same names; the
  case is locked meanwhile, its status is not changed, its case file only by the merge of revisions a locked opening
  saves. `output_directory` is not needed then, given it gets them too.

### Scan input (local file or URL)
`scan_upper` / `scan_lower` (flags `--upper-scan` / `--lower-scan`) accept either a local file path or an `http(s)://` URL (a presigned S3 link or a plain one — treated the same). A URL is downloaded to a temporary file before processing, which simplifies containerized / AWS Lambda deployment (only `/tmp` is written, no local staging or S3 SDK).

The scan format (extension) is resolved as:
1. `scan_format` (e.g. `stl` or `.ply`; flag `--scan-format`), if given;
2. otherwise the extension of the URL's file name (query string ignored);
3. if neither is available, the run fails with a non-zero exit code.

Local paths keep their own extension and ignore `scan_format`.

### Authorization (cloud stages need it)
The run signs in at the start of the application, before anything else waits for a session, and nobody is there to
sign in by hand: no sign-in form is drawn.
- `--refresh-token <jwt> --email <addr>` — the session to use, e.g. a container with no `.token`. Taken before the saved
  `.token`, which is then tried only as a second attempt, if the server refuses the one given and the saved one belongs
  to the same e-mail; a saved token of another account is never used.
- `--accessToken <jwt>` — a pre-issued plain Cognito access token, used only without `--refresh-token`. It lives five
  minutes and cannot be renewed, so a run longer than that loses its session: pass a refresh token for real runs.
- `--service-token <token>` — a token of the token service that a backend issued for this one run. It lives as long as the backend asked for, up to an hour, and is not renewed. Used
  only without `--refresh-token`.
- nothing — the saved refresh token (the `.token` written by a normal GUI sign-in).

A refused or missing session ends the run at once with exit code `3`, the reason in the log; an application that has
not become ready within five minutes ends it as well.

### Account configuration (`-config.file`)
An account's own settings — the `AppConfigDiff.json` the configuration service hands to it — change what a run does
(which steps Fast Forward takes, the AI service parameters and more). A run that does not get them works on the default
`GeneralConfig.json` without a word about it.

For runs in bulk, do not ask the configuration service on every run: switch it off and pass the account's file instead.
```
SmileInspector --task task.json \
    -config.technical.WebServices.<environment>.WebConfigurationServiceEnabled false \
    -config.file /config/AppConfigDiff.json
```
- `<environment>` is the active block of `technical.WebServices.Environment` — `dev`, `qa` or `production`.
- The configuration is layered: `GeneralConfig.json`, then the configuration service's file, then the command line —
  the `-config.file` files in their order, then the single `-config.<key> <value>` overrides, which win over all.
  A file given with `-config.file` therefore acts exactly as the configuration service would, only on top of it.
- Where to get the file: sign in to the GUI once as that account; the application keeps what the service sent in
  `<user config dir>/Data/Configuration/AppConfigDiff.<checksum>.json` — `%APPDATA%\SmileInspector\…` on Windows,
  `~/.local/share/SmileInspector/…` on Linux. Bake it into the image or mount it.
- Take it again when the account's settings change, and with every new version of the application: the service keeps
  a revision of the file per application version, and keys may be renamed along with the code. An old file then keeps
  the old settings; a key this version no longer reads is skipped without a word, while a value of the wrong type stops
  the start with `Configuration error`.
- The log lists every layer it read: `Config file <path> exists` — the `-config.file` one among them.

With the configuration service left on, every run downloads the file anew unless
`<user config dir>/Data/Configuration` survives the container (a mounted volume): the cache is checked by checksum.

### Useful config overrides (`-config.<dotted.key> <value>`)
- `technical.Plugins.Save.SerializeMeshFormat ".ply"` — mesh format inside the saved case (default `.ctm`).
- `technical.Plugins.Save.TemporaryMeshFaceCount 999999999` — save the gingiva without decimation.
- `technical.Plugins.Save.SaveExportQualityGingiva true` — serialize the gingiva at Split-Export quality (full post-processing, no decimation, stage 0) instead of the coarse real-time preview. Overrides `TemporaryMeshFaceCount` for the gingiva.
- `technical.Plugins.Save.SaveStageGingivaToOtp true` — bake a per-stage gingiva into the doctor OTP preview, of the model `technical.Plugins.Save.DoctorViewer.PrioryGingiva` keeps.
- `technical.Plugins.Save.SkipStageGingivaPostprocessing true` — with `SaveStageGingivaToOtp`, bake the on-screen (real-time) gingiva so the OTP meshes match what the Stage player shows, skipping the export post-processing.
- `technical.Plugins.Save.SaveFillersToOtp true` — keep per-stage fillers as separate objects in the doctor OTP preview.

### Examples
```sh
# local scans up to MatchTeeth, the result saved into output/ beside the task
#   task.json: { "scenario": "fast-forward", "scan_upper": "Upper.stl", "scan_lower": "Lower.stl",
#                "stop_after": "MatchTeeth", "output_directory": "output", "output_status": "report.json" }
SmileInspector --task /data/task.json

# scans by URL, format taken from the URL file name, up to Final Position
#   task.json: { "scenario": "fast-forward", "scan_upper": "https://host/Upper.stl",
#                "scan_lower": "https://host/Lower.stl", "stop_after": "FinalPos", "output_directory": "/out",
#                "output_status": "/out/report.json" }
SmileInspectorConsole --task /data/task.json

# presigned URLs without a file extension -> the format must be given explicitly
#   task.json: { "scenario": "matching-service", "scan_upper": "https://s3.amazonaws.com/bucket/upper?X-Amz-Signature=...",
#                "scan_lower": "https://s3.amazonaws.com/bucket/lower?X-Amz-Signature=...", "scan_format": "stl",
#                "output_status": "report.json" }
SmileInspectorConsole --task /data/task.json --refresh-token <jwt> --email <addr>

# the same as the first, in the older form
SmileInspector --run fast-forward --stop-after MatchTeeth \
    --upper-scan /data/Upper.stl --lower-scan /data/Lower.stl --outputDirectory /data/output
```

### Exit codes (`ConsoleRunExitCode`)
`0` success, `1` failure, `2` wrong arguments (unknown scenario, a key refused, keys that contradict each other), `3` authorization failed, `4` requested run never completed (crash / abnormal exit).

</details>

# Developing UI tests

The UI tests are C++: `source/SmileInspectorUiTests`, a gtest program that starts the real application and runs
its tests against it. How to run them, and the python tests that are left, is in
[test_suite/README.md](test_suite/README.md).


# License

The source code in this repository is licensed under the GNU General Public License v3.0 only (`GPL-3.0-only`). The full text is in [LICENSE](LICENSE).
