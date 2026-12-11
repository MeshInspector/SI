#!/bin/bash
# Linux (Ubuntu) SmileInspector build.
# Root CMakeLists + MeshLib (.so) + clang-17 for both MeshLib and SI.
# The MLHelpers reflection code does not compile under gcc; SI desktop is
# clang-only (same as the macOS build).
# MeshLib is built with -fvisibility=default (Step 1) so that plugin
# typeinfo/vtable are exported for SI's shared-library linkage; it is reused
# if already present (set MESHLIB_KEEP_BUILD=OFF to force a rebuild).
# Resources/JSON/fonts are copied next to the executable by CMake at build time.

SOLUTION_SOURCE_DIR_ABS="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LOG_DIR="${SOLUTION_SOURCE_DIR_ABS}/build/build_logs"
mkdir -p "${LOG_DIR}"
dt=$(date '+%d-%m-%Y_%H-%M-%S')
logfile="${LOG_DIR}/build_source_${dt}.log"
printf "SI build started. Log: %s\n" "${logfile}"

: "${MESHLIB_KEEP_BUILD:=ON}"

# ---- Compiler selection ----
if [[ $OSTYPE == 'linux'* ]]; then
  source /etc/os-release
  echo "Host system: ${NAME} ${VERSION_ID}"
  # clang-17 for BOTH C and C++ on Ubuntu (reflection code is clang-only).
  : "${CMAKE_C_COMPILER:=/usr/bin/clang-17}"
  : "${CMAKE_CXX_COMPILER:=/usr/bin/clang++-17}"
else
  echo 'Only Linux builds are supported here. Aborting.'
  exit 1
fi

set -eo pipefail

# ---- Paths ----
MESHLIB_TP="${SOLUTION_SOURCE_DIR_ABS}/build/linux-meshlib-thirdparty"
MESHLIB_BUILD_DIR="${SOLUTION_SOURCE_DIR_ABS}/build/linux-meshlib-x64"
MESHLIB_X64="${MESHLIB_BUILD_DIR}/Release"
MESHLIB_SOURCE_DIR="${SOLUTION_SOURCE_DIR_ABS}/thirdparty/MeshLib"
SI_BUILD_DIR="${SOLUTION_SOURCE_DIR_ABS}/build/linux-si-x64/Release"
SI_OUTPUT_DIR="${SI_BUILD_DIR}/bin"

if [ ! -d "${MESHLIB_TP}/lib" ]; then
  echo "ERROR: MeshLib thirdparty not found at ${MESHLIB_TP}/lib"
  echo "Run ./install_prerequisites.sh first."
  exit 1
fi

# MeshLib does NOT use find_package for some deps (E57Format, OpenCTM, ...).
# Expose thirdparty include/lib on the compiler/linker search paths.
export CPATH="${MESHLIB_TP}/include${CPATH:+:${CPATH}}"
export CPATH="${MESHLIB_SOURCE_DIR}/thirdparty/googletest/googletest/include${CPATH:+:${CPATH}}"
export LIBRARY_PATH="${MESHLIB_TP}/lib${LIBRARY_PATH:+:${LIBRARY_PATH}}"
export LD_LIBRARY_PATH="${MESHLIB_TP}/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"

# ---- Step 1: build MeshLib only if its .so are missing (or rebuild forced) ----
MESHLIB_REBUILD_REQUIRED=0
[ "${MESHLIB_KEEP_BUILD}" != "ON" ] && MESHLIB_REBUILD_REQUIRED=1
[ ! -f "${MESHLIB_X64}/bin/libMRViewer.so" ] && MESHLIB_REBUILD_REQUIRED=1

if [ "${MESHLIB_REBUILD_REQUIRED}" != 0 ]; then
  echo "MeshLib .so missing -> building MeshLib first"
  rm -rf "${MESHLIB_BUILD_DIR}"
  mkdir -p "${MESHLIB_X64}"
  pushd "${MESHLIB_X64}"
  cmake "${MESHLIB_SOURCE_DIR}" \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER="${CMAKE_C_COMPILER}" \
      -DCMAKE_CXX_COMPILER="${CMAKE_CXX_COMPILER}" \
      -DCMAKE_PREFIX_PATH="${MESHLIB_TP}" \
      -DTHIRDPARTY_ROOT_DIR="${MESHLIB_TP}" \
      -DMESHLIB_BUILD_MRCUDA=0 \
      -DBUILD_TESTING=OFF \
      -DMRIOEXTRAS_NO_STEP=ON \
      -DMRIOEXTRAS_NO_PDF=ON \
      -DMESHLIB_BUILD_MCP=OFF \
      -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -fvisibility=default" \
      -DCMAKE_C_FLAGS_RELEASE="-O3 -DNDEBUG -fvisibility=default" |& tee -a "${logfile}"
  cmake --build . -j"$(nproc)" |& tee -a "${logfile}"
  popd
  rm -rf "${SI_BUILD_DIR}"   # MeshLib changed -> force SI reconfigure
fi

# ---- Step 2: configure + build SI (root CMakeLists, prebuilt MeshLib .so) ----
cmake -B "${SI_BUILD_DIR}" -S "${SOLUTION_SOURCE_DIR_ABS}" \
      -DCMAKE_C_COMPILER="${CMAKE_C_COMPILER}" \
      -DCMAKE_CXX_COMPILER="${CMAKE_CXX_COMPILER}" \
      -DMESHLIB_PREBUILT_DIR="${MESHLIB_X64}" \
      -DMESHLIB_BUILT_LIBRARIES="${MESHLIB_TP}" \
      -DCMAKE_PREFIX_PATH="${MESHLIB_TP}" \
      -DCMAKE_BUILD_TYPE=Release \
      -DBUILD_SMILEINSPECTOR=ON \
      -DBUILD_SMILEINSPECTOR_VIEWER=OFF \
      -DMESHLIB_BUILD_MRCUDA=0 |& tee -a "${logfile}"

cmake --build "${SI_BUILD_DIR}" -j"$(nproc)" |& tee -a "${logfile}"

# ---- Step 3: gather runtime .so into bin/ (next to executable, $ORIGIN) ----
# -a keeps the symlinks of a versioned .so: only its SONAME file is loaded, and -f made the links copies of it
echo "Copy runtime libraries"
cp -a -f -v "${MESHLIB_TP}/lib/"*.so* "${SI_OUTPUT_DIR}/" 2>/dev/null || true
cp -a -f -v "${MESHLIB_X64}/bin/"* "${SI_OUTPUT_DIR}/" 2>/dev/null || true
# what MeshLib builds and SI never loads: its own programs, the allocator override only MeshViewer takes, embedded
# python and glTF that nothing names. The fonts stay in bin/ itself, where a flat bin/ looks for them
( cd "${SI_OUTPUT_DIR}" && rm -f MeshViewer meshconv libMRMimallocOverride.so libMREmbeddedPython.so libtinygltf.so* )
# static archives our CMake writes next to the programs
find "${SI_OUTPUT_DIR}" -maxdepth 1 -name '*.a' -delete

# ---- Step 4: patchelf RUNPATH=$ORIGIN ----
# the files only: through a symlink patchelf would rewrite its target once more
find "${SI_OUTPUT_DIR}" -type f -name '*.so*' -exec patchelf --set-rpath '$ORIGIN' {} \; 2>/dev/null || true
[ -f "${SI_OUTPUT_DIR}/SmileInspector" ] && patchelf --set-rpath '$ORIGIN' "${SI_OUTPUT_DIR}/SmileInspector"
# the console too: without it its runpath names the build host's folders, and it finds no .so of bin/ elsewhere
[ -f "${SI_OUTPUT_DIR}/SmileInspectorConsole" ] && patchelf --set-rpath '$ORIGIN' "${SI_OUTPUT_DIR}/SmileInspectorConsole"

echo "=== Build complete ==="
echo "Run from: ${SI_OUTPUT_DIR}"
