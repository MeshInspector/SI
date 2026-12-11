#!/bin/bash
set -e

# Defaults
WASM64=1
SINGLETHREAD=0
REBUILD_ALL=0
PROJECT="SmileInspector"

usage() {
    cat <<EOF
Usage: $0 [options]

Build configuration:
  -wasm32                     Build for wasm32 (default: wasm64)
  -wasm64                     Build for wasm64
  -singlethread               Single-threaded build
  -multithread                Multi-threaded build (default)

Project options:
  -rebuild-all                Run build_wasm_thirdparty.sh before source build
  -project <name>             Project: SmileInspector (default), SmileInspectorViewer, SmilePatientViewer

  -h, --help                  Show this help

Environment:
  EMSDK                       Path to emsdk (default: \$HOME/emsdk or /opt/emsdk)
EOF
    exit 0
}

# Parse arguments
while [[ $# -gt 0 ]]; do
    case "$1" in
        -wasm32)                 WASM64=0; shift ;;
        -wasm64)                 WASM64=1; shift ;;
        -singlethread)           SINGLETHREAD=1; shift ;;
        -multithread)            SINGLETHREAD=0; shift ;;
        -rebuild-all)            REBUILD_ALL=1; shift ;;
        -project)
            PROJECT="$2"
            shift 2
            ;;
        -h|--help)               usage ;;
        *)
            echo "[ERROR] Unknown argument: $1"
            usage
            ;;
    esac
done

# Validate project name
case "$PROJECT" in
    SmileInspector|SmileInspectorViewer|SmilePatientViewer) ;;
    *)
        echo "[ERROR] Invalid -project: $PROJECT"
        echo "        Must be one of: SmileInspector, SmileInspectorViewer, SmilePatientViewer"
        exit 1
        ;;
esac

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR/.."

# Set up emsdk + cmake/ninja toolchain (cross-platform)
source "${SCRIPT_DIR}/_setup_emscripten_env.sh"

# Export build configuration
export EMSCRIPTEN_WASM64=$([ "$WASM64" = "1" ] && echo "ON" || echo "OFF")
export EMSCRIPTEN_SINGLETHREAD=$([ "$SINGLETHREAD" = "1" ] && echo "ON" || echo "OFF")

# Build args array to forward to build_wasm_thirdparty.sh
WASM_ARGS=()
[ "$WASM64" = "1" ]       && WASM_ARGS+=(-wasm64)       || WASM_ARGS+=(-wasm32)
[ "$SINGLETHREAD" = "1" ] && WASM_ARGS+=(-singlethread) || WASM_ARGS+=(-multithread)

# Translate flags into positional args expected by build_source.sh:
#   $1: unused (empty placeholder)
#   $2: project name ("SmileInspector" -> empty, others -> as-is)
BS_ARG2=""
[ "$PROJECT" != "SmileInspector" ] && BS_ARG2="$PROJECT"

echo "=== Build configuration ==="
echo "  Platform:     $([ "$IS_MSYS" = "1" ] && echo "MSYS2 (Windows)" || echo "Linux/WSL")"
echo "  Target:       wasm$([ "$WASM64" = "1" ] && echo "64" || echo "32")"
echo "  Threading:    $([ "$SINGLETHREAD" = "1" ] && echo "single" || echo "multi")"
echo "  Project:      $PROJECT"
echo "  Rebuild all:  $([ "$REBUILD_ALL" = "1" ] && echo "yes" || echo "no")"
echo "  EMSDK:        $EMSDK"
echo "  cmake:        $(which cmake)"
echo "  ninja:        $(which ninja)"
echo "==========================="

# Run thirdparty build only when requested (rebuild_all):
if [ "$REBUILD_ALL" = "1" ]; then
    ./scripts/build_wasm_thirdparty.sh "${WASM_ARGS[@]}"
fi

# Run source build with positional args:
./scripts/build_source.sh "" "$BS_ARG2"