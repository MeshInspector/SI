cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project (DentalGeometry CXX)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "*.cpp")
file(GLOB_RECURSE HEADERS CONFIGURE_DEPENDS "*.h")

add_library(${PROJECT_NAME} ${LIBRARY_LINKAGE_MODE} ${SOURCES} ${HEADERS})

target_link_libraries(${PROJECT_NAME} PUBLIC
    Utils
    Settings
    Geometry
    DataModel
)

if(NOT EMSCRIPTEN)
target_link_libraries(${PROJECT_NAME} PUBLIC
    MRSymbolMesh
)
endif()
