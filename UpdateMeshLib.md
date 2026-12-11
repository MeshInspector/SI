# Updating MeshLib and the wasm toolchain

MeshLib is the submodule `thirdparty/MeshLib`. Everything the builds take from it -
sources, its thirdparty submodules and the scripts that build them - is pinned by that
one commit.

## Bumping MeshLib

```bash
git -C thirdparty/MeshLib fetch origin <commit or tag>
git -C thirdparty/MeshLib checkout <commit or tag>
git add thirdparty/MeshLib
```

Then bring its nested submodules to the new commit before building:

- Windows: `scripts\clone_submodules_windows.ps1` (PowerShell 7.3+);
- wasm: `bash thirdparty/MeshLib/scripts/clone_submodules_emscripten.sh`;
- Linux, mac: `git submodule update --init --recursive --depth 1`.

What CI does about it by itself: every cache of MeshLib and of its thirdparty
(wasm, Ubuntu, mac) is keyed by the MeshLib commit, so the first run after a bump
rebuilds them and the next ones take them from the cache. Locally, delete the
`build/wasm-thirdparty-*` and `build/wasm-meshlib-*` folders of the variants you
build (or `build/linux-meshlib-*`), and they are rebuilt on the next build.

## How wasm is built on CI

There is no image of our own: the wasm jobs run in the official
`emscripten/emsdk:<version>` container and build the rest themselves.

1. **Prepare emsdk** - installs `ninja-build`, `gettext` (msgfmt for the
   translations), `pkg-config` and `gh` (the upload to a release on main), and applies MeshLib's fix of emscripten's
   proxying (`thirdparty/MeshLib/docker/patches/emscripten-26582.patch`,
   `system/lib/pthread/proxying.c`); `libc-mt` is rebuilt with it on first use.
2. **wasm thirdparty** - `scripts/build_wasm_thirdparty.sh` builds it into
   `build/wasm-thirdparty-<x32|x64>-<mt|st>`, only when the cache misses. The key:
   the MeshLib commit, the hash of our scripts that build it, and the emsdk version.
   The build trees are deleted before the cache is saved; only what is installed
   stays.
3. **MeshLib** - built by `scripts/build_source.sh` when its cache misses
   (`build/wasm-meshlib-…/Release/bin`), keyed by the MeshLib commit. The variants
   keep their config headers in `bin/meshlib-config` (see `scripts/build_source.sh`).
4. **SmileInspector** - `scripts/build_source.sh`.

A first run of a variant builds its thirdparty and MeshLib, which is why the wasm jobs
have a long timeout; the following runs take both from the cache. A release branch
takes neither from the cache and builds both anew.

The compiler is the stock clang of emsdk. MeshLib's own image swaps in a clang built
with PGO, which only compiles faster; ours does without it, so a build that misses the
caches takes longer, and the result is the same.

## Bumping emsdk

The version appears in these places, all of which must agree:

- `container: image: emscripten/emsdk:<version>` in
  `.github/workflows/build-test-emscripten.yml`,
  `build-test-emscripten-viewer.yml` and
  `build-test-emscripten-patient-viewer.yml` (3);
- the `-emsdk-<version>` suffix of the wasm thirdparty cache key in the same three
  files (3), so the thirdparty is rebuilt with the new compiler;
- the same suffix of the wasm MeshLib cache key in the same three files (3), so
  MeshLib is rebuilt with it on that thirdparty;
- `README.md`, where local setup installs emsdk (`./emsdk install <version>`, 2).

Check that the proxying patch still applies to the new emscripten
(`git apply --check` in `<emsdk>/upstream/emscripten`): MeshLib drops it from its
Dockerfile once the fix is upstream, and then the "Prepare emsdk" step drops it too.
Locally, apply the same patch to your emsdk.

## Related pin: vcpkg for the Windows builds

The Windows jobs have their own version pin that must likewise follow MeshLib -
`VCPKG_VERSION` in `.github/workflows/build-test-windows.yml`, plus the
`git checkout <version>` line in `README.md` (OraCAD's `build-windows.yml`
in the [OraCad](https://github.com/MeshInspector/OraCad) repository carries
one of its own). `build-test-windows.yml` verifies it and throws
`vcpkg revision mismatch` when it disagrees with the runner.

## Check how MeshLib changes a mesh

Our mesh objects share one `MR::Mesh` between several of them, and
`DentalMeshObject::varMesh()` copies the mesh before it is changed, and fails while
the case is locked or the mesh protected (see CLAUDE.md, `meshPtr()`). The override
works because `varMesh()` is virtual. Two ways into the mesh are not, and a MeshLib
plugin that changes one of our meshes through them changes it under every object
that shares it, with nothing failing:

- `ObjectMeshHolder::varMeshPtr()` - non-virtual, the mutable pair of `meshPtr()`;
- `ObjectMeshHolder::data().mesh` - a `shared_ptr<Mesh>` to the same mesh.

Our own code is kept from both by `scripts/check_deprecated_calls.py`. MeshLib is
not, so after every bump search it:

```bash
cd thirdparty/MeshLib
git grep -n -e 'varMeshPtr()' -e 'data()\.mesh\b' -- '*.cpp' '*.h'
```

The expected hit is the declaration itself, `source/MRMesh/MRObjectMeshHolder.h`.
Any other is a call to read: if it changes a mesh that may be ours - a plugin
working on the selected object, a tool of the ribbon - ask the platform team to go
through `varMesh()` there, or to make `varMeshPtr()` call it.

There is a third way, and it replaces the mesh instead of changing it:
`ObjectMeshHolder::setData( ObjectMeshData&& )` and `updateData( ObjectMeshData& )`
put a whole `ObjectMeshData` in place, the pointer to the mesh with it, and
`ChangeMeshDataAction` is built on `updateData`. They would pass by the lock of the
case, the protection of the mesh and `LinksMeshesCounter`, so `DentalMeshObject`
overrides both with `MLHelpers::fatalError`: nothing of ours or of MeshLib calls them on
a dental object (MeshLib calls `setData` only on an `ObjectMesh` it has just loaded),
and a call that appears would stop the application rather than change a shared mesh
behind it. `PartialChangeMeshDataAction`, which sculpting and our own
`HistoryActions.cpp` use, is not this way, whatever its name says: it goes through
`updateMesh()` and `varMesh()`. Our Object Section shows sections and cuts nothing.

What to watch after a bump is who calls them, so compare the list of files with the
one of the commit being left:

```bash
cd thirdparty/MeshLib
P='ChangeMeshDataAction|[.>]setData\(|updateData\('
git grep -l -E "$P" HEAD -- 'source/*.cpp' 'source/*.h'              # the new MeshLib
git grep -l -E "$P" <old MeshLib commit> -- 'source/*.cpp' 'source/*.h'   # the one before
```

A call on a dental object now ends the application, so a file that is new in the list is a
plugin to read the same way: is it in
`*Items.json` / `*UI.json`, and on what object does it work. The ribbon items of
MeshLib in our layouts are those of MRCommonPlugins (Undo, Redo, the viewports, the
camera views, Rotator).
