#!/bin/bash
# Runtime dependencies for Ubuntu 24.04: what MRViewer needs at LOAD time. Its .so names them in NEEDED, so a
# binary linked with it does not start without them, though it may never open a window: the console links
# MRViewer through DataModelUtils today. Once DataModelUtils no longer links MRViewer, the console image drops
# this script. Run after install_runtime_core.sh.
#
# Measured 27.11.2026 on the WSL build: 57 packages, 73 MB installed, the largest ICU (its data alone 30 MB,
# brought by boost_locale) and GTK3.

set -e
echo "=== Installing runtime dependencies: MRViewer load-time (Ubuntu 24.04) ==="

if [ "$(id -u)" -eq 0 ]; then
    sudo() { "$@"; }
fi
sudo apt-get update
# Without Recommends: only what the binaries load - no Vulkan drivers, icon themes or systemd in an image.

# Boost libraries only MRViewer needs
sudo apt-get install -y --no-install-recommends \
    libboost-thread1.83.0 libboost-atomic1.83.0 libboost-chrono1.83.0 \
    libboost-locale1.83.0 libicu74

# USB HID (space mouse)
sudo apt-get install -y --no-install-recommends \
    libhidapi-hidraw0

# GLFW + GTK + GLib + ATK
sudo apt-get install -y --no-install-recommends \
    libglfw3 libgtk-3-0t64 libgdk-pixbuf-2.0-0 libglib2.0-0t64 \
    libatk1.0-0t64 libatk-bridge2.0-0t64 libatspi2.0-0t64 libepoxy0

# Pango / Cairo / fonts / text shaping
sudo apt-get install -y --no-install-recommends \
    libpango-1.0-0 libpangocairo-1.0-0 libpangoft2-1.0-0 \
    libcairo2 libcairo-gobject2 libpixman-1-0 \
    libfontconfig1 libharfbuzz0b libfribidi0 \
    libgraphite2-3 libthai0 libdatrie1

# X11 client + Wayland (glfw backends)
sudo apt-get install -y --no-install-recommends \
    libx11-6 libxau6 libxcb1 libxcb-render0 libxcb-shm0 \
    libxcomposite1 libxcursor1 libxdamage1 libxdmcp6 libxext6 \
    libxfixes3 libxi6 libxinerama1 libxrandr2 libxrender1 libxkbcommon0 \
    libwayland-client0 libwayland-cursor0 libwayland-egl1

# D-Bus / systemd / udev (GTK, the xdg desktop portal of file dialogs)
sudo apt-get install -y --no-install-recommends \
    libdbus-1-3 libsystemd0 libudev1

echo ""
echo "=== Runtime dependencies installed: MRViewer load-time ==="
