cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project (Settings CXX)

file(GLOB_RECURSE SOURCES "*.cpp")
file(GLOB_RECURSE HEADERS "*.h")

add_library(${PROJECT_NAME} ${LIBRARY_LINKAGE_MODE} ${SOURCES} ${HEADERS})

target_link_libraries(${PROJECT_NAME} PUBLIC
    Utils
)

if("${LIBRARY_LINKAGE_MODE}" STREQUAL "SHARED")
    target_link_libraries(${PROJECT_NAME} PUBLIC
        MRMesh
        fmt
        JsonCpp::JsonCpp
    )
endif()
