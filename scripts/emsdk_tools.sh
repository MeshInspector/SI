#!/bin/bash
# Runs emscripten tools (embuilder, emcmake, emmake, ...) from the emsdk pointed to by EMSDK.
# Source this file (do not execute it), then call: si_emsdk_run <tool> [args...]
#
# Why not just call the tool by name:
#   - it is on PATH only after `source emsdk_env.sh`, which is easy to forget;
#   - emsdk ships the extensionless wrapper only for some tools and platforms;
#   - on windows a POSIX python makes emscripten look for extensionless emar/emranlib,
#     which that emsdk does not have, so emsdk's own python has to run the tool.

EMSCRIPTEN_ROOT="${EMSCRIPTEN_ROOT:-${EMSDK}/upstream/emscripten}"

# emscripten writes port .pc files without creating their directory first,
# so building a port into a fresh cache fails unless it exists
mkdir -p "${EMSCRIPTEN_ROOT}/cache/sysroot/lib/pkgconfig" 2>/dev/null || true

si_emsdk_run()
{
    local tool="$1"
    shift

    if [[ ${OSTYPE} == msys* || ${OSTYPE} == cygwin* ]] && [[ -n "${EMSDK_PYTHON:-}" ]]; then
        "${EMSDK_PYTHON}" "$(cygpath -w "${EMSCRIPTEN_ROOT}/${tool}.py")" "$@"
        return $?
    fi

    local exe="${EMSCRIPTEN_ROOT}/${tool}"
    [[ -x "${exe}" ]] || exe="${EMSCRIPTEN_ROOT}/${tool}.py"
    if command -v cygpath >/dev/null 2>&1; then
        exe="$(cygpath -u "${exe}")"
    fi
    if [[ ! -x "${exe}" ]]; then
        echo "[ERROR] ${tool} not found under ${EMSCRIPTEN_ROOT}"
        echo "[ERROR] check that EMSDK points to an emsdk with an activated version (EMSDK='${EMSDK}')"
        return 127
    fi

    "${exe}" "$@"
}
