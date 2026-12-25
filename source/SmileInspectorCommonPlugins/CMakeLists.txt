cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project (SmileInspectorCommonPlugins CXX)

file(GLOB_RECURSE SOURCES "*.cpp")
file(GLOB_RECURSE HEADERS "*.h")

add_library(${PROJECT_NAME} ${LIBRARY_LINKAGE_MODE} ${SOURCES} ${HEADERS})

target_link_libraries(${PROJECT_NAME} PUBLIC
    DataModel
    DataModelUtils
    DentalGeometry
    Utils
    Settings
    SmileInspectorBasicUtils
    imgui
    lunasvg
)
if(NOT MR_EMSCRIPTEN)
  target_link_libraries(${PROJECT_NAME} PUBLIC
    MRCommonPlugins
    MRPython
  )
endif()

IF(APPLE)
  target_link_options(${PROJECT_NAME} PRIVATE -undefined dynamic_lookup)
ENDIF()
