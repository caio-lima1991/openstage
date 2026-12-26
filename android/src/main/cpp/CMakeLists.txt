# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.22.1)

project(openstage_android LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(OPENSTAGE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)

# ---------------------------------------------------------------------------
# openstage core (libsfizz + setBfree + FX rack) for Android.
#
# The system sfizz installed in the Nix dev shell is an x86_64 Linux build,
# so embedded Android builds always fetch the pinned sfizz 1.2.3 source.
# ---------------------------------------------------------------------------
set(OPENSTAGE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(OPENSTAGE_BUILD_LV2 OFF CACHE BOOL "" FORCE)
set(OPENSTAGE_BUILD_SHARED_CORE OFF CACHE BOOL "" FORCE)
set(OPENSTAGE_ENABLE_SANITIZERS OFF CACHE BOOL "" FORCE)
set(OPENSTAGE_FORCE_FETCH_SFIZZ ON CACHE BOOL "" FORCE)
set(OPENSTAGE_FORCE_FETCH_SETBFREE OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

add_subdirectory("${OPENSTAGE_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/openstage-core")

# ---------------------------------------------------------------------------
# Google Oboe (low-latency AAudio/OpenSL ES wrapper), pinned tag.
# ---------------------------------------------------------------------------
include(FetchContent)
set(OBOE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(OBOE_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(OBOE_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(OBOE_BUILD_APPS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    oboe
    GIT_REPOSITORY https://github.com/google/oboe.git
    GIT_TAG 1.11.2
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(oboe)

find_package(Threads REQUIRED)

add_library(openstage_jni SHARED
    audio_engine.cpp
    midi_input.cpp
    openstage_jni.cpp
)

target_compile_features(openstage_jni PRIVATE cxx_std_20)
target_include_directories(openstage_jni PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${OPENSTAGE_ROOT}/core/include"
)
target_compile_options(openstage_jni PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

# Release optimization flags for the JNI target (GCC/Clang, not MSVC).
# Do not use -ffast-math: the core relies on std::isfinite() to sanitize
# NaN/Inf.
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" OR
   CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(openstage_jni PRIVATE
        $<$<CONFIG:Release,RelWithDebInfo>:-O3>
        $<$<CONFIG:Release,RelWithDebInfo>:-fno-math-errno>
        $<$<CONFIG:Release,RelWithDebInfo>:-fno-trapping-math>
        $<$<CONFIG:Release,RelWithDebInfo>:-ffp-contract=fast>
        $<$<CONFIG:Release,RelWithDebInfo>:-fomit-frame-pointer>
    )
endif()

target_link_libraries(openstage_jni PRIVATE
    openstage::core_static
    oboe
    Threads::Threads
    amidi
    android
    log
)

set_target_properties(openstage_jni PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
)
