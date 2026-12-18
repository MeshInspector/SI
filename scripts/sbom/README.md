# SBOMs of the Windows and macOS builds

Two generators write an SPDX 2.3 JSON SBOM of what a build ships, one per platform, because the libraries come from
different places: vcpkg on Windows, Homebrew and our own build on macOS. What they share - the git tree, the
document, `sources.json` - is in `sbom_common.py`. The Linux and wasm builds have none.

| | Windows | macOS |
|---|---|---|
| script | `generate_sbom.py` | `generate_sbom_macos.py` |
| read from | the vcpkg tree, narrowed to the DLLs of `build\Release_x64` | the bundle, `SmileInspector.app` |
| runs | after every Release build | with `UPLOAD_ARTIFACTS`, after `create .App` |
| on the release as | `SmileInspector_windows_<version>.spdx.json` | `SmileInspector_mac_<version>.spdx.json` |

Neither file is put into the installer, the zip or the bundle, for the reason `bom.txt` is kept out of the bundle
(`claude_md/build-provenance.md`): a list of every library and its version tells whoever holds a copy which CVEs to
look up. MeshLib, an SDK, ships its SBOM inside its packages; we hand ours to whoever asks.

Both documents describe `SmileInspector` (`--version`, the `HEAD` commit, `LicenseRef-SmileInspector` - the
agreement the installer shows), which `DEPENDS_ON` MeshLib at its submodule commit and `CONTAINS` the submodules
compiled in. A file is hashed as it is before codesigning, which changes the bytes of what we sign.

## sources.json

What no build can tell: where each submodule comes from, and on macOS what the bundle does not show.

`submodules` has one entry per submodule of `.gitmodules`; both scripts fail when the two differ, so a new submodule
cannot go unrecorded. An entry is `"meshlib"`, or `{ "id", "license", "upstream", "builds" }`: the builds that
compile the submodule into SmileInspector, `"windows"` - through the include path `source/common.props` puts ahead of
vcpkg's - and `"macos"`. An entry with no build is not used: lunasvg and xz are built from source by CMake only,
Windows takes lunasvg from vcpkg. `libraries` names the dylibs a submodule builds on macOS, by their name without the
version. A key under `thirdparty/MeshLib/` names a submodule of MeshLib that we put in-tree ourselves -
parallel-hashmap, which `scripts/clone_submodules_windows.ps1` clones for `common.props`; it is not checked against
`.gitmodules`.

`macos` is read by the macOS script alone:

| Key | Meaning |
|---|---|
| `meshlib_libraries` | dylib name -> the component of MeshLib's `thirdparty/licenses/manifest.json` it is built from |
| `meshlib_compiled_in` | components of MeshLib compiled or embedded with no dylib of their own: tinygltf is linked statically, the fonts are resources |
| `brew_compiled_in` | formulas whose headers are compiled in: they install no dylib the bundle could show |
| `brew_not_shipped` | formulas of the requirement lists that serve only the build or tests |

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
folder, the test runners' among them, and the installer takes `*.dll`. So gtest is in the document - because it
is in the installer.

Some ports appear twice by design: inja and nlohmann-json are installed by vcpkg and also compiled from our
submodules, which win on the include path. The port and the in-tree package are both listed.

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
dylibbundler searches (`build`, `thirdparty/MeshLib/lib`, `lib`). A name alone would not do: `liblzma.5.dylib`
is both our xz and Homebrew's.

| A file found | Package | Relationship |
|---|---|---|
| in a keg | the formula: the version of its keg, license, homepage and source from `brew info` | `SmileInspector DEPENDS_ON`; what only the embedded Python loads, `python@3.x DEPENDS_ON` |
| in the build, named after a project of `source/`, or the executable | SmileInspector | `GENERATES` |
| in the build, `libMR*` of `thirdparty/MeshLib/source/` | MeshLib | `GENERATES` |
| in the build, in `meshlib_libraries` | the component of MeshLib, as its own generator describes it | `MeshLib CONTAINS` |
| in the build, among the `libraries` of a submodule | our component | `SmileInspector CONTAINS` |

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
