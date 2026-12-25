cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project (SmileInspectorBasicUtils CXX)

file(GLOB_RECURSE SOURCES "*.cpp")
file(GLOB_RECURSE HEADERS "*.h")

add_library(${PROJECT_NAME} ${LIBRARY_LINKAGE_MODE} ${SOURCES} ${HEADERS})

target_link_libraries(${PROJECT_NAME} PUBLIC
    Geometry
    DataModel
    DataModelUtils
    DentalGeometry
    Utils
    Settings
    imgui
)

# DataModelUtils does not bring it; wasm links it into application itself
if("${LIBRARY_LINKAGE_MODE}" STREQUAL "SHARED")
  target_link_libraries(${PROJECT_NAME} PUBLIC MRViewer)
endif()

IF(APPLE)
  target_link_options(${PROJECT_NAME} PRIVATE -undefined dynamic_lookup)
ENDIF()
