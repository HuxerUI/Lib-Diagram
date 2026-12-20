cmake_minimum_required(VERSION 3.20)

# CMake initializes Apple deployment defaults during the first project() call.
# Explicit settings and toolchains retain ownership of their target platform.
if (CMAKE_HOST_APPLE AND (NOT CMAKE_SYSTEM_NAME OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        AND NOT CMAKE_TOOLCHAIN_FILE AND "$ENV{CMAKE_TOOLCHAIN_FILE}" STREQUAL ""
        AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET AND "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS deployment target")
endif ()

project(diagram VERSION 0.1.0 LANGUAGES NONE)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(HUXERUI_DIAGRAM_BUILD_TESTS "Build Lib-Diagram tests" OFF)

include("${CMAKE_CURRENT_SOURCE_DIR}/HuxerUIProject.cmake")

file(GLOB_RECURSE LIBRARY_SOURCE_FILES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cxx"
)
huxerui_add_library(huxerui_diagram
        SOURCES
            ${LIBRARY_SOURCE_FILES}
        PUBLIC_INCLUDES
            "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
            "$<INSTALL_INTERFACE:include>"
)

add_library(HuxerUI::Diagram ALIAS huxerui_diagram)

huxerui_add_resources(huxerui_diagram
        ROOT resources
        NAMESPACE huxerui_diagram
)

if (HUXERUI_LIBRARY_GRAPH_ONLY)
    return()
endif ()

target_compile_features(huxerui_diagram PUBLIC cxx_std_20)
set_target_properties(huxerui_diagram PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(huxerui_diagram PRIVATE
        "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4;/permissive->"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-ffp-contract=off>"
)

if (HUXERUI_DIAGRAM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif ()
