#!/bin/bash
# Runtime dependencies for Ubuntu 24.04: the compute and IO libraries every SmileInspector binary needs - the
# console (SmileInspectorConsole) and the application (SmileInspector) alike. Application-private .so (libMR*,
# glad, cpr, z-ng, plugins) ship next to the executable in bin/ and are NOT installed here.
#
# The rest is in two more scripts:
#   install_runtime_viewer.sh - what MRViewer needs at LOAD time (GTK, X11, glfw...); only the application links it
#   install_runtime_gui.sh    - what only the application needs (GL)
# install_runtime.sh runs all three, for a host that runs both binaries.

set -e
echo "=== Installing runtime dependencies: core (Ubuntu 24.04) ==="

# Use sudo only when not already root — lets this run unchanged on a dev host (with sudo) and
# inside a container image (which runs as root and has no sudo).
if [ "$(id -u)" -eq 0 ]; then
    sudo() { "$@"; }
fi
# Refresh package lists (a fresh container image ships none).
sudo apt-get update
# Without Recommends: only what the binaries load - no Vulkan drivers, icon themes or systemd in an image.

# Core compute / IO
sudo apt-get install -y --no-install-recommends \
    libtbb12 libblosc1 libssl3t64 libcurl4t64 libtinyxml2-10 \
    libjsoncpp25 libzip4t64 libtiff6 libpng16-16t64 libzstd1 \
    liblz4-1 libbz2-1.0 liblzma5 libsnappy1v5 libdeflate0 libfreetype6 \
    libdraco8

# Logging / formatting (MeshLib links these from apt on Ubuntu; not shipped in bin/)
sudo apt-get install -y --no-install-recommends \
    libfmt9 libspdlog1.12

# Boost runtime (thread, atomic, chrono and locale come with MRViewer: install_runtime_viewer.sh); system and
# filesystem are loaded by no binary
sudo apt-get install -y --no-install-recommends \
    libboost-iostreams1.83.0

# No OpenCASCADE runtime: nothing links it once MeshLib is built with MRIOEXTRAS_NO_STEP=ON.
# No libharu either: MeshLib is built with MRIOEXTRAS_NO_PDF=ON, and the PDF report of SI is the Windows build's.

# DICOM / image codecs
sudo apt-get install -y --no-install-recommends \
    libgdcm3.0t64 libturbojpeg libopenjp2-7 libwebp7 libcharls2 \
    liblerc4 libjbig0 libsharpyuv0 libjpeg-turbo8

# Transitive of curl / ssl (usually pulled in, explicit for slim images); ca-certificates is only a Recommends of curl
sudo apt-get install -y --no-install-recommends \
    ca-certificates libbrotli1 libnghttp2-14 libpsl5 libssh-4 librtmp1 libsasl2-2 \
    libldap2 libgssapi-krb5-2 libgnutls30 libexpat1

echo ""
echo "=== Runtime dependencies installed: core ==="
