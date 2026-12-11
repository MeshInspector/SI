#!/bin/bash
# Runtime dependencies for Ubuntu 24.04, for a host that runs both binaries - the application (SmileInspector)
# and the console (SmileInspectorConsole). Application-private .so (libMR*, glad, cpr, z-ng, plugins) ship next
# to the executable in bin/ and are NOT installed here.
#
# The packages are in three scripts, so that an image takes only what its binary needs:
#   install_runtime_core.sh   - compute and IO, every binary
#   install_runtime_viewer.sh - what MRViewer needs at load time; the console links it today
#   install_runtime_gui.sh    - GL and python, the application only
# linux/docker/Dockerfile builds the console image from the first two and the full image from all three.

set -e
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
"${here}/install_runtime_core.sh"
"${here}/install_runtime_viewer.sh"
"${here}/install_runtime_gui.sh"

echo ""
echo "=== Runtime dependencies installed ==="
echo "Verify:  ldd SmileInspector SmileInspectorConsole *.so | grep 'not found'  (should be empty)"
