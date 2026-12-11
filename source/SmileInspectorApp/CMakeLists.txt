cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project (SmileInspector CXX)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "*.cpp")
file(GLOB_RECURSE HEADERS CONFIGURE_DEPENDS "*.h")

if(MR_EMSCRIPTEN)
  set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} --bind")
  add_executable(${PROJECT_NAME} ${SOURCES} ${HEADERS})
else()
  if (APPLE)
    add_executable(${PROJECT_NAME} MACOSX_BUNDLE ${SOURCES} ${HEADERS})
    set_target_properties(${PROJECT_NAME} PROPERTIES
      MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Info.plist
      XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME YES
    )
  else()
    # ---- Linux desktop executable ----
    add_executable(${PROJECT_NAME} ${SOURCES} ${HEADERS})
  endif()
endif()

if(MR_EMSCRIPTEN)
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
      openvdb
      gdcmIOD
      gdcmDICT
      gdcmDSED
      gdcmMEXD
      gdcmMSFF
      gdcmCommon
      gdcmjpeg8
      gdcmjpeg12
      gdcmjpeg16
      gdcmopenjp2
      gdcmcharls
      gdcmuuid
      blosc
      liblzma
      tinyxml2
      spdlog
      fmt
      -Wl,--whole-archive
      imgui
      MRCommonPlugins
      MRMesh
      MRViewer
      MRIOExtras
      MRSymbolMesh
      MRVoxels
      SmileInspectorBasicUtils
      SmileInspectorCommonPlugins
      SmileInspectorPlugins
      -Wl,--no-whole-archive
      boost_locale
      z-ng
  )

  target_link_options(${PROJECT_NAME} PRIVATE
    "SHELL:--preload-file ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets@/"
  )
endif() # MR_EMSCRIPTEN

if(APPLE)
  target_link_libraries(${PROJECT_NAME} PRIVATE
    MRCommonPlugins
    MRMesh
    MRViewer
    MRIOExtras
    MRSymbolMesh
    MRVoxels
    SmileInspectorCommonPlugins
    SmileInspectorPlugins
  )
endif()

# ---- Linux ----
if(NOT MR_EMSCRIPTEN AND NOT APPLE)
  target_link_libraries(${PROJECT_NAME} PRIVATE
    # All plugin/MR libraries are mutually dependent (typeinfo/vtable across .so);
    # --no-as-needed keeps self-registering plugins, --start-group resolves cycles.
    -Wl,--no-as-needed
    -Wl,--start-group
    SmileInspectorPlugins
    SmileInspectorCommonPlugins
    SmileInspectorBasicUtils
    DataModel
    Settings
    DataModelUtils
    DentalGeometry
    Geometry
    Utils
    MRCommonPlugins
    MRViewer
    MRVoxels
    MRSymbolMesh
    MRIOExtras
    MRMesh
    imgui
    -Wl,--end-group
    -Wl,--as-needed
    # thirdparty
    lunasvg
    spdlog
    fmt
    boost_locale
    glfw
    ${MESHLIB_BUILT_LIBRARIES}/lib/libz-ng.so
    TBB::tbb
  )
endif()
