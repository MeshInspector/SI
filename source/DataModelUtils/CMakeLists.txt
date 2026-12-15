cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project (DataModelUtils CXX)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "*.cpp")
file(GLOB_RECURSE HEADERS CONFIGURE_DEPENDS "*.h")

if(APPLE)
list(REMOVE_ITEM SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/MetadataExtractor.cpp")
list(REMOVE_ITEM SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/MetadataExtractor.h")
endif()

set(OBJCPP_SOURCES "")
if(APPLE)
  # the Apple Event of a deep link (DeepLinkReceiverMac.mm), compiled the way MeshLib compiles its .mm files. It takes
  # no PCH: the target's one is compiled as C++, and Precompiled.h is empty in Objective-C++ anyway (#ifndef __OBJC__)
  file(GLOB_RECURSE OBJCPP_SOURCES "*.mm")
  set_source_files_properties(${OBJCPP_SOURCES} PROPERTIES COMPILE_FLAGS "-x objective-c++" SKIP_PRECOMPILE_HEADERS ON)
endif()

add_library(${PROJECT_NAME} ${LIBRARY_LINKAGE_MODE} ${SOURCES} ${OBJCPP_SOURCES} ${HEADERS})

if(APPLE)
  find_library(APPKIT_LIBRARY AppKit REQUIRED)
  find_library(FOUNDATION_LIBRARY Foundation REQUIRED)
  target_link_libraries(${PROJECT_NAME} PRIVATE ${APPKIT_LIBRARY} ${FOUNDATION_LIBRARY})
  # the address of the sign-in in the browser (WebAuthorization.cpp); the target is the global one the root
  # CMakeLists finds for Apple
  target_link_libraries(${PROJECT_NAME} PRIVATE Boost::url)
endif()

target_link_libraries(${PROJECT_NAME} PUBLIC
    Geometry
    DataModel
    DentalGeometry
    Utils
    Settings
)

if("${LIBRARY_LINKAGE_MODE}" STREQUAL "SHARED")
    find_package(cpr REQUIRED)
    target_link_libraries(${PROJECT_NAME} PUBLIC
        MRMesh
        MRIOExtras
        MRViewer
        cpr::cpr
    )
endif()
