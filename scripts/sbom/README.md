# SBOM of the Windows build

`generate_sbom.py` writes an SPDX 2.3 JSON SBOM of SmileInspector for Windows, the one build whose libraries come
from vcpkg. It is MeshLib's SBOM with SmileInspector put on top: the script runs MeshLib's own generator
(`thirdparty/MeshLib/scripts/sbom/generate_sbom.py`, documented in its `README.md` beside it) and adds what is ours.
MeshLib is a submodule we do not change, so whatever its generator learns, ours gets with the next bump.

## Inputs

- The vcpkg installed tree of one triplet. `thirdparty/install.bat` installs MeshLib's ports and ours
  (`requirements/windows.txt`) into one tree, so MeshLib's generator, which describes every port installed, already
  lists ours with their dependencies and shared libraries.
- `requirements/windows.txt`: the ports SmileInspector itself asks for. The script fails when one is not installed.
- `sources.json`: one entry per submodule of `.gitmodules`, saying where the Windows build takes it from. The script
  fails when the entries and `.gitmodules` differ, so a new submodule cannot go unrecorded.

| Value | Meaning |
|---|---|
| `"meshlib"` | MeshLib itself, described by its own generator |
| `{ "id", "license", "upstream" }` | compiled into SmileInspector from the submodule: `source/common.props` puts its include path ahead of vcpkg's |
| `"none"` | the Windows build does not use the submodule (xz and lunasvg serve the CMake builds; Windows takes lunasvg from vcpkg) |

  A key under `thirdparty/MeshLib/` names a submodule of MeshLib that we put in-tree ourselves - parallel-hashmap,
  which `scripts/clone_submodules_windows.ps1` clones for `common.props`. It is not checked against `.gitmodules`.

- `--shipped`, the build folder the installer takes its files from (`build\Release_x64`): the DLLs beside the
  executable and the Python module under `meshlib\`, the same files `scripts/build_installer_folder.py` copies.

## What ships

MeshLib's generator describes every port of the installed tree, and the tree holds what only the build needs as
well. The document keeps the ports something shipped comes from:

- a port that installs DLLs stays when one of them is in the shipped folder;
- a port that installs none - headers, a static library - is compiled into whatever uses it, so it stays when
  SmileInspector, MeshLib or a port that stays depends on it. Under a port whose DLLs stay behind it is not used
  either, and goes with it.

The files are the shipped copies, hashed as they are in the build folder - before codesigning, which changes the
bytes of our own binaries but not those of the ports. The log of the step names the ports left out and the shipped
libraries no port installs: ours, MeshLib's, the in-tree ones. A vcpkg library in that second list means the
folder and the installed tree are of different builds - a port matched by nothing is left out, so read that line
after a vcpkg bump.

Being shipped is not the same as being needed: vcpkg copies the DLLs of every executable of the build into the
folder, the test runners' among them, and the installer takes `*.dll`. So gtest is in the document - because it
is in the installer.

## Output

Everything of MeshLib's document that ships, with `DESCRIBES` moved from MeshLib to SmileInspector, and:

| Element | Content | Relationship |
|---|---|---|
| `SmileInspector` package | `--version`, `HEAD` commit, `LicenseRef-SmileInspector` (the agreement the installer shows) | `SPDXRef-DOCUMENT DESCRIBES` |
| MeshLib package, from its generator | its submodule commit as the version | `SmileInspector DEPENDS_ON` |
| Each port of `requirements/windows.txt` | already in MeshLib's document | `SmileInspector DEPENDS_ON` |
| Each in-tree submodule of `sources.json` | license and upstream from there, the pinned commit as the version | `SmileInspector CONTAINS` |

Some ports appear twice by design: inja and nlohmann-json are installed by vcpkg and also compiled from our
submodules, which win on the include path. The port and the in-tree package are both listed.

## On CI

`build-test-windows.yml` runs the script after every Release build - in a pull request too, so a port or a
submodule the script does not know fails the change that adds it. With `UPLOAD_ARTIFACTS` the file is attached to
the release as `SmileInspector_windows_<version>.spdx.json`, beside the installer.

It is **not** put into the installer or the zip, for the reason `bom.txt` is kept out of the bundle
(`claude_md/build-provenance.md`): a list of every library and its version tells whoever holds a copy which CVEs to
look up. MeshLib, an SDK, ships its SBOM inside its packages; we hand ours to whoever asks.

## Locally

After `thirdparty\install.bat` and a Release build:

```
py -3.12 scripts\sbom\generate_sbom.py --installed C:\vcpkg\installed --triplet x64-windows-meshlib --version dev --shipped build\Release_x64 --output si.spdx.json
```

An installed tree older than the MeshLib submodule fails on the first port MeshLib has added since: install again.
