#!/bin/bash
# Build-time dependencies for Ubuntu 24.04.
# Run this on a development or CI machine before building the project.
# Requires sudo.
#
# Usage:
#   1. ./install_buildtime.sh         (apt -dev packages including fmt/spdlog/expected)
#   2. ./install_prerequisites.sh     (MeshLib thirdparties: cpr, glad, gtest, E57Format, ...)
#   3. ./build_source_ubuntu.sh      (build MeshLib + SmileInspector with clang-17)
#
# For runtime on user machines (no build needed):
#   ./install_runtime.sh

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

echo "=== Installing build-time dependencies for Ubuntu 24.04 ==="

# A fresh system, or one whose package lists are old, has no lists to install from, or lists naming versions the
# mirrors no longer hold: apt-get install then fails with "Unable to fetch some archives".
sudo apt-get update

# Everything MeshLib's own apt check demands, read from its list so the two never drift apart.
# install_prerequisites.sh runs MeshLib's build_thirdparty.sh, which first runs install_apt_requirements.sh:
# that installs whatever of requirements/ubuntu.txt is missing with sudo, and outside a container sudo asks
# for a password the build cannot give. With the whole list here, it finds every package present and goes on.
# Not all of it is used by SI: OpenCASCADE (libocct-data-exchange-dev, occt-misc) is not, since
# build_source_ubuntu.sh configures MeshLib with MRIOEXTRAS_NO_STEP=ON, and neither is libgtest-dev, which MeshLib
# takes for its tests: those are off (BUILD_TESTING=OFF), and SI builds with MRMESH_NO_GTEST and links no gtest.
# They are installed only so that the check passes.
# The lists below hold only what MeshLib's does not.
sudo apt-get install -y $(tr -d '\r' < "${SCRIPT_DIR}/../thirdparty/MeshLib/requirements/ubuntu.txt")

# Compiler and build tools.
# NOTE: both gcc-13 and clang-17 are required:
#   - clang-17 (below) is the actual compiler for MeshLib and SmileInspector;
#   - gcc-13/g++-13 provide libstdc++, which clang links against on Linux.
sudo apt-get install -y \
    ninja-build \
    git \
    gcc-13 \
    g++-13

# MeshLib thirdparty deps (headers + libs)
sudo apt-get install -y \
    libxcb1-dev \
    nlohmann-json3-dev \
    libpng-dev

# X11/Wayland for GLFW
sudo apt-get install -y \
    libx11-dev \
    libxrandr-dev \
    libxinerama-dev \
    libxcursor-dev \
    libxi-dev \
    libxxf86vm-dev \
    libxkbcommon-dev \
    libwayland-dev

# msgfmt: the translations are compiled at build time, and the build fails without it.
sudo apt-get install -y \
    gettext

# --- Linux desktop SI toolchain ---
# Both MeshLib and SmileInspector are compiled with clang-17 on Linux:
# the MLHelpers reflection code does not build under gcc.
# patchelf sets RUNPATH=$ORIGIN on the produced .so/executable.
sudo apt-get install -y \
    clang-17 \
    lld-17 \
    patchelf

echo "=== Build-time dependencies installed ==="
echo ""
echo "NEXT STEPS:"
echo "  1. Run install_prerequisites.sh to build MeshLib thirdparties."
echo "  2. Run build_source_ubuntu.sh to build MeshLib and SmileInspector."
