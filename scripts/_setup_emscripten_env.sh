#!/bin/bash
# Common environment setup for wasm builds.
# Sources emsdk_env.sh, configures Windows cmake/ninja under MSYS2,
# and verifies that toolchain is usable.
#
# Must be sourced, not executed:
#     source "$(dirname "$0")/_setup_emscripten_env.sh"
#
# Caller controls behavior via:
#     SCRIPT_NAME   (optional) name shown in error messages

SCRIPT_NAME="${SCRIPT_NAME:-$(basename "${BASH_SOURCE[1]:-script}")}"

# Detect environment: MSYS2 vs Linux/WSL
IS_MSYS=0
case "$(uname -s)" in
    MSYS*|MINGW*|CYGWIN*) IS_MSYS=1 ;;
esac

# Toolchain + emsdk activation
if [ "$IS_MSYS" = "1" ]; then
    # EMSDK already set by parent .bat (via emsdk_env.bat)
    if [ -z "${EMSDK:-}" ]; then
        echo "[ERROR] EMSDK is not set"
        echo "        Make sure parent .bat called emsdk_env.bat before invoking this script"
        return 1 2>/dev/null || exit 1
    fi
    # Convert to Unix path if needed for safer use
    if [[ "$EMSDK" == *\\* ]] && command -v cygpath >/dev/null 2>&1; then
        EMSDK="$(cygpath -u "$EMSDK")"
        export EMSDK
    fi
else
    # Linux / WSL: activate emsdk from common locations
    if [ -n "$EMSDK" ] && [ -f "$EMSDK/emsdk_env.sh" ]; then
        source "$EMSDK/emsdk_env.sh"
    elif [ -f "$HOME/emsdk/emsdk_env.sh" ]; then
        source "$HOME/emsdk/emsdk_env.sh"
    elif [ -f "/opt/emsdk/emsdk_env.sh" ]; then
        source "/opt/emsdk/emsdk_env.sh"
    else
        echo "[ERROR] emsdk_env.sh not found"
        echo "        Install emsdk to \$HOME/emsdk or /opt/emsdk"
        return 1 2>/dev/null || exit 1
    fi
fi

# Sanity checks (work on both platforms)
if ! command -v cmake >/dev/null 2>&1; then
    echo "[ERROR] cmake not found in PATH"
    [ "$IS_MSYS" = "0" ] && echo "        Install: sudo apt install cmake"
    return 1 2>/dev/null || exit 1
fi
if ! command -v ninja >/dev/null 2>&1; then
    echo "[ERROR] ninja not found in PATH"
    [ "$IS_MSYS" = "0" ] && echo "        Install: sudo apt install ninja-build"
    return 1 2>/dev/null || exit 1
fi