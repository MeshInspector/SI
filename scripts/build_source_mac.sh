#!/bin/bash

rm -rf build

# Two Homebrews can live on one mac - the arm64 one and an Intel one under /usr/local - and MeshLib asks
# `brew --prefix` itself, so say out loud which one answers here before anything resolves against it.
echo "brew: $(command -v brew) prefix: $(brew --prefix) openvdb: $(brew --prefix openvdb) openssl: $(brew --prefix openssl@3)"

# Pin FindPython to native (arm64) Homebrew python@3.12: MeshLib builds prebuilt pybind shim
# against 3.12 on mac (its thirdparty/CMakeLists.txt), and MRPython fails on version mismatch.
PYTHON_VERSION="3.12"
PYTHON_PREFIX="$(brew --prefix python@${PYTHON_VERSION})/Frameworks/Python.framework/Versions/${PYTHON_VERSION}"
if [ ! -x "${PYTHON_PREFIX}/bin/python${PYTHON_VERSION}" ] ; then
  echo "ERROR: python@${PYTHON_VERSION} not found under ${PYTHON_PREFIX}." >&2
  exit 1
fi

# Resolve Boost inside its own keg: $(brew --prefix)/include is a link farm that can keep
# headers of an earlier keg, and mixing those with the current libraries breaks the link.
# OpenVDB_ROOT names the keg for the same reason, and the root CMakeLists turns it into a plain -I:
# /usr/local keeps an openvdb of its own, and an -isystem copy of the current one loses to it.
# OPENSSL_ROOT_DIR too: FindOpenSSL takes the x86_64 one in /usr/local first, and arm64 cannot link it.
cmake -B build -DMESHLIB_BUILT_LIBRARIES=thirdparty/MeshLib -DCMAKE_PREFIX_PATH="$PWD/thirdparty/MeshLib" \
      -DBoost_ROOT="$(brew --prefix boost)" \
      -DOpenVDB_ROOT="$(brew --prefix openvdb)" \
      -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)" \
      -DPython_FIND_FRAMEWORK=LAST -DPython_ROOT_DIR="${PYTHON_PREFIX}" \
      -DPython_EXECUTABLE="${PYTHON_PREFIX}/bin/python${PYTHON_VERSION}" \
      -DPython_LIBRARY="${PYTHON_PREFIX}/lib/libpython${PYTHON_VERSION}.dylib" \
      -DPython_INCLUDE_DIR="${PYTHON_PREFIX}/include/python${PYTHON_VERSION}" \
      -DCMAKE_THREAD_LIBS_INIT=-lpthread -DCMAKE_HAVE_THREADS_LIBRARY=1 -DCMAKE_USE_WIN32_THREADS_INIT=0 -DCMAKE_USE_PTHREADS_INIT=1 -DTHREADS_PREFER_PTHREAD_FLAG=ON \
      -DCMAKE_BUILD_TYPE=Release -DBUILD_SMILEINSPECTOR=ON -DBUILD_SMILEINSPECTOR_VIEWER=OFF

cmake --build build -j$(sysctl -n hw.ncpu)
