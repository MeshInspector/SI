cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project (SmileInspectorPlugins CXX)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "*.cpp")
file(GLOB_RECURSE HEADERS CONFIGURE_DEPENDS "*.h")

add_library(${PROJECT_NAME} ${LIBRARY_LINKAGE_MODE} ${SOURCES} ${HEADERS})

target_link_libraries(${PROJECT_NAME} PUBLIC
    DataModel
    DataModelUtils
    DentalGeometry
    Utils
    Settings
    imgui
    lunasvg
)

# brings SmileInspectorBasicUtils and MRViewer too; wasm links them into application itself
if("${LIBRARY_LINKAGE_MODE}" STREQUAL "SHARED")
  target_link_libraries(${PROJECT_NAME} PUBLIC SmileInspectorCommonPlugins)
endif()

if(NOT MR_EMSCRIPTEN)
  target_link_libraries(${PROJECT_NAME} PUBLIC
    MRPython
  )
  if(NOT APPLE)
    target_link_libraries(${PROJECT_NAME} PRIVATE tinyxml2)
  endif()
endif()

IF(APPLE)
  target_link_options(${PROJECT_NAME} PRIVATE -undefined dynamic_lookup)
ENDIF()
