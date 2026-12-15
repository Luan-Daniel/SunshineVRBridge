cmake_minimum_required(VERSION 3.25)

project(sunshineVRbridge
    VERSION 0.1.0
    DESCRIPTION "Pose bridge between moonlightVRmod / SlimeVR-protocol clients and SteamVR"
    LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(SVB_BUILD_TESTS "Build unit tests (needs cmocka)" ON)
option(SVB_BUILD_FUZZERS "Build libFuzzer targets (clang only)" OFF)
option(SVB_BUILD_TOOLS "Build developer tools (client simulator, pose mark tool)" ON)
option(SVB_BUILD_DRIVER "Build the SteamVR driver (C++ layer)" ON)
option(SVB_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(SVB_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(SvbCompilerOptions)

add_subdirectory(core)
add_subdirectory(bridge)
add_subdirectory(driver)

if(SVB_BUILD_TOOLS)
    add_subdirectory(tools)
endif()

if(SVB_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(SVB_BUILD_FUZZERS)
    add_subdirectory(fuzz)
endif()
