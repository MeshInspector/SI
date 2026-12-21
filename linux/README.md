# SmileInspector - Linux build

SmileInspector (SI) build for Linux. Tested on Ubuntu 24.04 LTS under WSL2;
should also work on other recent Debian-based distributions.

The desktop SI application is built on MeshLib. On Linux it is
compiled with **clang-17** (both MeshLib and SI), because the SI reflection
code (MLHelpers) does not compile under gcc. MeshLib is built once and reused
as prebuilt shared libraries; SI links against it.

## Prerequisites (once)

### Git

Assume that Git is already installed. Otherwise, follow the instructions in the
general `README.md` at the repository root.

### Build-time system packages

Common developer packages, installed via apt:
```sh
sudo ./install_buildtime.sh
```

This installs (among others):
- everything in `thirdparty/MeshLib/requirements/ubuntu.txt`, read from that
  file: the list MeshLib's own apt check demands (see the note under Build).
  Not all of it is used: OpenCASCADE (`libocct-data-exchange-dev`,
  `occt-misc`) is not, MeshLib being configured with `MRIOEXTRAS_NO_STEP=ON`,
  and neither is `libgtest-dev`: MeshLib's tests are off and SI builds with
  `MRMESH_NO_GTEST`
- `clang-17` (compiles MeshLib and SI), `lld-17`, `patchelf`
- `gcc-13` / `g++-13` (provide libstdc++ for clang, and build the MeshLib
  thirdparties), `ninja-build`
- the X11/Wayland headers for GLFW, `gettext` (msgfmt for the translations)

Run **once per machine**.

> Note: both `gcc-13` and `clang-17` are required. clang-17 is the actual
> compiler; gcc-13 supplies the libstdc++ that clang links against on Linux and
> builds the MeshLib thirdparties.

You can check the toolchain:
```sh
cmake --version
python3 --version
clang-17 --version
gcc-13 --version
```

## Clone the repository

```sh
$ git clone https://github.com/MeshInspector/SI.git
cd SI
git submodule update --init --recursive
```

The `--recurse-submodules` clone option, or the `git submodule update` step
above, pulls in `thirdparty/MeshLib`.

## Build

All build commands are run from the `linux/` directory:
```sh
cd linux
```

> Run the steps in order. `install_buildtime.sh` installs every apt package
> MeshLib's `requirements/ubuntu.txt` lists. The apt check that runs deeper in
> the chain (MeshLib's own `build_thirdparty.sh` invokes
> `install_apt_requirements.sh`) then finds all packages already present, so
> `install_prerequisites.sh` does not require sudo. After a MeshLib update that
> adds a package to that list, run `install_buildtime.sh` again: otherwise the
> check stops at a sudo password prompt.

### Step 1 - MeshLib thirdparties

Build the MeshLib thirdparty libraries (cpr, glad, gtest, E57Format, OpenCTM,
clip, fastmcpp, OpenVDB, ...) into a local prefix under `build/`:
```sh
./install_prerequisites.sh
```

This step is required:
- On first build
- After updating the MeshLib submodule

### Step 2 - build MeshLib + SmileInspector

```sh
./build_source_ubuntu.sh
```

This script:
- builds MeshLib with clang-17, only if it is missing (detected via
  `libMRViewer.so`). MeshLib is built with `-fvisibility=default` so that
  plugin typeinfo/vtable symbols are exported for SI's shared-library linkage;
- configures and builds SI from the root `CMakeLists.txt` against the prebuilt
  MeshLib (`MESHLIB_PREBUILT_DIR`);
- copies all runtime `.so` next to the executable and sets their runpath to
  `$ORIGIN` via patchelf.

To force a clean MeshLib rebuild:
```sh
MESHLIB_KEEP_BUILD=OFF ./build_source_ubuntu.sh
```

## Build artifacts

After a successful build, binaries are at:
```
build/linux-si-x64/Release/bin/
```

This directory contains:
- `SmileInspector` - the main application
- All required `.so` files (MeshLib libraries, project libraries, thirdparty
  libraries from MeshLib's prefix)
- Fonts, JSON configs, assets (copied by CMake at build time)

## Run

```sh
cd build/linux-si-x64/Release/bin/
MR_LOCAL_RESOURCES=1 ./SmileInspector
```

`MR_LOCAL_RESOURCES=1` tells the application to load its resources (themes,
icons, JSON configs, fonts) from the directory next to the executable instead
of a system install path. It is required when running directly from the build
output directory.

The build script already sets `$ORIGIN` runpath, so the application finds its
`.so` next to the executable. If you ever hit
`error while loading shared libraries: libXXX.so: cannot open shared object
file`, re-apply the runpath:
```sh
sudo apt install -y patchelf
for so in *.so *.so.*; do
    if [ -f "$so" ] && [ ! -L "$so" ]; then
        patchelf --set-rpath '$ORIGIN' "$so" 2>/dev/null
    fi
done
MR_LOCAL_RESOURCES=1 ./SmileInspector
```

As a temporary workaround you can also use:
```sh
LD_LIBRARY_PATH=$PWD MR_LOCAL_RESOURCES=1 ./SmileInspector
```

### Smoke test

Bring the application up, initialize, and exit immediately without entering the
interactive GUI loop. Useful to verify a build:
```sh
cd build/linux-si-x64/Release/bin/
time MR_LOCAL_RESOURCES=1 ./SmileInspector -tryHidden -noEventLoop -unloadPluginsAtEnd
```

Flags:
- `-tryHidden` - start in hidden mode (do not show a window to the user).
- `-noEventLoop` - do not enter the GUI main loop; initialize and return.
- `-unloadPluginsAtEnd` - unload plugins on exit (clean shutdown check).

### Headless / no display

SmileInspector is an OpenGL application and tries to create a window on start.
Without a display, GLFW initialization fails (logged as
`X11: The DISPLAY environment variable is missing`) but the process does not
crash and exits with code 0 - compute-only work can still run:
```sh
cd build/linux-si-x64/Release/bin/
unset DISPLAY WAYLAND_DISPLAY
MR_LOCAL_RESOURCES=1 ./SmileInspector -tryHidden -noEventLoop -unloadPluginsAtEnd
```

For a headless service that needs a live GL context, run under a virtual
display:
```sh
sudo apt install -y xvfb
xvfb-run -a env MR_LOCAL_RESOURCES=1 ./SmileInspector -tryHidden -noEventLoop
```

### Console run (MatchingService)

`SmileInspectorConsole` runs it with no display, no xvfb and no GL; `SmileInspector`
takes the same arguments and runs it under xvfb with a hidden window. Run the
matching workflow headless: create a case from two scans, run
OcclusalFacialSetup -> Articulation -> Segmentation -> MatchTeeth (stop after
matching) and save to `--outputDirectory` as an editable case (`.zip`) plus a
viewer preview (`.otps`). Articulation/Segmentation are cloud stages, so
authorization is required (saved `.token`, or `--refresh-token` + `--email`,
or `--accessToken`).

```sh
cd build/linux-si-x64/Release/bin/
./SmileInspectorConsole \
    --run fast-forward --stop-after MatchTeeth \
    --upper-scan /data/upper.stl --lower-scan /data/lower.stl \
    --outputDirectory /data/out \
    -config.technical.Plugins.Save.SerializeMeshFormat '".ply"' \
    -config.technical.Plugins.Save.TemporaryMeshFaceCount 999999999
```

Config overrides (`-config.<key> <value>`, merged into the global config at
startup, highest precedence). For MatchingService:

- `technical.Plugins.Save.SerializeMeshFormat` - mesh format inside the saved
  case files. Default `.ctm`; set to `.ply` to store meshes as PLY. Quote the
  value (`'".ply"'`) so it parses as a JSON string and keeps the leading dot.
  (Applies to both the `.zip` and the `.otps` preview.)
- `technical.Plugins.Save.TemporaryMeshFaceCount` - gingiva decimation target
  for the saved `.zip`. Default `500`; set it >= the gingiva face count
  (e.g. `999999999`) to save the gingiva WITHOUT decimation.
- `technical.Plugins.Save.SaveExportQualityGingiva` - default `false`. Set to
  `true` to serialize the gingiva at Split-Export quality (full post-processing,
  no decimation, stage 0) instead of the coarse real-time preview mesh. This is
  the same mesh Split Export produces; it overrides `TemporaryMeshFaceCount` for
  the gingiva (the gingiva is stored un-decimated).

## Runtime on a target machine

On a machine that only runs the binaries (no build), install the runtime
system libraries:
```sh
sudo ./install_runtime.sh
```

It runs three scripts, which can also be run alone when only one binary is
needed:

| Script                      | What                                        | Needed by           |
|-----------------------------|---------------------------------------------|---------------------|
| `install_runtime_core.sh`   | compute and IO                              | both binaries       |
| `install_runtime_viewer.sh` | what MRViewer needs at load time (GTK, X11) | both, while the console links MRViewer |
| `install_runtime_gui.sh`    | GL                                          | `SmileInspector` only |

So `SmileInspectorConsole` alone needs the first two.

Application-private libraries (libMR*, fmt, spdlog, glad, cpr, z-ng, plugins)
ship next to the executable and are not installed by apt. Verify nothing is
missing:
```sh
ldd SmileInspector SmileInspectorConsole *.so | grep "not found"   # should print nothing
```

## Docker images

`docker/Dockerfile` makes two images from one `bin/`:

- `full` (the default target) - `SmileInspector` under xvfb, every mode, the
  MatchingService run among them;
- `console` - `SmileInspectorConsole` alone, without xvfb or GL, and
  with only what it loads of `bin/`: the `.so` `ldd` finds for it,
  `GeneralConfig.json`, `SmileInspectorConsoleConfig.json` and `locale/`.
  It runs the MatchingService run too (`--run` / `--task`), fetching the
  libraries of the account itself.

```sh
docker build -f linux/docker/Dockerfile -t smileinspector:latest .
docker build -f linux/docker/Dockerfile --target console -t smileinspector-console:latest .
```

CI builds both in *Build Ubuntu x64 and Docker image* (`.github/workflows/build-test-ubuntu.yml`): on every push
to main or to a release branch and on a pull request labelled `full-ci`, as a job of *Build, Test and Deploy*,
which keeps the images 7 days as artifacts of the run and pushes nothing; and by hand. With
`PUSH_TO_ECR` (off by default, so only the builds a service needs are pushed) it pushes them to the ECR of the
chosen environment as `smileinspector:<tag>` and `smileinspector-console:<tag>`, the tag being the app version or
the commit. The repositories, what they keep and the role CI pushes with are in [terraform/](../terraform/README.md).
Services build their own images on top of these: cloud-smileinspector starts from `smileinspector`.

## Build script details

Four scripts cover the full setup:

| Script                     | sudo | Purpose                                              |
|----------------------------|------|------------------------------------------------------|
| `install_buildtime.sh`     | yes  | apt -dev packages + clang/gcc toolchain (build host) |
| `install_prerequisites.sh` | no*  | MeshLib thirdparties into `build/` (*see note above) |
| `build_source_ubuntu.sh`   | no   | actual MeshLib + SmileInspector build (clang-17)     |
| `install_runtime.sh`       | yes  | apt runtime packages on a target (user) machine (runs `install_runtime_core/viewer/gui.sh`) |

## Directory layout

After a full build:
```
build/
  linux-meshlib-thirdparty/        MeshLib thirdparty install
                                   (lib/, include/, share/)
  linux-meshlib-thirdparty-build/  MeshLib thirdparty build cache
  linux-meshlib-x64/Release/bin/   libMRMesh.so, libMRViewer.so, ...
  linux-si-x64/Release/bin/        SmileInspector, all .so, assets
```

The scripts write nothing into the `thirdparty/MeshLib` submodule: the
thirdparty build cache, the mimalloc sources fetched by CPM and its build
all go under `build/linux-meshlib-thirdparty-build/`. One exception is not
ours to remove: MeshLib's own CMake configures its
`source/<library>/config_cmake.h` into its source tree, as every MeshLib
build does (they are ignored by MeshLib's `.gitignore`).

## Notes

- **Compiler:** clang-17 for both MeshLib and SI. gcc cannot compile the SI
  reflection code (MLHelpers); this matches the macOS build, which also uses
  clang.
- **C++ standard:** C++20.
- **MeshLib visibility:** built with `-fvisibility=default` on Linux so that
  plugin typeinfo/vtable are visible across shared libraries. This is set
  externally (via `CMAKE_CXX_FLAGS_RELEASE` in `build_source_ubuntu.sh`); the
  MeshLib submodule is not modified.
- **wasm / macOS builds are unaffected:** all Linux-specific CMake logic is
  gated on `UNIX AND NOT APPLE AND NOT MR_EMSCRIPTEN`.
