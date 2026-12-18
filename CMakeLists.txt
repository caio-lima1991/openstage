cmake_minimum_required(VERSION 3.20)

project(
    openstage
    VERSION 0.1.0
    DESCRIPTION "Open-source stage keyboard and DSP engine"
    LANGUAGES C CXX
)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

option(OPENSTAGE_ENABLE_SANITIZERS
       "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(OPENSTAGE_BUILD_TESTS "Build the openstage test suite" ON)
option(OPENSTAGE_BUILD_LV2 "Build the OpenStage LV2 plugin bundle" ON)
option(OPENSTAGE_FORCE_FETCH_SFIZZ
       "Build sfizz from source instead of using a system installation" OFF)
option(OPENSTAGE_FORCE_FETCH_SETBFREE
       "Fetch setBfree DSP sources instead of using the vendored copy" OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_library(openstage_warnings INTERFACE)
    target_compile_options(openstage_warnings INTERFACE
        -Wall -Wextra -Wpedantic)
elseif(MSVC)
    add_library(openstage_warnings INTERFACE)
    target_compile_options(openstage_warnings INTERFACE /W4 /permissive-)
else()
    add_library(openstage_warnings INTERFACE)
endif()

# Sanitizer flags are attached to our own targets through an interface
# library. Third-party targets (notably sfizz) must not inherit them.
add_library(openstage_sanitizers INTERFACE)
if(OPENSTAGE_ENABLE_SANITIZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR
            "OPENSTAGE_ENABLE_SANITIZERS requires GCC or Clang")
    endif()
    target_compile_options(openstage_sanitizers INTERFACE
        -fsanitize=address,undefined
        -fno-omit-frame-pointer
        -fno-sanitize-recover=all
    )
    target_link_options(openstage_sanitizers INTERFACE
        -fsanitize=address,undefined
    )
endif()

if(OPENSTAGE_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(core)

if(OPENSTAGE_BUILD_LV2)
    add_subdirectory(lv2)
endif()
