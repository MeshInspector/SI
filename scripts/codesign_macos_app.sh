#!/bin/bash

RAW_VERSION="${1:-v1.0.0.0}"
APP_VERSION="${RAW_VERSION#v}"  # Strip the leading 'v'

echo "raw version: ${RAW_VERSION}"
echo "app version: ${APP_VERSION}"


APP_PATH="SmileInspector.app"
ENTITLEMENTS_PATH="./deployment/macos_smileinspector/entitlements.plist"

# Before the signature, which seals Info.plist. With the version left empty LaunchServices takes an install over an
# earlier copy for the same application and keeps its old record - the scheme of the links included
echo "Writing the version into Info.plist"
plutil -replace CFBundleVersion -string "${APP_VERSION}" "${APP_PATH}/Contents/Info.plist"
plutil -replace CFBundleShortVersionString -string "$(echo "${APP_VERSION}" | cut -d. -f1-3)" "${APP_PATH}/Contents/Info.plist"

DEVELOPER_ID_APPLICATION="Developer ID Application: AMV Consulting LLC (3KYM6LJYCG)"
DEVELOPER_ID_INSTALLER="Developer ID Installer: AMV Consulting LLC (3KYM6LJYCG)"

sign_file() {
    local file="$1"
    echo "Code signing file: ${file}"
    codesign --force --verify --verbose --timestamp --options runtime --deep --sign "${DEVELOPER_ID_APPLICATION}" --entitlements "${ENTITLEMENTS_PATH}" "${file}"
}

# Deep signing nested frameworks, plugins, .dylib and .so files
find "${APP_PATH}/Contents/python" \( -name "*" \) -type f | while read -r FILE
do
    sign_file "${FILE}"
done
find "${APP_PATH}/Contents/Frameworks" \( -name "*" \) -type f | while read -r FILE
do
    sign_file "${FILE}"
done
find "${APP_PATH}/Contents/libs" \( -name "*" \) -type f | while read -r FILE
do
    sign_file "${FILE}"
done
find "${APP_PATH}/Contents/MacOS" \( -name "*" \) -type f | while read -r FILE
do
    sign_file "${FILE}"
done

sign_file "${APP_PATH}"

echo "Verifying code signature"
codesign --verify --deep --strict --verbose=2 "${APP_PATH}"

echo "Displaying code signing information"
codesign -dvv --verbose=4 "${APP_PATH}"
# echo "Displaying code signing information (verbose)"
# codesign -vvv --deep --strict ${APP_PATH}

echo "Building package from .app"
# The .app goes into a folder of its own, so that pkgbuild sees the bundle and describes it in a component plist: not
# relocatable - installed into /Applications whatever copy of the same id is found elsewhere - and not version checked -
# installed over any version, older or newer, as before the version was written into Info.plist
PKG_ROOT="./pkgroot"
COMPONENT_PLIST="./SmileInspector-component.plist"
rm -rf "${PKG_ROOT}"
mkdir -p "${PKG_ROOT}"
ditto "${APP_PATH}" "${PKG_ROOT}/${APP_PATH}"
pkgbuild --analyze --root "${PKG_ROOT}" "${COMPONENT_PLIST}"
plutil -replace 0.BundleIsRelocatable -bool NO "${COMPONENT_PLIST}"
plutil -replace 0.BundleIsVersionChecked -bool NO "${COMPONENT_PLIST}"
plutil -p "${COMPONENT_PLIST}"

pkgbuild --root "${PKG_ROOT}" \
         --component-plist "${COMPONENT_PLIST}" \
         --version "${APP_VERSION}" \
         --scripts ./deployment/macos_smileinspector/scripts \
         --install-location /Applications \
         --sign "${DEVELOPER_ID_INSTALLER}" \
         --identifier com.SmileInspector.App \
         SmileInspector.pkg
rm -rf "${PKG_ROOT}" "${COMPONENT_PLIST}"

productbuild \
          --distribution ./deployment/macos_smileinspector/Distribution.xml \
          --package-path ./SmileInspector.pkg \
          --resources ./deployment/macos_smileinspector/Resources \
          --sign "${DEVELOPER_ID_INSTALLER}" \
          SmileInspector_signed.pkg


echo "Verifying code signature"
# if spctl cmd returns "rejected" status, it means that the pkg is needed to be notarized
spctl -a -t install -vvv --context context:primary-signature SmileInspector_signed.pkg || true
