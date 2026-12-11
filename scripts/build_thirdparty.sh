#!/bin/bash
set -e

SCRIPT_DIR=$(dirname "$0")
SCRIPT_DIR="$(cd -- "$SCRIPT_DIR" && pwd)"
PROJECT_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
BUILD_DIR=${PROJECT_ROOT}/build;

printf "Path: ${SCRIPT_DIR}\n\n"

if [[ $OSTYPE == 'darwin'* ]]; then
  # the macOS build is a single pass and needs no separate thirdparty step
  printf "Nothing to build here on macOS.\n\n"
  exit 0
fi

mkdir -p "${BUILD_DIR}/build_logs"
# Use '-' instead of ':' (illegal on Windows FS)
dt=$(date '+%Y-%m-%d_%H-%M-%S')
logfile="${BUILD_DIR}/build_logs/install_thirdparty_${dt}.log"
# Mirror all stdout+stderr to logfile while keeping console output
exec > >(tee -a "${logfile}") 2>&1
printf "Thirdparty build script started.\nYou could find output in ${logfile}\n"

MR_EMSCRIPTEN="ON"
MR_EMSCRIPTEN_SINGLETHREAD=0
MR_EMSCRIPTEN_WASM64=0

if [ $MR_EMSCRIPTEN = "ON" ]; then
  if [[ $EMSCRIPTEN_WASM64 = "ON" ]]; then
    MR_EMSCRIPTEN_WASM64=1
  fi
  if [[ $EMSCRIPTEN_SINGLETHREAD = "ON" ]]; then
    MR_EMSCRIPTEN_SINGLETHREAD=1
  fi
fi

# Build target directory: depends on arch and threading mode
ARCH_SUFFIX="x32"
if [[ "${MR_EMSCRIPTEN_WASM64}" = "1" ]]; then
    ARCH_SUFFIX="x64"
fi
THREAD_SUFFIX="mt"
if [[ "${MR_EMSCRIPTEN_SINGLETHREAD}" = "1" ]]; then
    THREAD_SUFFIX="st"
fi

TARGET_LIB_DIR="${BUILD_DIR}/wasm-thirdparty-${ARCH_SUFFIX}-${THREAD_SUFFIX}"
if ! [ -d "${TARGET_LIB_DIR}/" ]; then
  mkdir -p ${TARGET_LIB_DIR}
fi

printf "\r EMSCRIPTEN_WASM64=%s \n MR_EMSCRIPTEN_WASM64=%s \n\n"  "$EMSCRIPTEN_WASM64" "${MR_EMSCRIPTEN_WASM64}"

MESHLIB_THIRDPARTY_INSTALLATION_DIR=${TARGET_LIB_DIR}
SI_THIRDPARTY_DIR="${PROJECT_ROOT}/thirdparty/"
MESHLIB_THIRDPARTY_ROOT_DIR=${SI_THIRDPARTY_DIR}/MeshLib
MESHLIB_THIRDPARTY_DIR=${SI_THIRDPARTY_DIR}/MeshLib/thirdparty
MESHLIB_THIRDPARTY_SCRIPT_DIR=${SI_THIRDPARTY_DIR}/MeshLib/scripts/thirdparty
EMSCRIPTEN_ROOT="${EMSDK}/upstream/emscripten"

# build Thirdparty
printf "\rRunning cmake\n\n"
pushd ${TARGET_LIB_DIR}

MR_CMAKE_OPTIONS="\
  -D CMAKE_INSTALL_PREFIX=${TARGET_LIB_DIR} \
  -D CMAKE_BUILD_TYPE=Release \
  -D CMAKE_POLICY_VERSION_MINIMUM=3.5 \
"

MR_CMAKE_OPTIONS="${MR_CMAKE_OPTIONS} \
  -D CMAKE_TOOLCHAIN_FILE=${EMSCRIPTEN_ROOT}/cmake/Modules/Platform/Emscripten.cmake \
  -D CMAKE_FIND_ROOT_PATH=${TARGET_LIB_DIR} \
  -D CMAKE_PREFIX_PATH=${TARGET_LIB_DIR} \
  -D MR_EMSCRIPTEN=1 \
  -D MR_EMSCRIPTEN_SINGLETHREAD=${MR_EMSCRIPTEN_SINGLETHREAD} \
  -D MR_EMSCRIPTEN_WASM64=${MR_EMSCRIPTEN_WASM64} \
  -D CMAKE_MODULE_PATH="${TARGET_LIB_DIR}/lib" \
  -D EXPECTED_BUILD_TESTS=ON \
  -D BUILD_TESTING=OFF \
"

export CFLAGS=""
export CXXFLAGS=""
export LDFLAGS=""

if [[ ${MR_EMSCRIPTEN_SINGLETHREAD} == 0 ]] ; then
  CFLAGS="${CFLAGS} -pthread"
  CXXFLAGS="${CXXFLAGS} -pthread"
  MR_CMAKE_OPTIONS="${MR_CMAKE_OPTIONS} \
    -D MR_DISABLE_EMSCRIPTEN_ASYNCIFY=ON  \
  "
fi
if [[ ${MR_EMSCRIPTEN_WASM64} == 1 ]] ; then
  CFLAGS="${CFLAGS} -s MEMORY64=1"
  CXXFLAGS="${CXXFLAGS} -s MEMORY64=1"
  LDFLAGS="${LDFLAGS} -s MEMORY64=1"
fi

source "${SCRIPT_DIR}/emsdk_tools.sh"

if [[ ${MR_EMSCRIPTEN_WASM64} == 1 ]]; then
    EMSCRIPTEN_ARCH_DIR="wasm64-emscripten"
    si_emsdk_run embuilder build zlib --wasm64 || echo "[WARN] embuilder zlib failed, continuing"
else
    EMSCRIPTEN_ARCH_DIR="wasm32-emscripten"
    si_emsdk_run embuilder build zlib || echo "[WARN] embuilder zlib failed, continuing"
fi

EMSCRIPTEN_ZLIB_LIB="${EMSCRIPTEN_ROOT}/cache/sysroot/lib/${EMSCRIPTEN_ARCH_DIR}/libz.a"

if [[ ! -f "${EMSCRIPTEN_ZLIB_LIB}" ]]; then
    echo "[ERROR] zlib port not found at ${EMSCRIPTEN_ZLIB_LIB}"
    exit 1
fi

mkdir -p "${TARGET_LIB_DIR}/include/zlib"
cp "${EMSCRIPTEN_ROOT}/cache/sysroot/include/zlib.h"  "${TARGET_LIB_DIR}/include/zlib/"
cp "${EMSCRIPTEN_ROOT}/cache/sysroot/include/zconf.h" "${TARGET_LIB_DIR}/include/zlib/"

MR_CMAKE_OPTIONS="${MR_CMAKE_OPTIONS} \
  -D ZLIB_LIBRARY=${EMSCRIPTEN_ZLIB_LIB} \
  -D ZLIB_INCLUDE_DIR=${TARGET_LIB_DIR}/include/zlib"

printf "Using ZLIB: %s\n" "${EMSCRIPTEN_ZLIB_LIB}"

# ------------------------------------------------------------------
# Boost libraries (separate, before USE_BOOST_HEADERS=1 is enabled)
# ------------------------------------------------------------------
# Download and build Boost inside TARGET_LIB_DIR (build folder, not tracked by git)
BOOST_SRC_DIR="${TARGET_LIB_DIR}/boost-libs"
# Clean previous source if exists (to re-apply patches on every build)
if [ -d "${BOOST_SRC_DIR}" ]; then
    printf "Removing previous boost-libs sources to force re-download and re-patch...\n"
    rm -rf "${BOOST_SRC_DIR}"
fi

CMAKE_OPTIONS="${MR_CMAKE_OPTIONS}" ${MESHLIB_THIRDPARTY_SCRIPT_DIR}/boost-libs-download.sh "${BOOST_SRC_DIR}"
CMAKE_OPTIONS="${MR_CMAKE_OPTIONS}" ${MESHLIB_THIRDPARTY_SCRIPT_DIR}/boost-libs.sh "${BOOST_SRC_DIR}"

# remove excess header files as they're distributed by Emscripten
find ${TARGET_LIB_DIR}/include/boost -mindepth 1 -maxdepth 1 -not -name 'locale*' -exec rm -r "{}" \;

export CXXFLAGS="${CXXFLAGS} -s USE_BOOST_HEADERS=1"

# build libjpeg-turbo separately
CMAKE_OPTIONS="${MR_CMAKE_OPTIONS}" ${MESHLIB_THIRDPARTY_SCRIPT_DIR}/libjpeg-turbo.sh ${MESHLIB_THIRDPARTY_DIR}/libjpeg-turbo 
# build MbedTLS separately
CMAKE_OPTIONS="${MR_CMAKE_OPTIONS}" ${MESHLIB_THIRDPARTY_SCRIPT_DIR}/mbedtls.sh ${MESHLIB_THIRDPARTY_DIR}/mbedtls 

# ------------------------------------------------------------------
# Top-level MeshLib thirdparty cmake (umbrella)
# ------------------------------------------------------------------
mkdir -p meshlib_thirdparty_build
cmake -S ${MESHLIB_THIRDPARTY_DIR} -B meshlib_thirdparty_build ${MR_CMAKE_OPTIONS}
cmake --build meshlib_thirdparty_build -j ${NPROC}
cmake --install meshlib_thirdparty_build

# build Eigen separately
CMAKE_OPTIONS="${MR_CMAKE_OPTIONS}" ${MESHLIB_THIRDPARTY_SCRIPT_DIR}/eigen.sh ${MESHLIB_THIRDPARTY_DIR}/eigen
# build libE57Format separately
CMAKE_OPTIONS="${MR_CMAKE_OPTIONS}" ${MESHLIB_THIRDPARTY_SCRIPT_DIR}/libE57Format.sh ${MESHLIB_THIRDPARTY_DIR}/libE57Format 
# build OpenVDB separately
export CXXFLAGS="${CXXFLAGS} -Wno-missing-template-arg-list-after-template-kw"
CMAKE_OPTIONS="${MR_CMAKE_OPTIONS}" ${MESHLIB_THIRDPARTY_SCRIPT_DIR}/openvdb.sh ${MESHLIB_THIRDPARTY_DIR}/openvdb/v10/openvdb 

popd

# After thirdparty is built, build MeshLib variants (Step 2) on top of it.
# Skip this in CI mode (USE_LEGACY_BUILD_PATH=1) where MeshLib is built
# as part of the same cmake session as SmileInspector via add_subdirectory.
if [ "${USE_LEGACY_BUILD_PATH:-0}" = "1" ]; then
    printf "\nUSE_LEGACY_BUILD_PATH=1: skipping separate MeshLib build (Step 2).\n"
    printf "MeshLib will be built together with SmileInspector in the same CMake session.\n\n"
else
    printf "\nBuilding full MeshLib on top of thirdparty (Step 2)...\n\n"
    BUILD_ONLY_MESHLIB=1 "${SCRIPT_DIR}/build_source.sh"
    
    printf "\nBuilding viewer-variant MeshLib (no voxels)...\n\n"
    BUILD_ONLY_MESHLIB=1 MESHLIB_FOR_VIEWER=1 "${SCRIPT_DIR}/build_source.sh"
fi

printf "\rThirdparty build script successfully finished. Required libs located in ./lib folder. You could run ./scripts/build_source.sh\n\n"
