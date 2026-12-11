cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project (SmileInspectorViewer CXX)

file(GLOB_RECURSE SOURCES "*.cpp")
file(GLOB_RECURSE HEADERS "*.h")

if(MR_EMSCRIPTEN)
  set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} --bind")
  add_executable(${PROJECT_NAME} ${SOURCES} ${HEADERS})

  target_link_libraries(${PROJECT_NAME} PRIVATE
    mbedtls
    mbedx509
    mbedcrypto
    zip
    jsoncpp
    freetype
    tbb
    OpenCTM
    draco
    lazperf
    tinyxml2
    spdlog
    fmt
    -Wl,--whole-archive
    imgui
    MRMesh
    MRViewer
    MRCommonPlugins
    SmileInspectorBasicUtils
    SmileInspectorCommonPlugins
    SmileInspectorViewerPlugins
    -Wl,--no-whole-archive
    MRIOExtras
    MRSymbolMesh
    boost_locale
    z-ng
  )

  target_link_options(${PROJECT_NAME} PRIVATE
    "SHELL:--preload-file ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets@/"
  )

endif() # MR_EMSCRIPTEN

