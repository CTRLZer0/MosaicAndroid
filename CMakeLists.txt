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

# Compatibility source generation is owned by MosaicToolchain. Generated
# Android framework semantics are build artifacts, never tracked duplicate
# source. Standalone MosaicAndroid builds remain valid without the Toolchain.
set(_mosaic_android_codegen_enabled OFF)
if(DEFINED MOSAIC_TOOLCHAIN_SOURCE_DIR)
    set(_mosaic_android_codegen_script
        "${MOSAIC_TOOLCHAIN_SOURCE_DIR}/tools/shimgen/android_codegen.py")
    set(_mosaic_android_codegen_spec
        "${CMAKE_CURRENT_SOURCE_DIR}/codegen/android-framework.json")
    if(EXISTS "${_mosaic_android_codegen_script}" AND EXISTS "${_mosaic_android_codegen_spec}")
        find_package(Python3 COMPONENTS Interpreter REQUIRED)
        set(_mosaic_android_codegen_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/codegen")
        set(_mosaic_android_codegen_source
            "${_mosaic_android_codegen_dir}/AndroidFramework.generated.cpp")
        add_custom_command(
            OUTPUT "${_mosaic_android_codegen_source}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_mosaic_android_codegen_dir}"
            COMMAND "${Python3_EXECUTABLE}" "${_mosaic_android_codegen_script}"
                    --spec "${_mosaic_android_codegen_spec}"
                    --output "${_mosaic_android_codegen_source}"
            DEPENDS "${_mosaic_android_codegen_script}" "${_mosaic_android_codegen_spec}"
            COMMENT "Generating Android framework compatibility sources"
            VERBATIM)
        set_source_files_properties("${_mosaic_android_codegen_source}" PROPERTIES GENERATED TRUE)
        list(APPEND MOSAIC_ANDROID_SOURCES "${_mosaic_android_codegen_source}")
        set(_mosaic_android_codegen_enabled ON)
    endif()
endif()

# Canonical public API lives under include/mosaicandroid/. During the migration
# from the historical flat <mosaic/android/Foo.h> layout, generate compatibility
# forwarders into the build tree instead of tracking duplicate headers in Git.
option(MOSAIC_ANDROID_ENABLE_LEGACY_INCLUDES
    "Generate build-tree compatibility headers for <mosaic/android/...>" ON)
set(_mosaic_android_generated_include_dir
    "${CMAKE_CURRENT_BINARY_DIR}/generated/include")
if(MOSAIC_ANDROID_ENABLE_LEGACY_INCLUDES)
    set(_mosaic_android_legacy_include_dir
        "${_mosaic_android_generated_include_dir}/mosaic/android")
    file(REMOVE_RECURSE "${_mosaic_android_legacy_include_dir}")
    file(MAKE_DIRECTORY "${_mosaic_android_legacy_include_dir}")
    file(GLOB_RECURSE _mosaic_android_public_headers CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/mosaicandroid/*.h")
    set(_mosaic_android_legacy_names)
    foreach(_header IN LISTS _mosaic_android_public_headers)
        get_filename_component(_header_name "${_header}" NAME)
        list(FIND _mosaic_android_legacy_names "${_header_name}" _duplicate_index)
        if(NOT _duplicate_index EQUAL -1)
            message(FATAL_ERROR
                "Cannot generate legacy MosaicAndroid include '${_header_name}': duplicate canonical basename")
        endif()
        list(APPEND _mosaic_android_legacy_names "${_header_name}")
        file(RELATIVE_PATH _canonical_include
            "${CMAKE_CURRENT_SOURCE_DIR}/include" "${_header}")
        file(WRITE "${_mosaic_android_legacy_include_dir}/${_header_name}"
            "#pragma once\n#include <${_canonical_include}>\n")
    endforeach()
endif()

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

target_include_directories(mosaic_android
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<$<BOOL:${MOSAIC_ANDROID_ENABLE_LEGACY_INCLUDES}>:$<BUILD_INTERFACE:${_mosaic_android_generated_include_dir}>>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_link_libraries(mosaic_android
    PUBLIC
        mosaic::core
        mosaic::process
        mosaic::vfs
        mosaic::graphics
        mosaic::windowserver
    PRIVATE
        ZLIB::ZLIB)

if(TARGET Mosaic::DependencyEngine)
    target_link_libraries(mosaic_android PRIVATE Mosaic::DependencyEngine)
    target_compile_definitions(mosaic_android PRIVATE MOSAIC_ANDROID_HAS_DEPENDENCY_ENGINE=1)
endif()

if(_mosaic_android_codegen_enabled)
    target_compile_definitions(mosaic_android PRIVATE MOSAIC_ANDROID_HAS_GENERATED_FRAMEWORK=1)
endif()

if(COMMAND mosaic_enable_warnings)
    mosaic_enable_warnings(mosaic_android)
endif()

option(MOSAIC_ANDROID_BUILD_TESTS "Build MosaicAndroid contract tests when embedded in Mosaic" ON)
if(MOSAIC_ANDROID_BUILD_TESTS AND MOSAIC_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    add_subdirectory(tests)
endif()
