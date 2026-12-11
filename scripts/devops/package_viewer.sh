#!/bin/bash
#
# Package one variant of the SmileInspector Viewer WASM build into a release
# archive. The same built bin dir can be packaged multiple times with different
# INDEX_HTML/BOOTSTRAP_HTML to produce the plain and embedded archives without
# rebuilding wasm.
#
# Required env vars:
#   BUILD_BIN_DIR   - dir with built wasm (e.g. ./build/WebViewer/bin)
#   SCRIPTS_DIR     - repo scripts/ dir (for add_versioning_to_wasm_files_for_caching.py)
#   INDEX_HTML      - which index_*.html is renamed to index.html in the archive
#   BOOTSTRAP_HTML  - which bootstrap_*.html is renamed to root-index.html
#   OUT_DIR         - staging dir for archive contents (created fresh)
#   ARCHIVE_NAME    - output archive basename, e.g. SmileInspectorViewerWasmEmbed_Embed_v1.2.3
#                     ("${ARCHIVE_NAME}.zip" is produced in cwd)
#   APP_VERSION     - app version string (leading "v" stripped before version.js sed)

set -euo pipefail

: "${BUILD_BIN_DIR:?required}"
: "${SCRIPTS_DIR:?required}"
: "${INDEX_HTML:?required}"
: "${BOOTSTRAP_HTML:?required}"
: "${OUT_DIR:?required}"
: "${ARCHIVE_NAME:?required}"
: "${APP_VERSION:?required}"

rm -rf "${OUT_DIR}"
mkdir -p "${OUT_DIR}"

cp "${BUILD_BIN_DIR}"/*.js   "${OUT_DIR}/"
cp "${BUILD_BIN_DIR}"/*.data "${OUT_DIR}/"
cp "${BUILD_BIN_DIR}"/*.wasm "${OUT_DIR}/"
cp "${BUILD_BIN_DIR}"/*.svg  "${OUT_DIR}/"
cp "${BUILD_BIN_DIR}"/*.css  "${OUT_DIR}/"
cp "${BUILD_BIN_DIR}"/*.ico  "${OUT_DIR}/"
cp "${BUILD_BIN_DIR}/local_server.py" "${OUT_DIR}/"

cp "${BUILD_BIN_DIR}/${INDEX_HTML}"     "${OUT_DIR}/index.html"
cp "${BUILD_BIN_DIR}/${BOOTSTRAP_HTML}" "${OUT_DIR}/root-index.html"

python3 "${SCRIPTS_DIR}/add_versioning_to_wasm_files_for_caching.py" "./${OUT_DIR}"

version="${APP_VERSION#v}"
sed -i "s/undefined/${version}/" "${OUT_DIR}/version.js"

# Release archive: tar payload with .zip extension (aws-viewer-deployment.yml
# untars it on the deploy side; preserve that contract).
tar -cvf "${ARCHIVE_NAME}.zip" "./${OUT_DIR}"
