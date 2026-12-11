#!/bin/bash
set -e

SCRIPT_DIR=$(dirname "$0")
SCRIPT_DIR="$(cd -- "$SCRIPT_DIR" && pwd)"
PROJECT_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
BUILD_DIR=${PROJECT_ROOT}/build;

# Build type (defaults to Release)
BUILD_TYPE="${CMAKE_BUILD_TYPE:-Release}"

# Mode: MeshLib-only build (called by build_thirdparty.sh after thirdparty)
BUILD_ONLY_MESHLIB="${BUILD_ONLY_MESHLIB:-0}"

# VERBOSE=1 prints full compiler command lines. Useful when investigating flags,
# but such lines exceed 4000 chars and CI truncates them, hiding the file name.
if [ "${VERBOSE:-0}" = "1" ]; then
    CMAKE_VERBOSE_BUILD="ON"
    NINJA_VERBOSE="-v"
else
    CMAKE_VERBOSE_BUILD="OFF"
    NINJA_VERBOSE=""
fi

mkdir -p "${BUILD_DIR}/build_logs"
# Use '-' instead of ':' (illegal on Windows FS)
dt=$(date '+%Y-%m-%d_%H-%M-%S')
if [ "${BUILD_ONLY_MESHLIB}" = "1" ]; then
    logfile="${BUILD_DIR}/build_logs/build_meshlib_${dt}.log"
else
    logfile="${BUILD_DIR}/build_logs/build_si_${dt}.log"
fi
# Mirror all output to logfile
exec > >(tee -a "${logfile}") 2>&1
printf "Project build script started.\nYou can find output in: %s\n" "${logfile}"

MR_EMSCRIPTEN="ON"
MR_EMSCRIPTEN_SINGLETHREAD=0
MR_EMSCRIPTEN_WASM64=0
MR_THIRDPARTY_DIR="${SCRIPT_DIR}/../thirdparty/"

if [ $MR_EMSCRIPTEN = "ON" ]; then
  if [[ $EMSCRIPTEN_WASM64 = "ON" ]]; then
    MR_EMSCRIPTEN_WASM64=1
  fi
  if [[ $EMSCRIPTEN_SINGLETHREAD = "ON" ]]; then
    MR_EMSCRIPTEN_SINGLETHREAD=1
  fi
fi

# Determine which project to build (used in BIN dir suffix).
# In MeshLib-only mode, project selection is irrelevant - we build all MeshLib targets.
if [ "${BUILD_ONLY_MESHLIB}" = "1" ]; then
  BUILD_SMILEINSPECTOR="OFF"
  BUILD_SMILEINSPECTOR_VIEWER="OFF"
  BUILD_SMILEINSPECTOR_PATIENT_VIEWER="OFF"
  PROJECT_SUFFIX="meshlib"
elif [ "$2" = "SmileInspectorViewer" ]; then
  BUILD_SMILEINSPECTOR="OFF"
  BUILD_SMILEINSPECTOR_VIEWER="ON"
  BUILD_SMILEINSPECTOR_PATIENT_VIEWER="OFF"
  PROJECT_SUFFIX="si-viewer"
elif [ "$2" = "SmilePatientViewer" ]; then
  BUILD_SMILEINSPECTOR="OFF"
  BUILD_SMILEINSPECTOR_VIEWER="OFF"
  BUILD_SMILEINSPECTOR_PATIENT_VIEWER="ON"
  PROJECT_SUFFIX="si-patient"
else
  BUILD_SMILEINSPECTOR="ON"
  BUILD_SMILEINSPECTOR_VIEWER="OFF"
  BUILD_SMILEINSPECTOR_PATIENT_VIEWER="OFF"
  PROJECT_SUFFIX="si"
fi

# Determine arch and threading suffix
ARCH_SUFFIX="x32"
if [[ "${MR_EMSCRIPTEN_WASM64}" = "1" ]]; then
    ARCH_SUFFIX="x64"
fi
THREAD_SUFFIX="mt"
if [[ "${MR_EMSCRIPTEN_SINGLETHREAD}" = "1" ]]; then
    THREAD_SUFFIX="st"
fi

if [[ "${USE_LEGACY_BUILD_PATH:-0}" = "1" ]]; then
    TARGET_LIB_DIR="${BUILD_DIR}/lib"
    echo "Thirdparty layout: legacy -> ${TARGET_LIB_DIR}"
else
    TARGET_LIB_DIR="${BUILD_DIR}/wasm-thirdparty-${ARCH_SUFFIX}-${THREAD_SUFFIX}"
    echo "Thirdparty layout: standard -> ${TARGET_LIB_DIR}"
fi

if ! [ -d "${TARGET_LIB_DIR}" ]; then
  printf "\n[ERROR] Thirdparty build directory not found:\n"
  printf "        ${TARGET_LIB_DIR}\n\n"
  printf "Run thirdparty build first, or (in legacy/CI mode)\n"
  printf "create ${TARGET_LIB_DIR} as symlink to prebuilt thirdparty.\n\n"
  exit 1
fi

# Path layout depends on mode:
#   BUILD_ONLY_MESHLIB=1     -> build/wasm-meshlib-<arch>-<thread>/<BuildType>
#   USE_LEGACY_BUILD_PATH=1  -> build/WebViewer  (CI artifacts publishing path)
#   default                  -> build/wasm-<project>-<arch>-<thread>/<BuildType>
if [ "${BUILD_ONLY_MESHLIB}" = "1" ]; then
    if [ "${MESHLIB_FOR_VIEWER:-0}" = "1" ]; then
        TARGET_BIN_DIR="${BUILD_DIR}/wasm-meshlib-viewer-${ARCH_SUFFIX}-${THREAD_SUFFIX}/${BUILD_TYPE}"
        echo "Path layout: meshlib-viewer-only -> ${TARGET_BIN_DIR}"
    else
        TARGET_BIN_DIR="${BUILD_DIR}/wasm-meshlib-${ARCH_SUFFIX}-${THREAD_SUFFIX}/${BUILD_TYPE}"
        echo "Path layout: meshlib-only -> ${TARGET_BIN_DIR}"
    fi
elif [[ "${USE_LEGACY_BUILD_PATH:-0}" = "1" ]]; then
    TARGET_BIN_DIR="${BUILD_DIR}/WebViewer"
    echo "Path layout: legacy -> ${TARGET_BIN_DIR}"
else
    TARGET_BIN_DIR="${BUILD_DIR}/wasm-${PROJECT_SUFFIX}-${ARCH_SUFFIX}-${THREAD_SUFFIX}/${BUILD_TYPE}"
    echo "Path layout: standard -> ${TARGET_BIN_DIR}"
fi

printf "\r EMSCRIPTEN_WASM64=%s \n MR_EMSCRIPTEN_WASM64=%s \n\n"  "$EMSCRIPTEN_WASM64" "${MR_EMSCRIPTEN_WASM64}"

if [ "${BUILD_ONLY_MESHLIB}" = "1" ]; then
  printf "Building MeshLib only (Step 2)\n\n"
elif [ "$BUILD_SMILEINSPECTOR" = "ON" ]; then
  printf "Building Smile Inspector\n\n"
elif [ "$BUILD_SMILEINSPECTOR_VIEWER" = "ON" ]; then
  printf "Building Smile Inspector Viewer\n\n"
else
  printf "Building Smile Patient Viewer\n\n"
fi

mkdir -p "${TARGET_BIN_DIR}"

# MeshLib configures its config_cmake.h into its own source tree, so the variant configured last - with voxels or
# without, for the viewers - decides what every later build reads, the prebuilt one of the other variant included.
# Each variant keeps its own copies in bin/ (what the CI caches) and puts them back before SmileInspector is built.
MESHLIB_ROOT="${PROJECT_ROOT}/thirdparty/MeshLib"

# Both files exist and hold the same text; by bash alone - cmp and diff are not in every msys2.
# Usage:  same_text "${FILE_A}" "${FILE_B}"
same_text() {
    [ -f "$1" ] && [ -f "$2" ] && [ "$(< "$1")" = "$(< "$2")" ]
}

# Usage:  save_meshlib_config "${MESHLIB_VARIANT_DIR}"
save_meshlib_config() {
    local dest="$1/bin/meshlib-config"
    rm -rf "${dest}"
    ( cd "${MESHLIB_ROOT}" && find source -maxdepth 2 -name config_cmake.h 2>/dev/null ) |
    while read -r rel; do
        mkdir -p "${dest}/$(dirname "${rel}")"
        cp "${MESHLIB_ROOT}/${rel}" "${dest}/${rel}"
    done
    echo "MeshLib config headers saved to ${dest}"
}

# Returns 1 if the variant has none saved (built before they were kept).
# Usage:  restore_meshlib_config "${MESHLIB_VARIANT_DIR}"
restore_meshlib_config() {
    local src="$1/bin/meshlib-config"
    [ -d "${src}" ] || return 1
    # kept while MeshLib was nested in another submodule: paths of another layout
    [ -d "${src}/MeshLib" ] && return 1
    # one the variant does not configure must not stay from the other
    ( cd "${MESHLIB_ROOT}" && find source -maxdepth 2 -name config_cmake.h 2>/dev/null ) |
    while read -r rel; do
        [ -f "${src}/${rel}" ] || rm -f "${MESHLIB_ROOT}/${rel}"
    done
    # only a header that differs is copied: a new time on the same one rebuilds every unit including it
    ( cd "${src}" && find . -name config_cmake.h ) | while read -r rel; do
        same_text "${src}/${rel}" "${MESHLIB_ROOT}/${rel}" || cp "${src}/${rel}" "${MESHLIB_ROOT}/${rel}"
    done
    echo "MeshLib config headers restored from ${src}"
}

# Configures the MeshLib variant SmileInspector builds against, without building it, to have its config headers.
# Usage:  configure_meshlib_variant
configure_meshlib_variant() {
    if [ "${BUILD_SMILEINSPECTOR_VIEWER}" = "ON" ] || [ "${BUILD_SMILEINSPECTOR_PATIENT_VIEWER}" = "ON" ]; then
        BUILD_ONLY_MESHLIB=1 MESHLIB_FOR_VIEWER=1 MESHLIB_CONFIGURE_ONLY=1 "${SCRIPT_DIR}/build_source.sh"
    else
        BUILD_ONLY_MESHLIB=1 MESHLIB_CONFIGURE_ONLY=1 "${SCRIPT_DIR}/build_source.sh"
    fi
}

# Returns 0 if MeshLib prebuilt artifacts exist at given path, 1 otherwise.
# Usage:  meshlib_prebuilt_exists "${MESHLIB_PREBUILT_DIR}"
meshlib_prebuilt_exists() {
    [ -f "$1/bin/libMRMesh.a" ]
}

# Convert paths to Windows-mixed format for cmake (works around MSYS2 path conversion
# inconsistencies when emcmake/cmake run as Windows binaries).
to_w() {
    if command -v cygpath >/dev/null 2>&1; then
        cygpath -m "$1"
    else
        echo "$1"
    fi
}

TARGET_LIB_DIR_W="$(to_w "${TARGET_LIB_DIR}")"
TARGET_BIN_DIR_W="$(to_w "${TARGET_BIN_DIR}")"

# Build mode-specific CMake args
EXTRA_CMAKE_ARGS=()
if [ "${BUILD_ONLY_MESHLIB}" = "1" ]; then
    EXTRA_CMAKE_ARGS+=("-DBUILD_MESHLIB_ONLY=1")
    if [ "${MESHLIB_FOR_VIEWER:-0}" = "1" ]; then
        EXTRA_CMAKE_ARGS+=("-DMESHLIB_FOR_VIEWER=1")
        echo "MeshLib mode: building VIEWER variant (no voxels)"
    else
        echo "MeshLib mode: building FULL MeshLib (with voxels)"
    fi
else
    # SmileInspector build: detect prebuilt MeshLib for fast import.
    # Viewer/PatientViewer use no-voxels variant; Inspector uses full.
    if [ "${BUILD_SMILEINSPECTOR_VIEWER}" = "ON" ] || [ "${BUILD_SMILEINSPECTOR_PATIENT_VIEWER}" = "ON" ]; then
        MESHLIB_PREBUILT_DIR="${BUILD_DIR}/wasm-meshlib-viewer-${ARCH_SUFFIX}-${THREAD_SUFFIX}/${BUILD_TYPE}"
    else
        MESHLIB_PREBUILT_DIR="${BUILD_DIR}/wasm-meshlib-${ARCH_SUFFIX}-${THREAD_SUFFIX}/${BUILD_TYPE}"
    fi
    if meshlib_prebuilt_exists "${MESHLIB_PREBUILT_DIR}"; then
        MESHLIB_PREBUILT_DIR_W="$(to_w "${MESHLIB_PREBUILT_DIR}")"
        EXTRA_CMAKE_ARGS+=("-DMESHLIB_PREBUILT_DIR=${MESHLIB_PREBUILT_DIR_W}")
        echo "MeshLib: using prebuilt from ${MESHLIB_PREBUILT_DIR}"
        if ! restore_meshlib_config "${MESHLIB_PREBUILT_DIR}"; then
            echo "MeshLib: prebuilt keeps no config headers, configuring its variant for them"
            configure_meshlib_variant
            restore_meshlib_config "${MESHLIB_PREBUILT_DIR}"
        fi
    else
        # ... step-2 ...
        if [ "${BUILD_SMILEINSPECTOR_VIEWER}" = "ON" ] || [ "${BUILD_SMILEINSPECTOR_PATIENT_VIEWER}" = "ON" ]; then
            BUILD_ONLY_MESHLIB=1 MESHLIB_FOR_VIEWER=1 "${SCRIPT_DIR}/build_source.sh"
        else
            BUILD_ONLY_MESHLIB=1 "${SCRIPT_DIR}/build_source.sh"
        fi
        if ! meshlib_prebuilt_exists "${MESHLIB_PREBUILT_DIR}"; then
            echo "[ERROR] Step-2 MeshLib build did not produce expected libraries at:"
            echo "        ${MESHLIB_PREBUILT_DIR}/bin/libMRMesh.a"
            exit 1
        fi
        restore_meshlib_config "${MESHLIB_PREBUILT_DIR}"
        MESHLIB_PREBUILT_DIR_W="$(to_w "${MESHLIB_PREBUILT_DIR}")"
        EXTRA_CMAKE_ARGS+=("-DMESHLIB_PREBUILT_DIR=${MESHLIB_PREBUILT_DIR_W}")
        echo ""
        echo "===================================================================="
        echo "MeshLib step-2 build complete. Continuing with SmileInspector build."
        echo "===================================================================="
        echo ""
    fi
fi

pushd "${PROJECT_ROOT}"

# Build freetype port and locate its artifacts.
source "${SCRIPT_DIR}/emsdk_tools.sh"

if [[ ${MR_EMSCRIPTEN_WASM64} == 1 ]]; then
    EMSCRIPTEN_ARCH_DIR="wasm64-emscripten"
    si_emsdk_run embuilder build freetype --wasm64 || echo "[WARN] embuilder freetype failed, continuing"
else
    EMSCRIPTEN_ARCH_DIR="wasm32-emscripten"
    si_emsdk_run embuilder build freetype || echo "[WARN] embuilder freetype failed, continuing"
fi

EMSCRIPTEN_ROOT="${EMSDK}/upstream/emscripten"
EMSCRIPTEN_SYSROOT="${EMSCRIPTEN_ROOT}/cache/sysroot"

# Auto-detect freetype library name (it can be libfreetype.a or libfreetype-mt.a depending on threading)
FREETYPE_LIB=""
for cand in "${EMSCRIPTEN_SYSROOT}/lib/${EMSCRIPTEN_ARCH_DIR}/libfreetype-mt.a" \
            "${EMSCRIPTEN_SYSROOT}/lib/${EMSCRIPTEN_ARCH_DIR}/libfreetype.a"; do
    if [[ -f "${cand}" ]]; then
        FREETYPE_LIB="${cand}"
        break
    fi
done

if [[ -z "${FREETYPE_LIB}" ]]; then
    echo "[ERROR] freetype library not found in ${EMSCRIPTEN_SYSROOT}/lib/${EMSCRIPTEN_ARCH_DIR}/"
    ls "${EMSCRIPTEN_SYSROOT}/lib/${EMSCRIPTEN_ARCH_DIR}/" | grep -i freetype || echo "  (no freetype files)"
    exit 1
fi

FREETYPE_INC="${EMSCRIPTEN_SYSROOT}/include/freetype2"
if [[ ! -d "${FREETYPE_INC}" ]]; then
    # fallback: maybe headers placed without freetype2 subdir
    FREETYPE_INC="${EMSCRIPTEN_SYSROOT}/include"
fi

FREETYPE_LIB_W="$(to_w "${FREETYPE_LIB}")"
FREETYPE_INC_W="$(to_w "${FREETYPE_INC}")"

echo "Using Freetype: ${FREETYPE_LIB_W}"
echo "Freetype include: ${FREETYPE_INC_W}"

# MeshLib runs `emcc -v` itself unless given the version, and CMake on Windows picks extensionless emcc script it cannot run
EMSCRIPTEN_VERSION="$(si_emsdk_run emcc -v 2>&1 | sed -n 's/^emcc (.*) \([0-9.]*\) .*/\1/p' | head -n 1)"
if [[ -n "${EMSCRIPTEN_VERSION}" ]]; then
    echo "Emscripten version: ${EMSCRIPTEN_VERSION}"
    EXTRA_CMAKE_ARGS+=("-DEMSCRIPTEN_VERSION=${EMSCRIPTEN_VERSION}")
fi

si_emsdk_run emcmake cmake \
    -S . \
    -B "${TARGET_BIN_DIR_W}" \
    -G Ninja \
    -DMR_EMSCRIPTEN=1 \
    -DCMAKE_BUILD_TYPE=${BUILD_TYPE} \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DBUILD_TESTING=OFF \
    -DMR_EMSCRIPTEN_WASM64=${MR_EMSCRIPTEN_WASM64} \
    -DMR_EMSCRIPTEN_SINGLETHREAD=${MR_EMSCRIPTEN_SINGLETHREAD} \
    -DCMAKE_VERBOSE_MAKEFILE:BOOL=${CMAKE_VERBOSE_BUILD} \
    -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=BOTH \
    -DCMAKE_FIND_ROOT_PATH="${TARGET_LIB_DIR_W}" \
    -DCMAKE_PREFIX_PATH="${TARGET_LIB_DIR_W}" \
    -DCMAKE_THREAD_LIBS_INIT=-lpthread \
    -DCMAKE_HAVE_THREADS_LIBRARY=1 \
    -DCMAKE_USE_WIN32_THREADS_INIT=0 \
    -DCMAKE_USE_PTHREADS_INIT=1 \
    -DTHREADS_PREFER_PTHREAD_FLAG=ON \
    -DBUILD_SMILEINSPECTOR=${BUILD_SMILEINSPECTOR} \
    -DBUILD_SMILEINSPECTOR_VIEWER=${BUILD_SMILEINSPECTOR_VIEWER} \
    -DBUILD_SMILEINSPECTOR_PATIENT_VIEWER=${BUILD_SMILEINSPECTOR_PATIENT_VIEWER} \
    -DFreetype_LIBRARY="${FREETYPE_LIB_W}" \
    -DFreetype_INCLUDE_DIR="${FREETYPE_INC_W}" \
    -DMESHLIB_BUILT_LIBRARIES="${TARGET_LIB_DIR_W}" \
    "${EXTRA_CMAKE_ARGS[@]}"

popd

if [ "${BUILD_ONLY_MESHLIB}" = "1" ] && [ "${MESHLIB_CONFIGURE_ONLY:-0}" = "1" ]; then
    save_meshlib_config "${TARGET_BIN_DIR}"
    printf "MeshLib configured only.\n\n"
    exit 0
fi

pushd "${TARGET_BIN_DIR}"

si_emsdk_run emmake ninja -j "$(nproc)" ${NINJA_VERBOSE}

popd

if [ "${BUILD_ONLY_MESHLIB}" = "1" ]; then
    save_meshlib_config "${TARGET_BIN_DIR}"
fi

printf "Build is done.\n\n"

