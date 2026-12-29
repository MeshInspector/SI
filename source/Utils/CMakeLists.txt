cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project (Utils CXX)

file(GLOB_RECURSE SOURCES "*.cpp")
file(GLOB_RECURSE HEADERS "*.h")

add_library(${PROJECT_NAME} ${LIBRARY_LINKAGE_MODE} ${SOURCES} ${HEADERS})

if("${LIBRARY_LINKAGE_MODE}" STREQUAL "SHARED")
    find_package(OpenSSL REQUIRED)
    target_link_libraries(${PROJECT_NAME} PUBLIC
        MRMesh
        fmt
        OpenSSL::SSL
        JsonCpp::JsonCpp
        lzma
        TBB::tbb
        spdlog::spdlog # Logs.h writes through it, so every target that logs links it too
        z
    )
endif()

