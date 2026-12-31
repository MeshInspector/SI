cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

#if (NOT MR_EMSCRIPTEN)
#  set(CMAKE_MODULE_PATH "${CMAKE_MODULE_PATH};${CMAKE_SOURCE_DIR}/thirdparty/MeshLib/cmake/Modules/")
#endif()
# Need to set new ModulePath to find DefaultOptions.cmake, but later reset it to avoid breaking rest finding process
# [TODO] - investigate why
set (SAVE_CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH})
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/thirdparty/MeshLib/cmake/Modules")
# we format floats through std::format, whose to_chars libc++ marks available from macOS 13.4 only;
# DefaultOptions targets 12.0 since MI v2.5.9.437d, before it left host default
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET AND NOT DEFINED ENV{MACOSX_DEPLOYMENT_TARGET})
  set(CMAKE_OSX_DEPLOYMENT_TARGET "13.4" CACHE STRING "Minimum macOS version")
endif()
# SIMD stays off until measured on CI builds; it used to break on -fms-extensions, which made `__unaligned` a keyword.
# DefaultOptions sets it since MI v2.5.9.437d, before only MeshLib's own root did and we never had it
set(MR_EMSCRIPTEN_WASM2023 OFF)
include(DefaultOptions)
set (CMAKE_MODULE_PATH ${SAVE_CMAKE_MODULE_PATH})

project (SmileInspector CXX C)
add_compile_definitions(MR_PROJECT_NAME=\"SmileInspector\")

set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_SKIP_INSTALL_RULES YES)

# Linux: SI source modules are SHARED libraries; all static thirdparty
# (plutovg, lunasvg, ...) must be built with -fPIC to be linkable
# into them. Enable PIC globally for every target.
if (UNIX AND NOT APPLE AND NOT MR_EMSCRIPTEN)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

option(BUILD_SMILEINSPECTOR "Build the SmileInspector" ON)
option(BUILD_SMILEINSPECTOR_VIEWER "Build the SmileInspector Viewer" OFF)
option(BUILD_SMILEINSPECTOR_PATIENT_VIEWER "Build the SmileInspector Patient Viewer" OFF)
set(SI_EXTERNAL_APPLICATION "" CACHE FILEPATH "CMake file of an application of another repository built on our plugins (OraCAD), included after them; it sets SI_EXTERNAL_APPLICATION_SOURCE_DIR to its source folder and adds its targets from subdirectories of it, which get our PCH")
option(BUILD_SMILEINSPECTOR_CONSOLE "Build SmileInspector console CLI (headless case tooling)" ON)
option(BUILD_MESHLIB_ONLY "Build only MeshLib targets, skip SmileInspector" OFF)
# MESHLIB_PREBUILT_DIR is set via -D from build_source.sh when prebuilt MeshLib is detected

set(MESHLIB_DIR "./thirdparty/MeshLib")
set(MESHLIB_THIRDPARTY_DIR "${MESHLIB_DIR}/thirdparty")
set(MESHLIB_SOURCE_DIR "${MESHLIB_DIR}/source")
set(MR_ROOT "${MESHLIB_BUILT_LIBRARIES}")
set(MR_BIN_DIR "${MR_ROOT}/bin")
set(MR_INCLUDE_DIR "${MR_ROOT}/include/MeshLib")
set(MR_MAIN_LIB_DIR "${MR_ROOT}/lib/MeshLib")
# where MRPython installs pybind shim, as MeshLib's root names it; install rules are skipped, but empty DESTINATION fails configure
set(MR_PY_LIB_DIR "${MR_MAIN_LIB_DIR}/meshlib")
set(MR_RESOURCES_DIR "${MR_ROOT}/etc/MeshLib")
set(MR_FONTS_DIR "${MR_ROOT}/share/fonts")
set(SI_THIRDPARTY_DIR "./thirdparty")
set(WASM_MEMORY_FLAGS "")
# the subset of the above that the compiler also needs, see where it is filled in
set(WASM_MEMORY_COMPILE_FLAGS "")
set(WASM_EXTENDED_LINKAGE_FLAGS "")

# Binary directories for build mastersides — separated by component for clarity
# and to ease future migration of MeshLib into its own build tree.
set(MESHLIB_THIRDPARTY_BIN_DIR "${MESHLIB_BUILT_LIBRARIES}")
if(NOT DEFINED MESHLIB_BIN_DIR)
    set(MESHLIB_BIN_DIR "${CMAKE_BINARY_DIR}/meshlib")
endif()
if(NOT DEFINED SI_THIRDPARTY_BIN_DIR)
    set(SI_THIRDPARTY_BIN_DIR "${CMAKE_BINARY_DIR}/thirdparty-smileinspector")
endif()
if(NOT DEFINED SMILEINSPECTOR_BIN_DIR)
    set(SMILEINSPECTOR_BIN_DIR "${CMAKE_BINARY_DIR}/smileinspector")
endif()

get_filename_component(MESHLIB_SOURCE_DIR "${MESHLIB_SOURCE_DIR}" ABSOLUTE)
get_filename_component(MESHLIB_THIRDPARTY_DIR "${MESHLIB_THIRDPARTY_DIR}" ABSOLUTE)

set(MR_CONFIG_DIR ${MR_MAIN_LIB_DIR})

if (MR_EMSCRIPTEN)
  if(NOT EXISTS "${MESHLIB_THIRDPARTY_BIN_DIR}")
    message(FATAL_ERROR "thirdparty build directory ${MESHLIB_THIRDPARTY_BIN_DIR} not found!")
  endif()
  set(MR_PLATFORM "WASM")
  set(LIBRARY_LINKAGE_MODE STATIC)
  set(MRVIEWER_NO_GTK ON CACHE BOOL "")
else()
  set(LIBRARY_LINKAGE_MODE SHARED)
endif()

set(MR_PCH_USE_EXTRA_HEADERS ON)
set(MR_PCH ON)
set(MESHLIB_BUILD_VOXELS ON)
set(MESHLIB_BUILD_EXTRA_IO_FORMATS ON)
set(MESHLIB_BUILD_SYMBOLMESH ON)
if(MR_EMSCRIPTEN)
  set(MRIOEXTRAS_NO_JPEG ON)
endif()
set(MRIOEXTRAS_NO_E57 ON)
# STEP is unused, and without it MRIOExtras links no OpenCASCADE: dylibbundler then keeps the TK
# libraries out of the .app on its own. The MSBuild build does the same via thirdparty\Directory.Build.props.
set(MRIOEXTRAS_NO_STEP ON)
set(MRMESH_NO_GTEST ON)
# The prebuilt-MeshLib SI build does not run MeshLib's own CMake, so turn the option into an actual
# compile definition — MRMESH's `#ifdef MRMESH_NO_GTEST` stubs out gtest and SI links no gtest.
if(MRMESH_NO_GTEST)
  add_compile_definitions(MRMESH_NO_GTEST=)
endif()

message("thirdparty build directory found: ./lib")

link_directories(${MR_ROOT})
link_directories(${MR_ROOT}/lib)
if (UNIX AND NOT APPLE AND NOT MR_EMSCRIPTEN)
  # MeshLib thirdparty .so (z-ng, cpr, ...) live here; needed for SI link step.
  link_directories(${MESHLIB_BUILT_LIBRARIES}/lib)
endif()

set(PROJECT_SOURCE_DIR ./source)
include_directories(${PROJECT_SOURCE_DIR})
include_directories(${MESHLIB_SOURCE_DIR})
include_directories(${MESHLIB_THIRDPARTY_DIR}/imgui)
if (UNIX AND NOT APPLE AND NOT MR_EMSCRIPTEN)
  # pybind11 includes <Python.h>; make CPython dev headers visible.
  find_package(Python3 REQUIRED COMPONENTS Development)
  include_directories(${Python3_INCLUDE_DIRS})
endif()
include_directories(${SI_THIRDPARTY_DIR}/magic_enum/include)
include_directories(${SI_THIRDPARTY_DIR}/xz/src/liblzma/api)
include_directories(${SI_THIRDPARTY_DIR}/lunasvg/include)
include_directories(${SI_THIRDPARTY_DIR}/inja/include)
include_directories(${MESHLIB_THIRDPARTY_DIR}/nlohmann-json/include)
include_directories(${MR_ROOT}/include)
include_directories(${MR_ROOT}/include/eigen3)
if (UNIX AND NOT APPLE AND NOT MR_EMSCRIPTEN)
  # Eigen is not installed under ${MR_ROOT}/include/eigen3 on Linux;
  # use the headers shipped with the MeshLib submodule instead.
  include_directories(${MESHLIB_THIRDPARTY_DIR}/eigen)
endif()

# Must be down here to give priority to `${MR_ROOT}/include` with a custom Pybind in it.
if (NOT MR_EMSCRIPTEN)
  list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/thirdparty/MeshLib/cmake/Modules")
  include(ConfigureHomebrew)
  set (CMAKE_MODULE_PATH ${SAVE_CMAKE_MODULE_PATH})
endif()

if(APPLE)
  # AppleClang prefers the stale Boost in /usr/local/include over -isystem, so ours must come as -I
  set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON) # so targets of subdirectories (DataModelUtils) reuse these
  find_package(Boost REQUIRED COMPONENTS headers url)
  set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL OFF)
  foreach(SI_BOOST_TARGET Boost::headers Boost::url)
    set_property(TARGET ${SI_BOOST_TARGET} PROPERTY SYSTEM OFF)
  endforeach()
  get_target_property(SI_BOOST_INCLUDE_DIRS Boost::headers INTERFACE_INCLUDE_DIRECTORIES)
  message(STATUS "Boost include dir: ${SI_BOOST_INCLUDE_DIRS}")
  foreach(SI_BOOST_INCLUDE_DIR IN LISTS SI_BOOST_INCLUDE_DIRS)
    add_compile_options("-I${SI_BOOST_INCLUDE_DIR}")
  endforeach()

  # OpenVDB loses the same way, and louder: its inline namespace is the version of the headers, so the
  # 13.0 an Intel Homebrew keeps in /usr/local leaves every symbol of the 13.1 we link against undefined.
  # AppleClang searches /usr/local/include right after the -I of the command line and ahead of every
  # -isystem, which is how CMake hands over the include dirs of an imported target.
  if(NOT OpenVDB_ROOT)
    execute_process(
      COMMAND brew --prefix openvdb
      OUTPUT_VARIABLE OpenVDB_ROOT
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET)
  endif()
  if(NOT EXISTS "${OpenVDB_ROOT}/include/openvdb/version.h")
    message(FATAL_ERROR "No OpenVDB headers under OpenVDB_ROOT=${OpenVDB_ROOT}")
  endif()
  message(STATUS "OpenVDB include dir: ${OpenVDB_ROOT}/include")
  # A dir given as both -I and -isystem is kept as the system one, so the target has to stop asking for
  # -isystem at all; MeshLib's own find_package keeps this target instead of making one of its own. The
  # -I after it is for what includes those headers without linking the target, MeshLib's PCH above all.
  list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/thirdparty/MeshLib/cmake/Modules")
  set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON)
  find_package(OpenVDB REQUIRED)
  set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL OFF)
  set(CMAKE_MODULE_PATH ${SAVE_CMAKE_MODULE_PATH})
  set_property(TARGET OpenVDB::openvdb PROPERTY SYSTEM OFF)
  add_compile_options("-I${OpenVDB_ROOT}/include")
endif()

add_compile_definitions(IMGUI_USER_CONFIG=\"imgui/MRCustomImGuiConfig.h\")
add_compile_definitions(IMGUI_DISABLE_OBSOLETE_FUNCTIONS)

set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -D_DEBUG -DDEBUG")
if(MR_EMSCRIPTEN)
    set(THREADS_PREFER_PTHREAD_FLAG ON)

    if (MR_EMSCRIPTEN_WASM64)
      # MEMORY64 changes the pointer width, so it goes to the compiler as well;
      # the rest are link-time settings and em++ warns about them on every source
      set(WASM_MEMORY_COMPILE_FLAGS "-s MEMORY64=1")
      set(WASM_MEMORY_FLAGS "${WASM_MEMORY_FLAGS} -s MEMORY64=1 -s MAXIMUM_MEMORY=16GB -s WASM_BIGINT -sASYNCIFY_STACK_SIZE=8097152")
    else()
      set(WASM_MEMORY_FLAGS "${WASM_MEMORY_FLAGS} -s MAXIMUM_MEMORY=4GB -sASYNCIFY_STACK_SIZE=1048576")
    endif()

  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=c++20 -Wall -Wno-unknown-pragmas -Wno-sign-compare -fvisibility=hidden -pedantic-errors ${WASM_MEMORY_COMPILE_FLAGS} -DIMGUI_ENABLE_FREETYPE -fexperimental-library")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-limited-postlink-optimizations -s USE_FREETYPE=1 -s USE_BOOST_HEADERS=1 ")
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-limited-postlink-optimizations -s USE_BOOST_HEADERS=1 -s USE_FREETYPE=1 ")

  # -pedantic-errors above turns __COUNTER__ in MeshLib's MR_FINALLY into an error;
  # same guard as MeshLib's cmake/Modules/CompilerOptions.cmake
  if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 22)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-c2y-extensions")
  endif()

  if(NOT MR_EMSCRIPTEN_SINGLETHREAD)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-pthreads-mem-growth -pthread")
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-pthreads-mem-growth -pthread -sUSE_PTHREADS=1 ")
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -pthread -s PTHREAD_POOL_SIZE_STRICT=0 -s PTHREAD_POOL_SIZE=navigator.hardwareConcurrency")
  endif()

  # in the single threaded build too, as MeshLib has it: without asyncify the loop of the viewer is
  # emscripten_set_main_loop, redrawing the whole scene every frame of the browser even when nothing changes
  IF(NOT MR_DISABLE_EMSCRIPTEN_ASYNCIFY)
    # ASYNCIFY_ADD below reads si_wasm_async_func_list.txt at link time; copy it now,
    # before anything is built, independent of BUILD_MESHLIB_ONLY mode.
    file(MAKE_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
    file(COPY "${CMAKE_SOURCE_DIR}/scripts/si_wasm_async_func_list.txt" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")

    # link-time settings only; the define below is the part the compiler needs
    set(CMAKE_EXE_LINKER_FLAGS
        "${CMAKE_EXE_LINKER_FLAGS} -sASYNCIFY -sASYNCIFY_IGNORE_INDIRECT -sASYNCIFY_PROPAGATE_ADD -s ASYNCIFY_ADD=@${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/si_wasm_async_func_list.txt")
    add_compile_definitions(MR_EMSCRIPTEN_ASYNCIFY)
  endif()

  set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -s EXPORTED_RUNTIME_METHODS=[ccall,cwrap,stringToUTF8,lengthBytesUTF8,stringToNewUTF8] ${WASM_MEMORY_FLAGS} -s ALLOW_MEMORY_GROWTH=1 -s LLD_REPORT_UNDEFINED=1 -s USE_WEBGL2=1 -s USE_GLFW=3 -s USE_ZLIB=1 -s FULL_ES3=1 -s USE_LIBPNG=1 -sSTACK_SIZE=1Mb -lwebsocket.js -lidbfs.js")
  # dlmalloc, not mimalloc: with mimalloc wasm memory grew to ~16 GB where 1.5 GB served, and WebGL calls got
  # offsets past heap view (clearBufferfv INVALID_VALUE)
  # TEXTDECODER=1 still emits the fallback decoder; 0 (never use TextDecoder) is
  # no longer supported since emsdk 4.0.19, see its src/settings.js
  set(WASM_EXTENDED_LINKAGE_FLAGS " --preload-file ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets@/  -s TEXTDECODER=1"  CACHE STRING "C++ compiler flags")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -DMR_USE_CMAKE_CONFIGURE_FILE" )

  # Emscripten Debug: enable runtime checks and readable error messages
  set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -D_DEBUG -DDEBUG -sASSERTIONS=2")
  set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG} -sASSERTIONS=2")
  set(CMAKE_EXE_LINKER_FLAGS_DEBUG "${CMAKE_EXE_LINKER_FLAGS_DEBUG} -O0 -sASSERTIONS=2")
  # The names of the functions are a third of a .wasm kept with -g2: they go to <app>.js.symbols beside it
  # instead, where a stack of wasm-function[N] frames is read back from
  set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} --emit-symbol-map")
elseif(UNIX AND NOT APPLE)
  # hold linux-only code to the same warning level and standard conformance as the
  # wasm build, which is the only place these sources are checked otherwise
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -pedantic-errors")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wno-unknown-pragmas -Wno-sign-compare")
  if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 22)
    # required for __COUNTER__ in MeshLib's MR_FINALLY
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-c2y-extensions")
  endif()
endif() # MR_EMSCRIPTEN

set(MESHLIB_NO_MCP ON)
add_compile_definitions(MESHLIB_NO_MCP)

add_compile_definitions(SPDLOG_FMT_EXTERNAL)
add_compile_definitions(SPDLOG_WCHAR_FILENAMES) # hack to make it work with new version of fmt

# Auxillary functions
function (printCmakePathes)
  # set (CMAKE_FIND_USE_CMAKE_SYSTEM_PATH FALSE ) 
  # set (CMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH FALSE ) 
  # set (CMAKE_FIND_USE_CMAKE_ENVIRONMENT_PATH FALSE ) 
  # set (CMAKE_FIND_USE_CMAKE_PATH FALSE ) 
  message(STATUS "CMAKE_SYSTEM_PREFIX_PATH is ${CMAKE_SYSTEM_PREFIX_PATH}")
  message(STATUS "CMAKE_LIBRARY_PATH is ${CMAKE_LIBRARY_PATH}")
  message(STATUS "CMAKE_FRAMEWORK_PATH is ${CMAKE_FRAMEWORK_PATH}")
  message(STATUS "CMAKE_STAGING_PREFIX is ${CMAKE_STAGING_PREFIX}")
  message(STATUS "CMAKE_PREFIX_PATH is ${CMAKE_PREFIX_PATH}")
  message(STATUS "CMAKE_SYSROOT is ${CMAKE_SYSROOT}")
  message(STATUS "CMAKE_FIND_ROOT_PATH is ${CMAKE_FIND_ROOT_PATH}")
endfunction()

function(addMeshLibProject ML_PROJECT_NAME)
    set(_include_dirs "${MESHLIB_SOURCE_DIR}/${ML_PROJECT_NAME}")
    if(EXISTS "${MESHLIB_PREBUILT_DIR}/meshlib/${ML_PROJECT_NAME}")
        list(PREPEND _include_dirs "${MESHLIB_PREBUILT_DIR}/meshlib/${ML_PROJECT_NAME}")
    endif()
    if(DEFINED MESHLIB_PREBUILT_DIR AND EXISTS "${MESHLIB_PREBUILT_DIR}/bin/lib${ML_PROJECT_NAME}.so")
        add_library(${ML_PROJECT_NAME} SHARED IMPORTED)
        set_target_properties(${ML_PROJECT_NAME} PROPERTIES
            IMPORTED_LOCATION "${MESHLIB_PREBUILT_DIR}/bin/lib${ML_PROJECT_NAME}.so"
            INTERFACE_INCLUDE_DIRECTORIES "${_include_dirs}")
    elseif(DEFINED MESHLIB_PREBUILT_DIR AND EXISTS "${MESHLIB_PREBUILT_DIR}/bin/lib${ML_PROJECT_NAME}.a")
        add_library(${ML_PROJECT_NAME} STATIC IMPORTED)
        set_target_properties(${ML_PROJECT_NAME} PROPERTIES
            IMPORTED_LOCATION "${MESHLIB_PREBUILT_DIR}/bin/lib${ML_PROJECT_NAME}.a"
            INTERFACE_INCLUDE_DIRECTORIES "${_include_dirs}")
    else()
        add_subdirectory(${MESHLIB_SOURCE_DIR}/${ML_PROJECT_NAME} ${MESHLIB_BIN_DIR}/${ML_PROJECT_NAME})
    endif()
endfunction()

function(buildXZLibrary)
  set(XZ_THREADS posix CACHE STRING "")
  set(XZ_DOC OFF CACHE BOOL "")
  set(XZ_TOOL_XZDEC OFF CACHE BOOL "")
  set(XZ_TOOL_LZMADEC OFF CACHE BOOL "")
  set(XZ_TOOL_LZMAINFO OFF CACHE BOOL "")
  set(XZ_TOOL_XZ OFF CACHE BOOL "")
  if(NOT MR_EMSCRIPTEN_SINGLETHREAD)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -pthread")
  endif()

  add_subdirectory(${SI_THIRDPARTY_DIR}/xz ${SI_THIRDPARTY_BIN_DIR}/xz)
endfunction()

function(buildLunaLibrary)
  set(PLUTOVG_BUILD_EXAMPLES OFF CACHE BOOL "")
  set(LUNASVG_BUILD_EXAMPLES OFF CACHE BOOL "")
  if(NOT MR_EMSCRIPTEN_SINGLETHREAD)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -pthread")
  endif()

  add_subdirectory(${SI_THIRDPARTY_DIR}/lunasvg ${SI_THIRDPARTY_BIN_DIR}/lunasvg)
endfunction()

message(STATUS "++++++++++++++++++++ Building MeshLib +++++++++++++++++++++++++++")

if (MR_EMSCRIPTEN)
  set(Eigen3_DIR ${MESHLIB_THIRDPARTY_BIN_DIR}/share/eigen3/cmake)
  set(tl-expected_DIR ${MESHLIB_THIRDPARTY_BIN_DIR}/share/cmake/tl-expected)

  set(jsoncpp_DIR ${MESHLIB_THIRDPARTY_BIN_DIR}/lib/cmake/jsoncpp)
  set(JsonCpp_DIR ${MESHLIB_THIRDPARTY_BIN_DIR}/lib/cmake/jsoncpp CACHE STRING "")

  find_package(Eigen3 REQUIRED)
  find_package(fmt REQUIRED)
  find_package(jsoncpp REQUIRED)

  if(NOT TARGET JsonCpp::JsonCpp)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(jsoncpp REQUIRED IMPORTED_TARGET jsoncpp)
    add_library(JsonCpp::JsonCpp ALIAS PkgConfig::jsoncpp)
  endif()

  find_package(spdlog 1.9 REQUIRED)
  find_package(TBB 2020.1 REQUIRED)
  add_compile_definitions(SPDLOG_COMPILED_LIB SPDLOG_SHARED_LIB SPDLOG_FMT_EXTERNAL)
else() # NOT MR_EMSCRIPTEN
  if (APPLE)
    find_package(JsonCpp REQUIRED)
  else()
    find_package(jsoncpp CONFIG REQUIRED)
  endif()
  find_package(PkgConfig REQUIRED)
  find_package(CURL REQUIRED)
  pkg_check_modules(jsoncpp REQUIRED IMPORTED_TARGET jsoncpp)  
  find_package(Python REQUIRED COMPONENTS Interpreter Development)
  find_package(fmt REQUIRED)
  find_package(TBB REQUIRED)
  # One spdlog for the whole process, as in wasm: MeshLib links the compiled spdlog, and our targets linking it by
  # plain name got no defines, so each module built its own registry and our lines never reached the log file
  find_package(spdlog 1.9 REQUIRED)
  add_compile_definitions(SPDLOG_COMPILED_LIB SPDLOG_SHARED_LIB)
endif() # MR_EMSCRIPTEN

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/thirdparty/MeshLib/cmake/Modules")
# mr_add_resources, which MRViewer and plugin projects call; MeshLib's own root includes it the same way
include(ResourceHelpers)
cmake_path(SET NORMALIZED_STAGING_PREFIX "${MR_ROOT}")
cmake_path(NORMAL_PATH MR_ROOT OUTPUT_VARIABLE NORMALIZED_STAGING_PREFIX)
set (CMAKE_STAGING_PREFIX ${NORMALIZED_STAGING_PREFIX} )

# Our thirdparty (xz, lunasvg) are needed by SmileInspector plugins, not by MeshLib.
# Skip them in MeshLib-only mode.
if(NOT BUILD_MESHLIB_ONLY)
    # build first to set "normal" CMAKE_EXE_LINKER_FLAGS immediatelly later
    buildLunaLibrary()
    # Not wanted by a viewer: lzma is reached only through LzmaCodec, whose one caller is the segmentation
    # processor, which only SmileInspectorPlugins and SmileInspectorApp name
    if(BUILD_SMILEINSPECTOR OR SI_EXTERNAL_APPLICATION)
      buildXZLibrary()
    endif()
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} ${WASM_EXTENDED_LINKAGE_FLAGS}")
endif()

addMeshLibProject(MRPch)
addMeshLibProject(MRIOExtras)
if (NOT MR_EMSCRIPTEN)
  addMeshLibProject(MRPython)
  addMeshLibProject(MREmbeddedPython)
endif()

if(MESHLIB_FOR_VIEWER OR BUILD_SMILEINSPECTOR_VIEWER OR BUILD_SMILEINSPECTOR_PATIENT_VIEWER)
    set(MESHLIB_BUILD_VOXELS OFF)
    set(MRMESH_NO_OPENVDB ON)
    set(MRVOXELS_NO_DICOM ON)
    set(MRVIEWER_NO_VOXELS ON)
    set(MESHLIB_NO_VOXELS ON)
    add_compile_definitions(MESHLIB_NO_VOXELS=)
    add_compile_definitions(MRVOXELS_NO_DICOM=)
endif()

addMeshLibProject(MRMesh)
# MRMesh allocates BitSet blocks with mimalloc since MI v2.5.9.437d, and inline code of its headers needs
# it in every consumer; prebuilt MeshLib is imported as plain library, without link interface of its own
if(DEFINED MESHLIB_PREBUILT_DIR AND NOT MR_EMSCRIPTEN AND NOT APPLE AND NOT MRMESH_NO_MIMALLOC)
  find_package(mimalloc 3.5 CONFIG REQUIRED)
  set_property(TARGET MRMesh APPEND PROPERTY INTERFACE_LINK_LIBRARIES mimalloc)
endif()
addMeshLibProject(MRSymbolMesh)
addMeshLibProject(imgui)
addMeshLibProject(MRViewer)
if(BUILD_MESHLIB_ONLY)
    if(NOT MESHLIB_FOR_VIEWER)
        addMeshLibProject(MRCommonPlugins)
        addMeshLibProject(MRVoxels)
    else()
        # Viewer variant: no voxels, and only MRCommonPlugins is needed for Viewer/PatientViewer.
        addMeshLibProject(MRCommonPlugins)
    endif()
else()
    if(BUILD_SMILEINSPECTOR_VIEWER OR BUILD_SMILEINSPECTOR_PATIENT_VIEWER)
        set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -DVIEWER_ONLY")
        if(BUILD_SMILEINSPECTOR_PATIENT_VIEWER)
            set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -DPATIENT_VIEWER")
        endif()
    endif()

    if (NOT BUILD_SMILEINSPECTOR_PATIENT_VIEWER)
      addMeshLibProject(MRCommonPlugins)
    endif()
    if (NOT BUILD_SMILEINSPECTOR_VIEWER AND NOT BUILD_SMILEINSPECTOR_PATIENT_VIEWER)
      addMeshLibProject(MRVoxels)
    endif()

    # what these libraries bring to a consumer when MeshLib is built in this tree, and imported ones do not (see
    # mimalloc above): our plugins call glfw, glad and openvdb themselves
    if(DEFINED MESHLIB_PREBUILT_DIR AND NOT MR_EMSCRIPTEN AND NOT APPLE)
      set_property(TARGET MRViewer APPEND PROPERTY INTERFACE_LINK_LIBRARIES
        glfw ${MESHLIB_BUILT_LIBRARIES}/lib/libglad.so)
      set_property(TARGET MRVoxels APPEND PROPERTY INTERFACE_LINK_LIBRARIES
        ${MESHLIB_BUILT_LIBRARIES}/lib/libopenvdb.so)
    endif()

    message(STATUS "++++++++++++++++++++ Building Smile Inspector +++++++++++++++++++++++++++")

    get_filename_component(SMILEINSPECTOR_PCH_PATH "${PROJECT_SOURCE_DIR}/Precompiled/Precompiled.h" ABSOLUTE)
    # Clang compiles Precompiled.h once per target (below); read as text by -include, it cost ~20 s in every unit.
    # GCC keeps -include: a full PCH slows GCC down, as MeshLib found (MRPch/CMakeLists.txt)
    if(MR_PCH AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
      set(SMILEINSPECTOR_TARGET_PCH ON)
    else()
      add_definitions(-include "${SMILEINSPECTOR_PCH_PATH}")
    endif()

    # a deprecated call fails our code as C4996 fails it on Windows. Not in CMAKE_CXX_FLAGS: MeshLib's imgui strips
    # "-Werror" from those as a substring and leaves "=deprecated-declarations", which clang takes for a file
    if(MR_EMSCRIPTEN OR (UNIX AND NOT APPLE))
      add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Werror=deprecated-declarations>)
    endif()

    # Linux links a library with undefined symbols without a word, and it works only while its loader has them.
    # An error here, as on Windows: every library of ours links what it calls
    if(NOT MR_EMSCRIPTEN AND UNIX AND NOT APPLE)
      add_link_options(-Wl,--no-undefined)
    endif()

    add_subdirectory(${PROJECT_SOURCE_DIR}/Utils ${SMILEINSPECTOR_BIN_DIR}/Utils)
    add_subdirectory(${PROJECT_SOURCE_DIR}/Settings ${SMILEINSPECTOR_BIN_DIR}/Settings)
    add_subdirectory(${PROJECT_SOURCE_DIR}/Geometry ${SMILEINSPECTOR_BIN_DIR}/Geometry)
    add_subdirectory(${PROJECT_SOURCE_DIR}/DataModel ${SMILEINSPECTOR_BIN_DIR}/DataModel)
    add_subdirectory(${PROJECT_SOURCE_DIR}/DataModelUtils ${SMILEINSPECTOR_BIN_DIR}/DataModelUtils)
    add_subdirectory(${PROJECT_SOURCE_DIR}/DentalGeometry ${SMILEINSPECTOR_BIN_DIR}/DentalGeometry)
    add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorBasicUtils ${SMILEINSPECTOR_BIN_DIR}/SmileInspectorBasicUtils)

    if (BUILD_SMILEINSPECTOR)
      add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorCommonPlugins ${SMILEINSPECTOR_BIN_DIR}/SmileInspectorCommonPlugins)
      add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorPlugins ${SMILEINSPECTOR_BIN_DIR}/SmileInspectorPlugins)
      add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorApp ${SMILEINSPECTOR_BIN_DIR}/SmileInspectorApp)
    endif()

    if (BUILD_SMILEINSPECTOR_CONSOLE AND NOT MR_EMSCRIPTEN)
      add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorConsole ${MR_ROOT}/SmileInspectorConsole)
    endif()

    if (SI_EXTERNAL_APPLICATION)
      if (NOT TARGET SmileInspectorCommonPlugins)
        add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorCommonPlugins ${SMILEINSPECTOR_BIN_DIR}/SmileInspectorCommonPlugins)
      endif()
      if (NOT TARGET SmileInspectorPlugins)
        add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorPlugins ${SMILEINSPECTOR_BIN_DIR}/SmileInspectorPlugins)
      endif()
      # included here, not added as a directory: its targets see every include path and definition set above
      include(${SI_EXTERNAL_APPLICATION})
      if (SI_EXTERNAL_APPLICATION_SOURCE_DIR)
        # the PCH loop compares it with absolute subdirectories, and PROJECT_SOURCE_DIR is the relative ./source
        get_filename_component(SI_EXTERNAL_APPLICATION_SOURCE_DIR "${SI_EXTERNAL_APPLICATION_SOURCE_DIR}" ABSOLUTE)
        get_filename_component(SI_REPOSITORY_ROOT "${CMAKE_CURRENT_SOURCE_DIR}" ABSOLUTE)
        string(FIND "${SI_REPOSITORY_ROOT}/" "${SI_EXTERNAL_APPLICATION_SOURCE_DIR}/" SI_EXTERNAL_ROOT_POS)
        if (SI_EXTERNAL_ROOT_POS EQUAL 0)
          # it selects the targets that get our PCH, and above this repository it would select MeshLib's too
          message(FATAL_ERROR "SI_EXTERNAL_APPLICATION_SOURCE_DIR must be the source folder of the application, not a folder holding this repository")
        endif()
      endif()
    endif()

    if (BUILD_SMILEINSPECTOR_VIEWER)
      if (NOT TARGET SmileInspectorCommonPlugins)
        add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorCommonPlugins ${SMILEINSPECTOR_BIN_DIR}/SmileInspectorCommonPlugins)
      endif()
      add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorViewerPlugins ${SMILEINSPECTOR_BIN_DIR}/SmileInspectorViewerPlugins)
      add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorViewer ${SMILEINSPECTOR_BIN_DIR}/SmileInspectorViewer)
    endif()

    if (BUILD_SMILEINSPECTOR_PATIENT_VIEWER)
      add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorPatientViewerPlugins ${SMILEINSPECTOR_BIN_DIR}/SmileInspectorPatientViewerPlugins)
      add_subdirectory(${PROJECT_SOURCE_DIR}/SmileInspectorPatientViewer ${SMILEINSPECTOR_BIN_DIR}/SmileInspectorPatientViewer)
    endif()

    # every target of ours gets a PCH of its own, built with its own definitions: REUSE_FROM would need them all equal
    if(SMILEINSPECTOR_TARGET_PCH)
      get_property(SI_SUBDIRS DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY SUBDIRECTORIES)
      get_filename_component(SI_SOURCE_ROOT "${PROJECT_SOURCE_DIR}" ABSOLUTE)
      foreach(SI_SUBDIR ${SI_SUBDIRS})
        string(FIND "${SI_SUBDIR}/" "${SI_SOURCE_ROOT}/" SI_SUBDIR_POS)
        if(NOT SI_SUBDIR_POS EQUAL 0 AND SI_EXTERNAL_APPLICATION_SOURCE_DIR)
          string(FIND "${SI_SUBDIR}/" "${SI_EXTERNAL_APPLICATION_SOURCE_DIR}/" SI_SUBDIR_POS)
        endif()
        if(NOT SI_SUBDIR_POS EQUAL 0)
          continue()
        endif()
        get_property(SI_TARGETS DIRECTORY "${SI_SUBDIR}" PROPERTY BUILDSYSTEM_TARGETS)
        foreach(SI_TARGET ${SI_TARGETS})
          get_target_property(SI_TARGET_TYPE ${SI_TARGET} TYPE)
          if(SI_TARGET_TYPE MATCHES "^(STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY|EXECUTABLE)$")
            target_precompile_headers(${SI_TARGET} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:${SMILEINSPECTOR_PCH_PATH}>")
          endif()
        endforeach()
      endforeach()
    endif()

    # Packs the icons of given resource dirs into resource/icons-<APP_NAME>.zip with scripts/pack_si_icons.py, which the
    # Windows build runs too (source/PackIconsWithApp.targets): png and svg, a later dir's icon over an earlier's of the
    # same name. MR::RibbonIcons reads only zips once any is there (MeshLib's own are), so the icons go only in the zip:
    # every copy of a resource dir below leaves its icons folder out, and the pictures code opens by path lie in
    # resource/png
    function(si_pack_icons APP_NAME)
      cmake_parse_arguments(PARSE_ARGV 1 PACK "" "" "")
      set(RESOURCE_DIRS)
      foreach(RESOURCE_DIR ${PACK_UNPARSED_ARGUMENTS})
        get_filename_component(RESOURCE_DIR "${RESOURCE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
        list(APPEND RESOURCE_DIRS "${RESOURCE_DIR}")
      endforeach()
      if(NOT Python_EXECUTABLE)
        find_package(Python REQUIRED COMPONENTS Interpreter)
      endif()
      set(ZIP_FILE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource/icons-${APP_NAME}.zip")
      execute_process(
        COMMAND "${Python_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/scripts/pack_si_icons.py" "${ZIP_FILE}" ${RESOURCE_DIRS}
        RESULT_VARIABLE PACK_RESULT)
      if(NOT PACK_RESULT EQUAL 0)
        message(FATAL_ERROR "Cannot pack icons into ${ZIP_FILE}")
      endif()
    endfunction()

    message(STATUS "++++++++++++++++++++ Copying assets +++++++++++++++++++++++++++++++++")
    if(MR_EMSCRIPTEN)
        set(SMILEINSPECTOR_ASSETS_SUFFIX "/assets")
        if (NOT BUILD_SMILEINSPECTOR_PATIENT_VIEWER AND NOT BUILD_SMILEINSPECTOR_VIEWER)
            # Step 2: when MeshLib is prebuilt, copy its generated assets (fonts, icons, etc.)
            # from MeshLib build tree into our build tree before we add our own assets on top.
            if(DEFINED MESHLIB_PREBUILT_DIR AND EXISTS "${MESHLIB_PREBUILT_DIR}/bin/assets")
                message(STATUS "Copying MeshLib assets from ${MESHLIB_PREBUILT_DIR}/bin/assets")
                # MeshLib.mo is ours: a newer copy of theirs would keep our rule from compiling it
                file(COPY "${MESHLIB_PREBUILT_DIR}/bin/assets/" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}"
                     PATTERN "MeshLib.mo" EXCLUDE)
            endif()
        endif()

        file(GLOB MESHLIB_WASM_FILES "${MESHLIB_DIR}/wasm/*.*")
        file(GLOB HTML_FILES "scripts/html/*.*")
        file(GLOB JS_FILES "scripts/js/*.*")
        file(GLOB CSS_FILES "scripts/css/*.*")
        # A file of ours replaces MeshLib's of the same name, index.html and wasm_loader.js among them: file(COPY)
        # skips a file of equal timestamp, and a checkout gives the repository and its submodule the same one, so
        # MeshLib's could stay over ours. compose_html.js builds MeshLib's page, which is not ours
        foreach(OWN_FILE ${HTML_FILES} ${JS_FILES} ${CSS_FILES})
            get_filename_component(OWN_NAME "${OWN_FILE}" NAME)
            string(REPLACE "." "\\." OWN_NAME_REGEX "${OWN_NAME}")
            list(FILTER MESHLIB_WASM_FILES EXCLUDE REGEX "/${OWN_NAME_REGEX}$")
            # a copy an earlier configure left, MeshLib's or ours, would make file(COPY) skip ours by its timestamp
            file(REMOVE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${OWN_NAME}")
        endforeach()
        list(FILTER MESHLIB_WASM_FILES EXCLUDE REGEX "/compose_html\\.js$")
        file(GLOB IMAGE_FILES "scripts/favicon.ico")

        file(COPY ${MESHLIB_WASM_FILES} DESTINATION ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
        file(COPY ${HTML_FILES} DESTINATION ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
        file(COPY ${JS_FILES} DESTINATION ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
        file(COPY ${CSS_FILES} DESTINATION ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
        file(COPY ${IMAGE_FILES} DESTINATION ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
        file(COPY "scripts/local_server.py" DESTINATION ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
        file(COPY "${MESHLIB_THIRDPARTY_DIR}/Noto_Sans/NotoSans-Regular.ttf" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
    else()
        set(SMILEINSPECTOR_ASSETS_SUFFIX "")
        file(COPY "${MESHLIB_THIRDPARTY_DIR}/fontawesome-free/fa-solid-900.ttf" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
        file(COPY "${MESHLIB_THIRDPARTY_DIR}/Noto_Sans/" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
        # No built-in libraries of teeth or attachments: every build fetches them from the configuration service, whose
        # manifest names them
    endif() # MR_EMSCRIPTEN

    file(COPY "source/Settings/GeneralConfig.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
    # the look of the applications with a window: the console has none
    if (BUILD_SMILEINSPECTOR OR BUILD_SMILEINSPECTOR_VIEWER OR BUILD_SMILEINSPECTOR_PATIENT_VIEWER OR SI_EXTERNAL_APPLICATION)
      file(COPY "source/SmileInspectorBasicUtils/SmileInspectorStyles.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "source/SmileInspectorBasicUtils/SmileInspectorTheme.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
    endif()
    file(COPY "source/Settings/dictionary.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
    # .mo are compiled from locale_tr at build, into <assets>/locale, and are not kept in git
    include(I18nHelpers)
    mr_add_translations(si_translations REQUIRED
      DOMAINS SmileInspector SmileInspectorPlugins MeshLib
      PATHS "${CMAKE_SOURCE_DIR}/locale_tr")
    foreach(APP SmileInspector SmileInspectorViewer SmileInspectorPatientViewer SmileInspectorConsole ${SI_EXTERNAL_APPLICATION_TARGETS})
      if(TARGET ${APP})
        add_dependencies(${APP} si_translations)
      endif()
    endforeach()

    if (BUILD_SMILEINSPECTOR)
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorPlugins/CaseSummary/html_template" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorBasicUtils/resource" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}" PATTERN "icons" EXCLUDE)
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorApp/SmileInspectorItems.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorApp/SmileInspectorLayout.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorApp/SmileInspectorAppConfig.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorApp/SmileInspectorAppUI.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorApp/SmileInspectorAppUILite.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorApp/RetainerUI.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorApp/NightguardsUI.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      if (MR_EMSCRIPTEN)
        # the splash is of the desktop: the web has its own loading screen, and these two are megabytes
        file(REMOVE
          "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource/png/splash.png"
          "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource/svg/splash.svg")
        file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorApp/SmileInspectorWasmConfig.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      endif()
      si_pack_icons(SmileInspectorApp "${PROJECT_SOURCE_DIR}/SmileInspectorBasicUtils/resource")
    endif()

    # the application of another repository copies its own assets, see SI_EXTERNAL_APPLICATION
    if (COMMAND si_external_application_assets)
      si_external_application_assets()
    endif()

    # Console-only build still needs merged app config next to GeneralConfig.json.
    if (BUILD_SMILEINSPECTOR_CONSOLE AND NOT MR_EMSCRIPTEN)
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorConsole/SmileInspectorConsoleConfig.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
    endif()

    if (BUILD_SMILEINSPECTOR_VIEWER)
      if(DEFINED MESHLIB_PREBUILT_DIR AND EXISTS "${MESHLIB_PREBUILT_DIR}/bin/assets")
        message(STATUS "Copying MeshLib assets from ${MESHLIB_PREBUILT_DIR}/bin/assets")
        file(COPY "${MESHLIB_PREBUILT_DIR}/bin/assets/fa-solid-900.ttf" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
        file(COPY "${MESHLIB_PREBUILT_DIR}/bin/assets/NotoSans-Regular.ttf" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
        file(COPY "${MESHLIB_PREBUILT_DIR}/bin/assets/NotoSans-SemiBold.ttf" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
        file(COPY "${MESHLIB_PREBUILT_DIR}/bin/assets/NotoSansMono-Regular.ttf" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
        file(COPY "${MESHLIB_PREBUILT_DIR}/bin/assets/MRDarkTheme.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
        file(COPY "${MESHLIB_PREBUILT_DIR}/bin/assets/MRLightTheme.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
        # viewport corner widgets of MRCommonPlugins draw icons from these
        foreach(MESHLIB_ICONS_ZIP icons-MRViewer.zip icons-MRCommonPlugins.zip)
          if(EXISTS "${MESHLIB_PREBUILT_DIR}/bin/assets/resource/${MESHLIB_ICONS_ZIP}")
            file(COPY "${MESHLIB_PREBUILT_DIR}/bin/assets/resource/${MESHLIB_ICONS_ZIP}" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource")
          endif()
        endforeach()
      endif()

      # Copy the shared assets
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorBasicUtils/resource" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}" PATTERN "icons" EXCLUDE)
        # Copy SmileInspectorViewer assets
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorViewer/resource" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}" PATTERN "icons" EXCLUDE)
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorViewer/SmileInspectorViewerAppUI.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorViewer/SmileInspectorViewerAppConfig.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorViewer/SmileInspectorViewerAppItems.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorViewer/SmileInspectorViewerAppLayout.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      if (MR_EMSCRIPTEN)
          # the splash is of the desktop: the web has its own loading screen, and these two are megabytes
          file(REMOVE
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource/png/splash.png"
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource/svg/splash.svg")
          file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorViewer/SmileInspectorViewerWasmConfig.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      endif()
      # logo of case summary pdf, which viewer has not; logos, which viewer draws none of
      file(REMOVE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource/png/SmileInspectorLogo.png")
      file(REMOVE_RECURSE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource/logos")
      si_pack_icons(SmileInspectorViewerApp "${PROJECT_SOURCE_DIR}/SmileInspectorBasicUtils/resource" "${PROJECT_SOURCE_DIR}/SmileInspectorViewer/resource")
    endif()

    if (BUILD_SMILEINSPECTOR_PATIENT_VIEWER)
      if(DEFINED MESHLIB_PREBUILT_DIR AND EXISTS "${MESHLIB_PREBUILT_DIR}/bin/assets")
        message(STATUS "Copying MeshLib assets from ${MESHLIB_PREBUILT_DIR}/bin/assets")
        file(COPY "${MESHLIB_PREBUILT_DIR}/bin/assets/NotoSans-Regular.ttf" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      endif()

      # Copy the shared assets
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorBasicUtils/resource/shaders" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorBasicUtils/resource/textures/recolor_gum_texture_f2.png" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource/textures")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorBasicUtils/resource/textures/recolor_gum_texture_v5.png" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}/resource/textures")

      # Copy SmileInspectorPatientViewer assets
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorPatientViewer/resource" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorPatientViewer/SmileInspectorPatientViewerAppUI.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorPatientViewer/SmileInspectorPatientViewerAppConfig.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorPatientViewer/SmileInspectorPatientViewerAppItems.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorPatientViewer/SmileInspectorPatientViewerAppLayout.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      if (MR_EMSCRIPTEN)
        file(COPY "${PROJECT_SOURCE_DIR}/SmileInspectorPatientViewer/SmileInspectorPatientViewerWasmConfig.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SMILEINSPECTOR_ASSETS_SUFFIX}")
      endif()
    endif()
endif()
