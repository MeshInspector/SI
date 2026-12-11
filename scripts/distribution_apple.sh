#!/bin/bash

set -euxo pipefail

BUILD_ROOT="$(pwd)/build/bin"
APP_BUILD_ROOT="${BUILD_ROOT}/SmileInspector.app"
APPNAME="./SmileInspector.app"

if [ -d "${APPNAME}" ]; then
  rm -rf "./${APPNAME}";
fi

echo "Coping app core..."
cp -r ${APP_BUILD_ROOT} ${APPNAME}

echo "Coping resources to .app"
mkdir ${APPNAME}/Contents/Resources
mkdir ${APPNAME}/Contents/Resources/fonts
mkdir ${APPNAME}/Contents/Frameworks
mkdir ${APPNAME}/Contents/share

cp ${BUILD_ROOT}/*.json ${APPNAME}/Contents/Resources/
cp ${BUILD_ROOT}/*.ttf ${APPNAME}/Contents/Resources/fonts/
cp ${BUILD_ROOT}/*.ttc ${APPNAME}/Contents/Resources/fonts/
# built-in libraries: OraCAD ships its teeth ones, SmileInspector fetches them and has none
if compgen -G "${BUILD_ROOT}/*.zip" > /dev/null; then
  cp ${BUILD_ROOT}/*.zip ${APPNAME}/Contents/Resources/
fi
cp -r ${BUILD_ROOT}/resource ${APPNAME}/Contents/Resources/
cp -r ${BUILD_ROOT}/locale ${APPNAME}/Contents/Resources/
cp -r "$(brew --prefix)"/share/glib-2.0 ${APPNAME}/Contents/share

cp ./scripts/SmileInspector.icns ${APPNAME}/Contents/Resources/

#part two of the embedded python hack
echo "Creating embedded python dir"
PYTHON_VERSION="3.10"
PYTHON="python${PYTHON_VERSION}"
${PYTHON} -m venv ./venv
source ./venv/bin/activate
${PYTHON} -m pip install pyinstaller
if [ -d "./dist" ] ; then
  rm -rf "./dist";
fi
echo > ./python.py
pyinstaller ./python.py --distpath ./dist
# rearrange files to fulfill PYTHONHOME structure
pushd ./dist/python/_internal/
  mkdir -p lib/${PYTHON}/
  if [ -d "lib-dynload" ] ; then # pyinstaller before 6.16
    mv lib-dynload lib/${PYTHON}/
  fi
  if [ -d "python3.10/lib-dynload" ] ; then # pyinstaller 6.16 and later
    mv python3.10/lib-dynload lib/${PYTHON}/
    # or in python3.10 to? check
  fi
  mv base_library.zip lib/${PYTHON//.}.zip
popd
cp -a ./dist/ ${APPNAME}/Contents/
rm ./python.py ./python.spec

# embedded python hack
PYTHON_PATH=$(otool -L ${BUILD_ROOT}/libMREmbeddedPython.dylib | grep 'Python.framework' | cut -d ' ' -f 1 | sed 's/[[:blank:]]//g')
NEW_PYTHON_PATH="@rpath/../python/_internal/Python.framework/Versions/${PYTHON_VERSION}/Python"
echo "Changing libMREmbeddedPython.dylib embedded python path. from $PYTHON_PATH to $NEW_PYTHON_PATH"
install_name_tool -change "$PYTHON_PATH" "$NEW_PYTHON_PATH" ${BUILD_ROOT}/libMREmbeddedPython.dylib
echo "Done"
otool -L ${BUILD_ROOT}/libMREmbeddedPython.dylib

echo "Installing required brew pkgs"
brew install dylibbundler jq

echo "Fixing main libs @rpath"
mkdir ${APPNAME}/Contents/libs
MISSED_LIBS=""
# the ribbon items of MRCommonPlugins (Undo, Redo, viewports) register when it loads: kept beside the executable
# no MRCUDAPlugins because it is not built for mac
for LIB_NAME in ${BUILD_ROOT}/libMRCommonPlugins.dylib ; do
  LIB_NAME="${LIB_NAME##*/}"
  echo "$LIB_NAME"
  cp "${BUILD_ROOT}/${LIB_NAME}" ${APPNAME}/Contents/libs/
  MISSED_LIBS="${MISSED_LIBS} --fix-file ${APPNAME}/Contents/libs/${LIB_NAME}"
done
otool -L ${APPNAME}/Contents/libs/libMRCommonPlugins.dylib

echo "Fixing SmileInspector executable @rpath"
dylibbundler \
    --bundle-deps \
    --create-dir \
    --overwrite-files \
    --fix-file ${APPNAME}/Contents/MacOS/SmileInspector \
    ${MISSED_LIBS} \
    --search-path ${BUILD_ROOT} \
    --search-path ./lib/ \
    --search-path ./thirdparty/MeshLib/lib/ \
    --search-path ./dist/python/ \
    --dest-dir ${APPNAME}/Contents/libs/
deactivate


echo "Fixing duplicate LC_RPATH records"
for LIB in ${APPNAME}/Contents/libs/*.dylib ; do
  ./scripts/fix_duplicate_rpath.sh $LIB
done
./scripts/fix_duplicate_rpath.sh ${APPNAME}/Contents/MacOS/SmileInspector
