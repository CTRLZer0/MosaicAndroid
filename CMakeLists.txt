cmake_minimum_required(VERSION 3.28)

# MosaicAndroid is intentionally an embeddable module. Mosaic owns the generic
# runtime substrate and creates the mosaic::* dependency targets before this
# directory is added.
project(MosaicAndroid VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Imported dependencies must remain visible to Mosaic targets that consume the
# static runtime from parent/sibling directories.
find_package(ZLIB REQUIRED GLOBAL)

set(_mosaic_android_host_targets
    mosaic::core
    mosaic::process
    mosaic::vfs
    mosaic::graphics
    mosaic::windowserver)

foreach(_target IN LISTS _mosaic_android_host_targets)
    if(NOT TARGET ${_target})
        message(FATAL_ERROR
            "MosaicAndroid is an embeddable Mosaic runtime module. Missing host target '${_target}'. "
            "Configure it from Mosaic, or point Mosaic's MOSAIC_ANDROID_SOURCE_DIR at this checkout.")
    endif()
endforeach()

file(GLOB_RECURSE MOSAIC_ANDROID_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

# Keep the portable runtime C/C++ only. Apple adapters may opt into Objective-C
# without forcing non-Apple hosts to provide an Objective-C toolchain.
if(APPLE)
    file(GLOB_RECURSE _mosaic_android_apple_sources CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.m"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.mm")
    if(_mosaic_android_apple_sources)
        enable_language(OBJC)
        enable_language(OBJCXX)
        list(APPEND MOSAIC_ANDROID_SOURCES ${_mosaic_android_apple_sources})
    endif()
endif()

add_library(mosaic_android STATIC ${MOSAIC_ANDROID_SOURCES})
add_library(mosaic::android ALIAS mosaic_android)

target_include_directories(mosaic_android PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)

target_link_libraries(mosaic_android
    PUBLIC
        mosaic::core
        mosaic::process
        mosaic::vfs
        mosaic::graphics
        mosaic::windowserver
    PRIVATE
        ZLIB::ZLIB)

if(COMMAND mosaic_enable_warnings)
    mosaic_enable_warnings(mosaic_android)
endif()

option(MOSAIC_ANDROID_BUILD_TESTS "Build MosaicAndroid contract tests when embedded in Mosaic" ON)
if(MOSAIC_ANDROID_BUILD_TESTS AND MOSAIC_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    add_subdirectory(tests)
endif()
