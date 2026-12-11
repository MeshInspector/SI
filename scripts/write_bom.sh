#!/bin/bash
set -e

# Writes down what this build was made from: the sources by commit, the toolchain by version, and every
# package the machine offered. Run from the repository root, after the build and before packaging.
#
#   APP_VERSION=1.16.0.42 ./scripts/write_bom.sh bom.txt
#
# The result is attached to the GitHub release and is not shipped to users: the package list would tell
# anyone holding a bundle which third-party versions - and which published CVEs - are inside it.

OUT="${1:-bom.txt}"

{
  echo "application: ${APP_VERSION:-unknown}"
  echo "built:       $(date -u '+%Y-%m-%d %H:%M:%S UTC')"
  echo "host:        $(uname -sm)"
  echo

  # --short=6 is a minimum: git lengthens it by itself once six characters stop being unique.
  echo "SmileInspector: $(git rev-parse --short=6 HEAD 2>/dev/null || echo unknown)"
  echo "MeshLib:        $(git -C thirdparty/MeshLib rev-parse --short=6 HEAD 2>/dev/null || echo unknown)"
  echo

  echo "compiler: $(c++ --version 2>/dev/null | head -1)"
  echo "cmake:    $(cmake --version 2>/dev/null | head -1)"

  # macOS takes its libraries from Homebrew, which pins nothing: this list is the only record of the
  # versions a build actually used. On the other platforms the versions are pinned in the repository -
  # the vcpkg baseline, the submodule of OpenVDB - so there is nothing to discover here.
  #
  # The linked version, not `brew list --versions`: the Cellar keeps every version ever installed, and
  # the one the build sees is whichever opt/<formula> points at - six copies of openexr, one of them used.
  if command -v brew > /dev/null 2>&1 ; then
    BREW_PREFIX="$(brew --prefix)"
    echo
    echo "--- brew linked packages (${BREW_PREFIX}) ---"
    for LINK in "${BREW_PREFIX}"/opt/* ; do
      [ -L "${LINK}" ] || continue
      TARGET="$(readlink "${LINK}")"
      # opt/ also holds the aliases, pointing at a keg of another name: boost@1.88 -> Cellar/boost/1.92.0.
      # A formula of its own names its own keg, versioned ones (llvm@14) included.
      [ "$(basename "$(dirname "${TARGET}")")" = "${LINK##*/}" ] || continue
      printf '%s %s\n' "${LINK##*/}" "$(basename "${TARGET}")"
    done
  fi
} > "${OUT}"

echo "wrote ${OUT}:"
cat "${OUT}"
