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

echo "=== Installing build-time dependencies for Ubuntu 24.04 ==="

# Compiler and build tools.
# NOTE: both gcc-13 and clang-17 are required:
#   - clang-17 (below) is the actual compiler for MeshLib and SmileInspector;
#   - gcc-13/g++-13 provide libstdc++, which clang links against on Linux.
sudo apt-get install -y \
    build-essential \
    cmake \
    ninja-build \
    git \
    pkg-config \
    python3 \
    python3-dev \
    gcc-13 \
    g++-13

# MeshLib thirdparty deps (headers + libs)
sudo apt-get install -y \
    libtbb-dev \
    libboost-all-dev \
    libblosc-dev \
    libssl-dev \
    libcurl4-openssl-dev \
    libtinyxml2-dev \
    libxcb1-dev \
    nlohmann-json3-dev

# MeshLib deps including fmt 9, spdlog 1.12, tl-expected from apt.
# These match MeshLib's required versions on Ubuntu 24.04
# (see thirdparty/MeshLib/requirements/ubuntu.txt)
sudo apt-get install -y \
    libdraco-dev \
    libeigen3-dev \
    libjsoncpp-dev \
    libzip-dev \
    libtiff-dev \
    libpng-dev \
    libfmt-dev \
    libspdlog-dev \
    libexpected-dev

# No OpenCASCADE: build_source_ubuntu.sh configures MeshLib with MRIOEXTRAS_NO_STEP=ON,
# so find_package(OpenCASCADE) never runs.

# Other MeshLib deps
sudo apt-get install -y \
    libgdcm-dev \
    libglfw3-dev \
    libhidapi-dev \
    libgtk-3-dev \
    libturbojpeg0-dev \
    libhpdf-dev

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


# --- Missing MeshLib deps (present in MeshLib/requirements/ubuntu.txt) ---
sudo apt-get install -y \
    libfreetype-dev \
    libzstd-dev \
    python3-venv \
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