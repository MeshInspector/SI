#!/bin/bash
set -e

# Defaults
WASM64=1
SINGLETHREAD=0

usage() {
    cat <<EOF
Usage: $0 [options]

Options:
  -wasm32              Build for wasm32 (default: wasm64)
  -wasm64              Build for wasm64
  -singlethread        Single-threaded build
  -multithread         Multi-threaded build (default)
  -h, --help           Show this help

Environment:
  EMSDK                Path to emsdk (default: \$HOME/emsdk or /opt/emsdk)
EOF
    exit 0
}

# Parse arguments
while [[ $# -gt 0 ]]; do
    case "$1" in
        -wasm32)        WASM64=0; shift ;;
        -wasm64)        WASM64=1; shift ;;
        -singlethread)  SINGLETHREAD=1; shift ;;
        -multithread)   SINGLETHREAD=0; shift ;;
        -h|--help)      usage ;;
        *)
            echo "[ERROR] Unknown argument: $1"
            usage
            ;;
    esac
done

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR/.."

# Set up emsdk + cmake/ninja toolchain (cross-platform)
source "${SCRIPT_DIR}/_setup_emscripten_env.sh"

# Export build configuration in the form expected by build_thirdparty.sh.
export EMSCRIPTEN_WASM64=$([ "$WASM64" = "1" ] && echo "ON" || echo "OFF")
export EMSCRIPTEN_SINGLETHREAD=$([ "$SINGLETHREAD" = "1" ] && echo "ON" || echo "OFF")

echo "=== Build configuration ==="
echo "  Platform:     $([ "$IS_MSYS" = "1" ] && echo "MSYS2 (Windows)" || echo "Linux/WSL")"
echo "  Target:       wasm$([ "$WASM64" = "1" ] && echo "64" || echo "32")"
echo "  Threading:    $([ "$SINGLETHREAD" = "1" ] && echo "single" || echo "multi")"
echo "  Project:      Thirdparties+MeshLib"
echo "  EMSDK:        $EMSDK"
echo "  cmake:        $(which cmake)"
echo "  ninja:        $(which ninja)"
echo "==========================="

./scripts/build_thirdparty.sh