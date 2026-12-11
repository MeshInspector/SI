Welcome to Smile Inspector!

## Build for MacOS
### Download sources from GitHub
```sh
$ git clone --recurse-submodules https://github.com/MeshInspector/SmileInspector.git
```
### Install Brew
Install Brew package manager. Refer to [official page](https://brew.sh/)
After installing, add path to it at PATH system variable:
```sh
$ export PATH="/opt/homebrew/bin:$PATH"
```

### Install required system libraries:
```sh
$ brew install cmake tl-expected nlohmann-json catch2
```

### Build MeshLib thirdparties
Go to the SmileInspector repository folder and execute
```sh
$ cd thirdparty/MeshLib
$ scripts/install_brew_requirements.sh
$ scripts/build_thirdparty.sh
$ cd ../..
$ rm -rf build
```

### Build SmileInspector software
Optional step, if you want to build versioned bundle:
```sh
$ python3 ./scripts/update_application_version.py 0.0.3.109
```

Than, configure and build solution from sources:
```sh
$ cmake -B build -DMESHLIB_BUILT_LIBRARIES=thirdparty/MeshLib -DCMAKE_PREFIX_PATH="$PWD/thirdparty/MeshLib" \
    -DCMAKE_THREAD_LIBS_INIT=-lpthread -DCMAKE_HAVE_THREADS_LIBRARY=1 -DCMAKE_USE_WIN32_THREADS_INIT=0 -DCMAKE_USE_PTHREADS_INIT=1 -DTHREADS_PREFER_PTHREAD_FLAG=ON \
    -DCMAKE_BUILD_TYPE=Release
$ cmake --build build -j$(sysctl -n hw.ncpu)
```

That's all. You can use any IDE or editor (Visual Studio Code, for example) to modify sources and CMakeLists. Use terminal command above to rebuild binaries after changes.

In case if you want to create APP bundle, use following command after build:
```sh
$ sh ./scripts/distribution_apple.sh 
```


