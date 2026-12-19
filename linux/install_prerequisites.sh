#!/bin/bash
set -e

# Detect script directory and operate relative to it
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

SOLUTION_SOURCE_DIR_ABS="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# ------------------------------------------------------------------
# Build MeshLib thirdparties (cpr, glad, gtest, E57Format, OpenCTM,
# clip, fastmcpp, ...) via MeshLib's own scripts.
# Redirect output away from the submodule via env vars consumed
# by build_thirdparty.sh:
#   MESHLIB_THIRDPARTY_BUILD_DIR  - build cache (CMakeFiles, ninja)
#   MESHLIB_THIRDPARTY_ROOT_DIR   - install prefix (lib/, include/, share/)
#
# install_thirdparty.sh is intentionally NOT called: it would copy
# to /usr/local/lib, but SmileInspector links against MESHLIB_THIRDPARTY_ROOT_DIR
# directly, so the system copy is redundant.
# ------------------------------------------------------------------
MESHLIB_THIRDPARTY_BUILD_DIR="${SOLUTION_SOURCE_DIR_ABS}/build/linux-meshlib-thirdparty-build"
MESHLIB_THIRDPARTY_ROOT_DIR="${SOLUTION_SOURCE_DIR_ABS}/build/linux-meshlib-thirdparty"
mkdir -p "${MESHLIB_THIRDPARTY_BUILD_DIR}"
mkdir -p "${MESHLIB_THIRDPARTY_ROOT_DIR}"

echo "=== Building MeshLib thirdparties ==="
echo "  Build cache: ${MESHLIB_THIRDPARTY_BUILD_DIR}"
echo "  Install dir: ${MESHLIB_THIRDPARTY_ROOT_DIR}"

export MESHLIB_THIRDPARTY_BUILD_DIR
export MESHLIB_THIRDPARTY_ROOT_DIR
# Skip interactive emscripten prompt - we always build native Linux here.
export MR_EMSCRIPTEN=OFF
# Nothing is written into the submodule: the glad generator runs from its sources there and would leave its
# __pycache__ beside them.
export PYTHONDONTWRITEBYTECODE=1

pushd ../thirdparty/MeshLib
bash ./scripts/build_thirdparty.sh
popd

# ------------------------------------------------------------------
# mimalloc 3.5: MeshLib libraries allocate BitSet blocks with it since MI v2.5.9.437d
# (cmake/Modules/Mimalloc.cmake, mr_find_mimalloc). Submodule thirdparty tree has none,
# only MeshLib's CPM one builds it, so fetch and build it here with the same options
# as thirdparty/cpm/stage1/CMakeLists.txt: shared, without malloc override.
# ------------------------------------------------------------------
if ! find "${MESHLIB_THIRDPARTY_ROOT_DIR}" -name 'mimalloc-config.cmake' | grep -q . ; then
  echo "=== Building mimalloc ==="
  # What MeshLib's scripts/fetch_cpm_thirdparty.sh does, but in our build/: that script configures into
  # the submodule's build/thirdparty_fetch and downloads into its thirdparty_sources, neither of which it
  # lets the caller move. Both go into the thirdparty build dir, which build_thirdparty.sh starts afresh.
  MIMALLOC_FETCH_DIR="${MESHLIB_THIRDPARTY_BUILD_DIR}/cpm_fetch"
  cmake -S "${SOLUTION_SOURCE_DIR_ABS}/thirdparty/MeshLib/thirdparty/cpm/fetch" -B "${MIMALLOC_FETCH_DIR}" \
    -D CPM_SOURCE_CACHE="${MIMALLOC_FETCH_DIR}/sources" \
    -D MESHLIB_FETCH_PACKAGES=mimalloc \
    -D MESHLIB_FETCH_OUTPUT="${MIMALLOC_FETCH_DIR}/thirdparty_sources.sh"
  # sets SRC_mimalloc
  source "${MIMALLOC_FETCH_DIR}/thirdparty_sources.sh"

  # a thirdparty of MeshLib, so it builds among them and goes away when they are deleted
  MIMALLOC_BUILD_DIR="${MESHLIB_THIRDPARTY_BUILD_DIR}/mimalloc"
  cmake -S "${SRC_mimalloc}" -B "${MIMALLOC_BUILD_DIR}" \
    -D CMAKE_BUILD_TYPE=Release \
    -D CMAKE_INSTALL_PREFIX="${MESHLIB_THIRDPARTY_ROOT_DIR}" \
    -D CMAKE_POSITION_INDEPENDENT_CODE=ON \
    -D MI_OVERRIDE=OFF \
    -D MI_LOCAL_DYNAMIC_TLS=ON \
    -D MI_USE_CXX=ON \
    -D MI_BUILD_STATIC=OFF \
    -D MI_BUILD_OBJECT=OFF \
    -D MI_BUILD_TESTS=OFF \
    -D MI_INSTALL_TOPLEVEL=ON
  cmake --build "${MIMALLOC_BUILD_DIR}" -j"$(nproc)"
  cmake --install "${MIMALLOC_BUILD_DIR}"
fi

echo "=== install_prerequisites.sh complete ==="