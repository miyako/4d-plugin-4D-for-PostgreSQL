cmake_minimum_required(VERSION 3.20)

set(PLUGIN_NAME "postgresql" CACHE STRING "Plugin name")
project(${PLUGIN_NAME} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 17)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# VERSION drives the bundle version accepted by the generated pipeline.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION" PLUGIN_VERSION)
string(STRIP "${PLUGIN_VERSION}" PLUGIN_VERSION)
if(NOT PLUGIN_VERSION MATCHES "^(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)$")
    message(FATAL_ERROR "VERSION must be a numeric semantic version")
endif()

set(SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../4D-Plugin-SDK/4D Plugin API")

# Static CRT on Windows (before any dependency target is created).
if(WIN32)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "" FORCE)
endif()

option(PGSQL_BUILD_TESTS "Build native unit, integration and adapter tests" ON)
option(PGSQL_EXPOSE_PASSWORD "Let PGSQL_GetPassword return the connection password (see SECURITY.md)" OFF)
option(PGSQL_SANITIZE "Build tests with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

include(cmake/Libpq.cmake)

# ---------------------------------------------------------------- core
# Everything below the 4D adapter: conversion, registries, libpq facade.
add_library(pgsql_core STATIC
    src/core/convert.cpp
    src/core/file_io.cpp
    src/core/utf.cpp
    src/pgsql/engine.cpp
    src/core/convert.h
    src/core/error_codes.h
    src/core/file_io.h
    src/core/handle_registry.h
    src/core/utf.h
    src/pgsql/engine.h)
target_link_libraries(pgsql_core PUBLIC pgsql_libpq)
target_compile_definitions(pgsql_core PRIVATE PGSQL_EXPOSE_PASSWORD=$<BOOL:${PGSQL_EXPOSE_PASSWORD}>)
if(APPLE)
    find_library(COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)  # HFS path conversion
    target_link_libraries(pgsql_core PUBLIC "${COREFOUNDATION_FRAMEWORK}")
endif()
if(MSVC)
    target_compile_options(pgsql_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(pgsql_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

set(ADAPTER_SOURCES
    postgresql-4dplugin.cpp
    postgresql-4dplugin.h
    src/plugin/fourd_io.cpp
    src/plugin/fourd_io.h)

# ---------------------------------------------------------------- plug-in
set(PLUGIN_RESOURCES manifest.json constants.xlf)

if(APPLE)
    add_library(${PLUGIN_NAME} MODULE ${ADAPTER_SOURCES} "${SDK_DIR}/4DPluginAPI.c" ${PLUGIN_RESOURCES})
    set_target_properties(${PLUGIN_NAME} PROPERTIES
        BUNDLE TRUE
        BUNDLE_EXTENSION bundle
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.4d.${PLUGIN_NAME}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PLUGIN_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PLUGIN_VERSION}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/${PLUGIN_NAME}-test/Plugins"
        LIBRARY_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_SOURCE_DIR}/${PLUGIN_NAME}-test/Plugins"
        LIBRARY_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/${PLUGIN_NAME}-test/Plugins")
    set_source_files_properties(${PLUGIN_RESOURCES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    find_library(COREGRAPHICS_FRAMEWORK CoreGraphics REQUIRED)
    target_link_libraries(${PLUGIN_NAME} PRIVATE "${COREGRAPHICS_FRAMEWORK}")
    # Export only the entry point: keep the static libpq/OpenSSL symbols private.
    target_link_options(${PLUGIN_NAME} PRIVATE "LINKER:-exported_symbol,_FourDPackex")
    set(PGSQL_HAVE_PLUGIN ON)
elseif(WIN32)
    add_library(${PLUGIN_NAME} SHARED ${ADAPTER_SOURCES} "${SDK_DIR}/4DPluginAPI.c")
    set(PLUGIN_OUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/${PLUGIN_NAME}-test/Plugins/${PLUGIN_NAME}/Contents/Windows64")
    set(RESOURCE_OUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/${PLUGIN_NAME}-test/Plugins/${PLUGIN_NAME}/Contents/Resources")
    set_target_properties(${PLUGIN_NAME} PROPERTIES
        SUFFIX ".4DX"
        LINK_FLAGS "/DEF:\"${SDK_DIR}/4DPluginAPI.def\""
        RUNTIME_OUTPUT_DIRECTORY "${PLUGIN_OUT_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${PLUGIN_OUT_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${PLUGIN_OUT_DIR}")
    add_custom_command(TARGET ${PLUGIN_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${RESOURCE_OUT_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/manifest.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/constants.xlf" "${RESOURCE_OUT_DIR}")
    set(PGSQL_HAVE_PLUGIN ON)
else()
    message(STATUS "4D plug-ins exist for macOS and Windows only; building the core and tests")
    set(PGSQL_HAVE_PLUGIN OFF)
endif()

if(PGSQL_HAVE_PLUGIN)
    target_include_directories(${PLUGIN_NAME} PRIVATE "${SDK_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
    set_source_files_properties("${SDK_DIR}/4DPluginAPI.c" PROPERTIES LANGUAGE CXX)
    target_compile_definitions(${PLUGIN_NAME} PRIVATE UNICODE _UNICODE)
    target_link_libraries(${PLUGIN_NAME} PRIVATE pgsql_core)
    if(MSVC)
        target_compile_options(${PLUGIN_NAME} PRIVATE /utf-8)
    endif()
endif()

# ---------------------------------------------------------------- tests
if(PGSQL_BUILD_TESTS)
    enable_testing()
    set(_pgsql_test_flags)
    if(PGSQL_SANITIZE AND NOT MSVC)
        set(_pgsql_test_flags -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_compile_options(pgsql_core PRIVATE ${_pgsql_test_flags})
    endif()

    function(pgsql_test name)
        add_executable(${name} ${ARGN})
        target_link_libraries(${name} PRIVATE pgsql_core)
        if(_pgsql_test_flags)
            target_compile_options(${name} PRIVATE ${_pgsql_test_flags})
            target_link_options(${name} PRIVATE ${_pgsql_test_flags})
        endif()
        if(MSVC)
            target_compile_options(${name} PRIVATE /utf-8)
        endif()
        add_test(NAME ${name} COMMAND ${name})
        # Integration parts exit 77 when PGSQL_TEST_CONNINFO is not set.
        set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77
            ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")
    endfunction()

    pgsql_test(pgsql_unit_tests tests/unit/unit_tests.cpp)
    pgsql_test(pgsql_integration_tests tests/integration/engine_tests.cpp)

    # Adapter tests: the real command handlers and PluginMain against a 4D
    # runtime test double (tests/fakehost), without 4DPluginAPI.c.
    if(APPLE OR WIN32)
        set(_pgsql_test_sdk "${SDK_DIR}")
    else()
        # The SDK headers only know macOS and Windows; for this Linux test
        # build, copy them and select the 64-bit macOS type definitions
        # (LP64, same sizes as Linux x86_64/arm64).
        set(_pgsql_test_sdk "${CMAKE_CURRENT_BINARY_DIR}/sdk-linux")
        foreach(_h 4DPluginAPI.h EntryPoints.h PrivateTypes.h PublicTypes.h)
            configure_file("${SDK_DIR}/${_h}" "${_pgsql_test_sdk}/${_h}" COPYONLY)
        endforeach()
        file(READ "${SDK_DIR}/Flags.h" _flags)
        string(REPLACE "#error \"architecture not supported\""
            "#define VERSIONWIN 0\n\t#define VERSIONMAC 1\n\t#undef PA_64BITS_ARCHITECTURE\n\t#define PA_64BITS_ARCHITECTURE __LP64__"
            _flags "${_flags}")
        file(WRITE "${_pgsql_test_sdk}/Flags.h" "${_flags}")
    endif()
    pgsql_test(pgsql_adapter_tests
        tests/fakehost/adapter_tests.cpp
        tests/fakehost/fake4d.cpp
        tests/fakehost/fake4d.h
        ${ADAPTER_SOURCES})
    target_include_directories(pgsql_adapter_tests PRIVATE "${_pgsql_test_sdk}" "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(pgsql_adapter_tests PRIVATE
        PGSQL_MANIFEST_PATH="${CMAKE_CURRENT_SOURCE_DIR}/manifest.json"
        PGSQL_CONSTANTS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/constants.xlf")
endif()
