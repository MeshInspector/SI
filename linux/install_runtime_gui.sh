#!/bin/bash
# Runtime dependencies for Ubuntu 24.04 that only the application (SmileInspector) needs, never the console.
# Run after install_runtime_core.sh and install_runtime_viewer.sh.
#
# - OpenGL: no .so names it in NEEDED - glad opens libGL.so.1 by dlopen when GL is set up, which the
#   application does under xvfb and the console never does.
# No python: only MeshLib's embedded interpreter (libMREmbeddedPython.so) names libpython, and SI loads it nowhere -
# build_source_ubuntu.sh leaves it out of bin/.

set -e
echo "=== Installing runtime dependencies: application only (Ubuntu 24.04) ==="

if [ "$(id -u)" -eq 0 ]; then
    sudo() { "$@"; }
fi
sudo apt-get update
# Without Recommends: only what the binaries load - no Vulkan drivers, icon themes or systemd in an image.

# OpenGL
sudo apt-get install -y --no-install-recommends \
    libgl1 libglx0 libopengl0 libegl1 libglvnd0

echo ""
echo "=== Runtime dependencies installed: application only ==="
