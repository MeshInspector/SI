# SBOMs of the Windows, macOS, wasm and Linux builds

A generator per platform writes an SPDX 2.3 JSON SBOM of what a build ships, because what ships is found in a
different place on each: the vcpkg tree on Windows, the bundle on macOS, the link of the application in wasm, what the
executable loads on Linux.

| | Windows | macOS | wasm | Linux |
|---|---|---|---|---|
| script | `generate_sbom.py` | `generate_sbom_macos.py` | `generate_sbom_wasm.py` | `generate_sbom_linux.py` |
| read from | the vcpkg tree, narrowed to the DLLs of `build\Release_x64` | the bundle, `SmileInspector.app` | the link of the application in `build.ninja`, and the emsdk | `ldd` of the executable, and dpkg |
| runs | after every Release build | with `UPLOAD_ARTIFACTS`, after `create .App` | with `UPLOAD_ARTIFACTS`, once per release archive | with `UPLOAD_ARTIFACTS`, after the build, in its container |
| on the release as | `SmileInspector_windows_<version>.spdx.json` | `SmileInspector_mac_<version>.spdx.json` | the name of its archive, `.spdx.json` for `.zip` | `SmileInspectorConsole_ubuntu24_<version>.spdx.json`, and an artifact of the run |

No file is put into the installer, the zip, the bundle, a wasm archive or a docker image, for the reason `bom.txt` is kept out of the
bundle (`claude_md/build-provenance.md`): a list of every library and its version tells whoever holds a copy which
CVEs to look up. MeshLib, an SDK, ships its SBOM inside its packages; we hand ours to whoever asks.

Every document describes the application (`--version`, the `HEAD` commit, `LicenseRef-SmileInspector` - the
agreement the installer shows), which `DEPENDS_ON` MeshLib at its submodule commit and `CONTAINS` the submodules
compiled in. A file is hashed as it is before codesigning, which changes the bytes of what we sign.

## What the generators share

`sbom_common.py` holds the git tree, the parts of a document and `Catalogue`: what a library our build made is part
of, by its name - a project of `source/` (or the executable) is SmileInspector, `libMR*` of MeshLib's `source/` is
MeshLib, a name of `meshlib_libraries` is that component of MeshLib, one of the `libraries` of a submodule is that
submodule of ours - and the packages of what was found, with what the build compiles in besides. macOS, wasm and
Linux see the libraries of the build one by one and hand each to it; Windows takes MeshLib's document instead. A
component of MeshLib comes from its submodule, from the pin of MeshLib's `thirdparty/cpm/package-lock.cmake` (mimalloc
on Linux), or for Boost from MeshLib's `boost-libs-download.sh`.

## sources.json

What no build can tell: where each submodule comes from, which component of MeshLib a library is built from, and per
build what leaves no library behind to be found.

`submodules` has one entry per submodule of `.gitmodules`; every script fails when the two differ, so a new submodule
cannot go unrecorded. An entry is `"meshlib"`, or `{ "id", "license", "upstream", "builds" }`. A submodule that
builds libraries names them in `libraries`, by their name without the version, and is in a document when one of them
is found. A header-only one is in when its `builds` - `"windows"`, through the include path `source/common.props` puts
ahead of vcpkg's, `"macos"`, `"wasm"`, `"linux"` - name the build. Windows reads `builds` alone: lunasvg and xz are built from
source by CMake only, and Windows takes lunasvg from vcpkg. A key under `thirdparty/MeshLib/` names a submodule of
MeshLib that we put in-tree ourselves - parallel-hashmap, which `scripts/clone_submodules_windows.ps1` clones for
`common.props`; it is not checked against `.gitmodules`.

`meshlib_libraries` maps a library name - a dylib, a static library - to the component of MeshLib's
`thirdparty/licenses/manifest.json` it is built from; a name ending in `*` is a prefix (`libgdcm*`). Boost is the
one component the manifest gives as vcpkg's: in wasm it is the release MeshLib's `boost-libs-download.sh` fetches.

Per build:

| Key | Meaning |
|---|---|
| `macos.meshlib_compiled_in`, `wasm.meshlib_compiled_in` | components of MeshLib compiled or embedded with no library of their own: headers, tinygltf linked statically into a dylib, the fonts as resources |
| `macos.brew_compiled_in` | formulas whose headers are compiled in: they install no dylib the bundle could show |
| `macos.brew_not_shipped` | formulas of the requirement lists that serve only the build or tests |
| `wasm.emscripten_patches` | the patches the build applies to the emsdk, written into the emscripten package |
| `linux.meshlib_compiled_in` | as on macOS and wasm |
| `linux.deb_compiled_in` | Ubuntu packages whose headers are compiled in: Eigen and tl-expected come from apt, and leave no library `ldd` could show |

## Windows

`generate_sbom.py` is MeshLib's SBOM with SmileInspector put on top: it runs MeshLib's own generator
(`thirdparty/MeshLib/scripts/sbom/generate_sbom.py`, documented in its `README.md` beside it) on the installed vcpkg
tree and adds what is ours. MeshLib is a submodule we do not change, so whatever its generator learns, ours gets
with the next bump.

Inputs:

- The vcpkg installed tree of one triplet. `thirdparty/install.bat` installs MeshLib's ports and ours
  (`requirements/windows.txt`) into one tree, so MeshLib's generator, which describes every port installed, already
  lists ours with their dependencies and shared libraries.
- `requirements/windows.txt`: the ports SmileInspector itself asks for, each `SmileInspector DEPENDS_ON`. The script
  fails when one is not installed.
- `--shipped`, the build folder the installer takes its files from (`build\Release_x64`): the DLLs beside the
  executable and the Python module under `meshlib\`, the same files `scripts/build_installer_folder.py` copies.

### What ships

MeshLib's generator describes every port of the installed tree, and the tree holds what only the build needs as
well. The document keeps the ports something shipped comes from:

- a port that installs DLLs stays when one of them is in the shipped folder;
- a port that installs none - headers, a static library - is compiled into whatever uses it, so it stays when
  SmileInspector, MeshLib or a port that stays depends on it. Under a port whose DLLs stay behind it is not used
  either, and goes with it.

The log of the step names the ports left out and the shipped libraries no port installs: ours, MeshLib's, the
in-tree ones. A vcpkg library in that second list means the folder and the installed tree are of different builds -
a port matched by nothing is left out, so read that line after a vcpkg bump.

Being shipped is not the same as being needed: vcpkg copies the DLLs of every executable of the build into the
folder, and the installer takes `*.dll`. The ones only the test programs need, gtest and gmock, are named in
`scripts/not_shipped.py`: the packing and this script both leave them out, so gtest is not in the document either.

Some ports appear twice by design: inja is installed by vcpkg and also compiled from our submodule, which wins on
the include path. The port and the in-tree package are both listed. nlohmann-json is the port on Windows - the
copy MeshLib's `MRMcp` is built with. The CMake builds compile ours against the submodule of MeshLib; on macOS the
Homebrew formula, which the build installs too, is listed beside it.

The step runs after every Release build - in a pull request too, so a port or a submodule the script does not know
fails the change that adds it.

Locally, after `thirdparty\install.bat` and a Release build:

```
py -3.12 scripts\sbom\generate_sbom.py --installed C:\vcpkg\installed --triplet x64-windows-meshlib --version dev --shipped build\Release_x64 --output si.spdx.json
```

An installed tree older than the MeshLib submodule fails on the first port MeshLib has added since: install again.

## macOS

`generate_sbom_macos.py` reads the bundle `scripts/distribution_apple.sh` makes. Every Mach-O file in it - the
executable, the dylibs dylibbundler gathered into `Contents/libs`, the Python pyinstaller put into
`Contents/python` - is traced to where it came from by its `LC_UUID`, which `install_name_tool` leaves as it was:
the script looks for a file of the same name and UUID in the linked Homebrew kegs, then in the build folders
dylibbundler searches (`build`, `thirdparty/MeshLib/lib`, `lib`), a symlink there taken as the file it points at
(`libmpdec.4.dylib` of mpdecimal is one). A name alone would not do: `liblzma.5.dylib` is both our xz and
Homebrew's.

| A file found | Package | Relationship |
|---|---|---|
| in a keg | the formula: the version of its keg, license, homepage and source from `brew info` | `SmileInspector DEPENDS_ON`; what only the embedded Python loads, `python@3.x DEPENDS_ON` |
| in the build, named after a project of `source/`, or the executable | SmileInspector | `GENERATES` |
| in the build, `libMR*` of `thirdparty/MeshLib/source/` | MeshLib | `GENERATES` |
| in the build, in `meshlib_libraries` | the component of MeshLib, as its own generator describes it | `MeshLib CONTAINS` |
| in the build, among the `libraries` of a submodule | our component | `SmileInspector CONTAINS` |
| `Contents/python/python`, which PyInstaller gives a UUID of its own | PyInstaller, at the version of `venv/` that `distribution_apple.sh` froze the Python with | `SmileInspector DEPENDS_ON` |

Besides the files: the formulas of `brew_compiled_in`, the components of `meshlib_compiled_in`, the submodules of
`sources.json` with `"macos"`, and a formula whose `share/` data the bundle carries (`glib-2.0` of glib).

Homebrew pins nothing, which is the point of reading the kegs: the document names the versions this build used.
A keg's version drops Homebrew's revision (`1.92.0_1` is 1.92.0); its source is the formula's stable URL when the
formula still gives that version, `NOASSERTION` when it has moved on. Homebrew licenses that are no SPDX id
(`:public_domain`) become `NOASSERTION`, with Homebrew's words in `licenseComments`.

The script does not stop the build: it runs on the way to a release. What it cannot place it says in a warning of
the step and still writes down - a file no keg and no build folder holds, or one its name does not assign, goes in
as a package of that name with nothing known; a formula of `thirdparty/MeshLib/requirements/macos.txt` or
`requirements/macos.txt` that ships nothing and is in neither list of `sources.json` asks to be classified there.
Read the warnings after a change to the requirements or to what the bundle takes.

It needs the bundle, Homebrew and the build folders as the build left them: run it where the build ran, from the
root of the repository.

```
python3 scripts/sbom/generate_sbom_macos.py --app SmileInspector.app --version dev --output si.spdx.json
```

## wasm

`generate_sbom_wasm.py` reads a wasm build of SmileInspector, its viewer or its patient viewer. Everything is linked
statically into one `.wasm`, so what ships is what the link of the application takes. The script finds that link in
`build.ninja` of the CMake build folder (`build/WebViewer` on CI) - the build statement of `<product>.js` - and reads
its inputs and its `FLAGS`, `LINK_FLAGS` and `LINK_LIBRARIES`; the response file emscripten links through is gone by
then, so the command ninja ran cannot be asked for.

| On the link | Package | Relationship |
|---|---|---|
| a static library of our build, by path or by `-l` | by `Catalogue`, as on macOS | `GENERATES` or `CONTAINS` |
| a library of the emsdk's sysroot named after a port (`libz.a`, `libfreetype-mt.a`), or `-sUSE_<PORT>` with a port of that name | the port, as `tools/ports/<port>.py` of the emsdk fetches it: version, URL, its SHA-512 | `STATIC_LINK` |
| always | emscripten, at the version of the emsdk, with `wasm.emscripten_patches` | `STATIC_LINK` |

The files are the `.wasm`, `.js` and `.data` of the archive, named as the versioning script renamed them. A
library the link names by `-l` - most of MeshLib's thirdparty is linked so - is looked for as `lib<name>.a` in the
folders of `-L`, as the linker does, and traced the same way; one found in none of them is the emsdk's, a port
(`-lfreetype`) or a library of its own (`-lGL`). A library of the link its name assigns to nothing is a warning of
the step and a package with nothing known, as on macOS; read the log after a change to the thirdparty or to what the
application links.

The viewer packs one build twice, plain and embedded, and gets a document per archive. The script runs where the
build ran, with the emsdk at `$EMSDK` (`/emsdk` in the container):

```
python3 scripts/sbom/generate_sbom_wasm.py --build-dir build/WebViewer --product SmileInspector --dist RSI --version dev --output si.spdx.json
```

## Linux

`generate_sbom_linux.py` describes one executable of the Ubuntu build, `SmileInspectorConsole` on CI: the docker
image of the console is that executable, the libraries of `bin/` it loads - picked by `ldd`, under the name the
executable asks for - its json and `locale/`, on top of Ubuntu. The script reads the same `ldd`, with `bin/` on the
library path as in the image:

| What `ldd` resolves to | Package | Relationship |
|---|---|---|
| a library of `bin/` | by `Catalogue`, as on macOS | `GENERATES` or `CONTAINS` |
| a file of the system | the Ubuntu package `dpkg -S` names, at the version `dpkg-query` gives, with its purl `pkg:deb/ubuntu/<name>@<version>?arch=…&distro=ubuntu-24.04` | `DYNAMIC_LINK` |
| a package of `linux.deb_compiled_in` | the same, from the installed headers | `CONTAINS` |

It runs in the build container, after the build: that has the repository, and the runtime packages the image installs
came with the `-dev` ones. Both take them from the archive of the same day, so the versions are those of the image
unless an update lands between the two jobs. The licenses of Ubuntu packages are `NOASSERTION`, with the copyright file
of the package named: Debian's copyright files are not SPDX expressions. What the image carries without the console
loading it - the base of Ubuntu - is not in the document; a scanner of the image, not of the product, lists that.

The job uploads the document as an artifact of the run and, with a tag, attaches it to the release, which takes the
`contents: write` the caller grants it. To run it by hand, in an Ubuntu where the build ran:

```
python3 scripts/sbom/generate_sbom_linux.py --bin build/linux-si-x64/Release/bin --executable SmileInspectorConsole --data GeneralConfig.json SmileInspectorConsoleConfig.json locale --version dev --output console.spdx.json
```
