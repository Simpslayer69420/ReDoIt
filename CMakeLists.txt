cmake_minimum_required(VERSION 3.25)

# Hook vcpkg automatically if VCPKG_ROOT is set and no toolchain file was supplied.
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE
   AND DEFINED ENV{VCPKG_ROOT}
   AND EXISTS "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
        CACHE STRING "vcpkg toolchain file")
endif()

project(redoit VERSION 0.1.0 LANGUAGES CXX)

# Enforce C++20 cleanly across all targets without compiler-specific extensions.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Build options
option(REDOIT_BUILD_TESTS "Build unit and integration tests" ON)
option(REDOIT_BUILD_FUZZERS "Build libFuzzer harnesses (requires Clang)" OFF)
option(REDOIT_BUILD_APPS "Build native relay and CLI applications" ON)
option(REDOIT_BUILD_DESKTOP "Build Qt 6 desktop client if Qt6 Widgets is available" ON)
option(REDOIT_BUILD_WASM "Build Emscripten WASM bindings" OFF)
option(REDOIT_ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(REDOIT_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)
option(REDOIT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors (-Werror)" ON)

# Shared CMake modules (warnings, sanitizers, fuzzing)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)
include(Sanitizers)
include(Fuzzing)

if(REDOIT_BUILD_TESTS)
    enable_testing()
    find_package(GTest CONFIG REQUIRED)
    include(GoogleTest)
endif()

# Core libraries
find_package(OpenSSL REQUIRED)
find_package(Threads REQUIRED)
add_subdirectory(libs/protocol-core)
add_subdirectory(libs/sync)

# Native applications
if(REDOIT_BUILD_APPS AND NOT EMSCRIPTEN)
    find_package(SQLite3 REQUIRED)
    add_subdirectory(apps/relay)
    add_subdirectory(apps/cli-client)
    if(REDOIT_BUILD_DESKTOP)
        find_package(Qt6 COMPONENTS Widgets QUIET)
        if(Qt6Widgets_FOUND)
            add_subdirectory(apps/desktop)
        else()
            message(STATUS "Qt6 Widgets not found; skipping redoit-desktop")
        endif()
    endif()
endif()

# Browser WASM bindings
if(REDOIT_BUILD_WASM OR EMSCRIPTEN)
    add_subdirectory(bindings/wasm)
endif()
