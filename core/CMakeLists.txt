include(GNUInstallDirs)

option(OPENSTAGE_BUILD_SHARED_CORE
       "Build the shared openstage core library (libopenstage.so)" ON)
if(OPENSTAGE_BUILD_TESTS AND NOT OPENSTAGE_BUILD_SHARED_CORE)
    message(FATAL_ERROR
        "OPENSTAGE_BUILD_TESTS requires OPENSTAGE_BUILD_SHARED_CORE")
endif()

# Optimization flags for OpenStage's own targets on optimized single-config
# builds (Release/RelWithDebInfo). Do not use -ffast-math: the core relies on
# std::isfinite() to sanitize NaN/Inf.
function(openstage_enable_release_optimizations target)
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" OR
       CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE
            $<$<CONFIG:Release,RelWithDebInfo>:-O3>
            $<$<CONFIG:Release,RelWithDebInfo>:-fno-math-errno>
            $<$<CONFIG:Release,RelWithDebInfo>:-fno-trapping-math>
            $<$<CONFIG:Release,RelWithDebInfo>:-ffp-contract=fast>
            $<$<CONFIG:Release,RelWithDebInfo>:-fomit-frame-pointer>
        )
    endif()
endfunction()

# ---------------------------------------------------------------------------
# sfizz dependency (core DSP library only)
#
# Preference order:
#   1. system CMake package (sfizz::sfizz)
#   2. system pkg-config module
#   3. FetchContent from the pinned upstream tag
#
# Third-party GUI clients, JACK, renderer, demos and plugins are disabled.
# ---------------------------------------------------------------------------
set(OPENSTAGE_SFIZZ_TARGET "")

if(NOT OPENSTAGE_FORCE_FETCH_SFIZZ)
    find_package(sfizz 1.2 CONFIG QUIET)
    if(TARGET sfizz::sfizz)
        set(OPENSTAGE_SFIZZ_TARGET sfizz::sfizz)
        message(STATUS "openstage: using system sfizz (CMake package)")
    endif()
endif()

if(NOT OPENSTAGE_SFIZZ_TARGET AND NOT OPENSTAGE_FORCE_FETCH_SFIZZ)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(OPENSTAGE_SFIZZ QUIET sfizz>=1.2)
        if(OPENSTAGE_SFIZZ_FOUND)
            add_library(openstage_sfizz INTERFACE)
            target_include_directories(openstage_sfizz SYSTEM INTERFACE
                ${OPENSTAGE_SFIZZ_INCLUDE_DIRS})
            target_link_directories(openstage_sfizz INTERFACE
                ${OPENSTAGE_SFIZZ_LIBRARY_DIRS})
            # Upstream sfizz.pc currently emits "-llibsfizz" although the
            # actual file is libsfizz.so. Resolve the real file when possible.
            find_library(OPENSTAGE_SFIZZ_LIBRARY
                NAMES sfizz
                PATHS ${OPENSTAGE_SFIZZ_LIBRARY_DIRS}
                NO_DEFAULT_PATH)
            if(OPENSTAGE_SFIZZ_LIBRARY)
                target_link_libraries(openstage_sfizz INTERFACE
                    "${OPENSTAGE_SFIZZ_LIBRARY}")
            else()
                target_link_libraries(openstage_sfizz INTERFACE
                    ${OPENSTAGE_SFIZZ_LIBRARIES})
            endif()
            set(OPENSTAGE_SFIZZ_TARGET openstage_sfizz)
            message(STATUS "openstage: using system sfizz (pkg-config)")
        endif()
    endif()
endif()

if(NOT OPENSTAGE_SFIZZ_TARGET)
    include(FetchContent)

    set(SFIZZ_JACK OFF CACHE BOOL "" FORCE)
    set(SFIZZ_RENDER OFF CACHE BOOL "" FORCE)
    set(SFIZZ_TESTS OFF CACHE BOOL "" FORCE)
    set(SFIZZ_DEMOS OFF CACHE BOOL "" FORCE)
    set(SFIZZ_DEVTOOLS OFF CACHE BOOL "" FORCE)
    set(SFIZZ_BENCHMARKS OFF CACHE BOOL "" FORCE)
    set(SFIZZ_SHARED OFF CACHE BOOL "" FORCE)
    set(SFIZZ_USE_SNDFILE OFF CACHE BOOL "" FORCE)
    set(ENABLE_LTO OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(sfizz
        GIT_REPOSITORY https://github.com/sfztools/sfizz.git
        GIT_TAG 1.2.3
        GIT_SHALLOW TRUE
        GIT_SUBMODULES_RECURSE TRUE
    )
    # sfizz 1.2.3 targets C++14/17 and its vendored abseil/atomic_queue
    # break under C++20 (char8_t u8 literals, template-prefixed names).
    # openstage itself uses C++20 via target_compile_features, so compile
    # only the fetched third-party tree at C++17. Its bundled st_audiofile
    # also needs POSIX extensions (ftello/fileno) in strict C mode.
    #
    # sfizz's cmake/SfizzConfig.cmake does
    #   set(CMAKE_CXX_STANDARD 14 CACHE STRING "C++ standard to be used")
    # which creates a cache entry and, under CMake 3.20's CMP0126 OLD
    # behavior, discards the normal CMAKE_CXX_STANDARD=17 set here. That
    # compiles sfizz as C++14 and breaks C++17 hex float literals such as
    # 0x1.fffffep-1 in Voice.cpp with GCC. Pre-seed the cache entry so
    # sfizz's unforced set(CACHE) keeps 17, then restore the previous cache
    # state after configuring sfizz.
    set(_openstage_cxx_standard "${CMAKE_CXX_STANDARD}")
    set(_openstage_c_extensions "${CMAKE_C_EXTENSIONS}")
    set(_openstage_cxx_flags "${CMAKE_CXX_FLAGS}")
    if(DEFINED CACHE{CMAKE_CXX_STANDARD})
        set(_openstage_cxx_standard_was_cached TRUE)
        set(_openstage_cached_cxx_standard "$CACHE{CMAKE_CXX_STANDARD}")
    else()
        set(_openstage_cxx_standard_was_cached FALSE)
    endif()
    set(CMAKE_CXX_STANDARD 17 CACHE STRING "C++ standard to be used" FORCE)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_C_EXTENSIONS ON)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        # Clang >= 20 rejects this legacy pattern in the vendored
        # atomic_queue headers. Newer upstream versions no longer need it.
        string(APPEND CMAKE_CXX_FLAGS
            " -Wno-missing-template-arg-list-after-template-kw")
    endif()
    FetchContent_MakeAvailable(sfizz)
    if(_openstage_cxx_standard_was_cached)
        set(CMAKE_CXX_STANDARD "${_openstage_cached_cxx_standard}"
            CACHE STRING "C++ standard to be used" FORCE)
    else()
        unset(CMAKE_CXX_STANDARD CACHE)
    endif()
    set(CMAKE_CXX_STANDARD "${_openstage_cxx_standard}")
    set(CMAKE_C_EXTENSIONS "${_openstage_c_extensions}")
    set(CMAKE_CXX_FLAGS "${_openstage_cxx_flags}")

    if(TARGET sfizz::sfizz)
        set(OPENSTAGE_SFIZZ_TARGET sfizz::sfizz)
        message(STATUS "openstage: using sfizz from FetchContent (tag 1.2.3)")
    else()
        message(FATAL_ERROR
            "sfizz was fetched but the sfizz::sfizz target is missing")
    endif()
endif()

# ---------------------------------------------------------------------------
# setBfree organ DSP
#
# The vendored minimal DSP tree lives in third_party/setBfree.  When
# OPENSTAGE_FORCE_FETCH_SETBFREE is enabled the exact upstream revision is
# fetched instead.  Only the policy-free DSP C sources are compiled; the
# standalone application, MIDI parser and GUI are not built.
# ---------------------------------------------------------------------------
set(OPENSTAGE_SETBFREE_DIR "")
if(OPENSTAGE_FORCE_FETCH_SETBFREE)
    include(FetchContent)
    FetchContent_Declare(setbfree
        GIT_REPOSITORY https://github.com/pantherb/setBfree.git
        GIT_TAG 2f41983b5b535bda9b1b1db38a06da29d50ff557
        GIT_SHALLOW FALSE
        # Only the DSP sources are needed; point MakeAvailable at a
        # non-existent subdirectory so upstream's JACK/GUI CMake project is
        # never added to this build.
        SOURCE_SUBDIR openstage-dsp-only
    )
    FetchContent_MakeAvailable(setbfree)
    set(OPENSTAGE_SETBFREE_DIR "${setbfree_SOURCE_DIR}")
    message(STATUS "openstage: using setBfree from FetchContent")
else()
    set(OPENSTAGE_SETBFREE_DIR
        "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/setBfree")
    if(NOT EXISTS "${OPENSTAGE_SETBFREE_DIR}/src/tonegen.c")
        message(FATAL_ERROR
            "vendored setBfree DSP sources are missing at "
            "${OPENSTAGE_SETBFREE_DIR}")
    endif()
    message(STATUS "openstage: using vendored setBfree DSP sources")
endif()

add_library(openstage_setbfree STATIC
    src/setbfree_shim.c
    "${OPENSTAGE_SETBFREE_DIR}/src/tonegen.c"
    "${OPENSTAGE_SETBFREE_DIR}/src/vibrato.c"
    "${OPENSTAGE_SETBFREE_DIR}/b_whirl/whirl.c"
    "${OPENSTAGE_SETBFREE_DIR}/b_whirl/eqcomp.c"
    "${OPENSTAGE_SETBFREE_DIR}/b_reverb/reverb.c"
    "${OPENSTAGE_SETBFREE_DIR}/b_overdrive/overdrive.c"
)
set_target_properties(openstage_setbfree PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden
)
openstage_enable_release_optimizations(openstage_setbfree)
target_include_directories(openstage_setbfree PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${OPENSTAGE_SETBFREE_DIR}/src"
    "${OPENSTAGE_SETBFREE_DIR}/b_whirl"
    "${OPENSTAGE_SETBFREE_DIR}/b_reverb"
    "${OPENSTAGE_SETBFREE_DIR}/b_overdrive"
)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(openstage_setbfree PRIVATE
        $<$<COMPILE_LANGUAGE:C>:-w>)
    set_source_files_properties(
        "${OPENSTAGE_SETBFREE_DIR}/src/tonegen.c"
        PROPERTIES COMPILE_OPTIONS
        "-Drand=openstage_setbfree_rand;-include;${CMAKE_CURRENT_SOURCE_DIR}/src/setbfree_shim.h"
    )
endif()

if(OPENSTAGE_BUILD_SHARED_CORE)
    add_library(openstage_core SHARED
        src/engine.cpp
        src/fx_rack.cpp
        src/slot_organ.cpp
        src/slot_piano.cpp
        src/slot_synth.cpp
    )
    add_library(openstage::core ALIAS openstage_core)

    target_compile_features(openstage_core PUBLIC cxx_std_20)
    target_include_directories(openstage_core
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_include_directories(openstage_core PRIVATE
        "${OPENSTAGE_SETBFREE_DIR}/src"
        "${OPENSTAGE_SETBFREE_DIR}/b_whirl"
        "${OPENSTAGE_SETBFREE_DIR}/b_reverb"
        "${OPENSTAGE_SETBFREE_DIR}/b_overdrive"
    )
    target_link_libraries(openstage_core PRIVATE
        openstage_warnings
        openstage_setbfree
        ${OPENSTAGE_SFIZZ_TARGET}
    )
    if(OPENSTAGE_ENABLE_SANITIZERS)
        target_link_libraries(openstage_core PRIVATE openstage_sanitizers)
    endif()

    set_target_properties(openstage_core PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
        VERSION ${PROJECT_VERSION}
        SOVERSION 0
        OUTPUT_NAME openstage
    )

    if(MSVC)
        target_compile_definitions(openstage_core PRIVATE OPENSTAGE_BUILD_SHARED)
    endif()
    openstage_enable_release_optimizations(openstage_core)
endif()

# Static core for embedding into self-contained plugin bundles (LV2, VST3, ...).
# EXCLUDE_FROM_ALL keeps it out of the default build unless a plugin uses it.
add_library(openstage_core_static STATIC EXCLUDE_FROM_ALL
    src/engine.cpp
    src/fx_rack.cpp
    src/slot_organ.cpp
    src/slot_piano.cpp
    src/slot_synth.cpp
)
add_library(openstage::core_static ALIAS openstage_core_static)

target_compile_features(openstage_core_static PUBLIC cxx_std_20)
target_include_directories(openstage_core_static
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_include_directories(openstage_core_static PRIVATE
    "${OPENSTAGE_SETBFREE_DIR}/src"
    "${OPENSTAGE_SETBFREE_DIR}/b_whirl"
    "${OPENSTAGE_SETBFREE_DIR}/b_reverb"
    "${OPENSTAGE_SETBFREE_DIR}/b_overdrive"
)
target_link_libraries(openstage_core_static PRIVATE
    openstage_warnings
    openstage_setbfree
    ${OPENSTAGE_SFIZZ_TARGET}
)
if(OPENSTAGE_ENABLE_SANITIZERS)
    target_link_libraries(openstage_core_static PRIVATE openstage_sanitizers)
endif()

set_target_properties(openstage_core_static PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
)
openstage_enable_release_optimizations(openstage_core_static)

if(OPENSTAGE_BUILD_SHARED_CORE)
    install(TARGETS openstage_core
        EXPORT openstageTargets
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
endif()
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
if(OPENSTAGE_BUILD_SHARED_CORE)
    install(EXPORT openstageTargets
        FILE openstageTargets.cmake
        NAMESPACE openstage::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/openstage
    )
endif()

if(OPENSTAGE_BUILD_TESTS)
    find_package(Threads REQUIRED)

    add_executable(openstage_test_engine_rt
        tests/test_engine_rt.cpp
    )
    target_link_libraries(openstage_test_engine_rt PRIVATE
        openstage::core
        openstage_warnings
        Threads::Threads
    )
    target_include_directories(openstage_test_engine_rt PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    if(OPENSTAGE_ENABLE_SANITIZERS)
        target_link_libraries(openstage_test_engine_rt PRIVATE
            openstage_sanitizers)
    endif()
    add_test(NAME openstage.engine_rt COMMAND openstage_test_engine_rt)

    add_executable(openstage_test_slot_piano
        tests/test_slot_piano.cpp
    )
    target_link_libraries(openstage_test_slot_piano PRIVATE
        openstage::core
        openstage_warnings
        Threads::Threads
    )
    target_include_directories(openstage_test_slot_piano PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_compile_definitions(openstage_test_slot_piano PRIVATE
        OPENSTAGE_TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
    )
    if(OPENSTAGE_ENABLE_SANITIZERS)
        target_link_libraries(openstage_test_slot_piano PRIVATE
            openstage_sanitizers)
    endif()
    add_test(NAME openstage.slot_piano COMMAND openstage_test_slot_piano)

    add_executable(openstage_test_slots_organ_synth
        tests/test_slots_organ_synth.cpp
    )
    target_link_libraries(openstage_test_slots_organ_synth PRIVATE
        openstage::core
        openstage_warnings
        Threads::Threads
    )
    target_include_directories(openstage_test_slots_organ_synth PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    if(OPENSTAGE_ENABLE_SANITIZERS)
        target_link_libraries(openstage_test_slots_organ_synth PRIVATE
            openstage_sanitizers)
    endif()
    add_test(NAME openstage.slots_organ_synth
             COMMAND openstage_test_slots_organ_synth)

    add_executable(openstage_test_fx_rack
        tests/test_fx_rack.cpp
    )
    target_link_libraries(openstage_test_fx_rack PRIVATE
        openstage::core_static
        openstage_warnings
        Threads::Threads
    )
    target_include_directories(openstage_test_fx_rack PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    if(OPENSTAGE_ENABLE_SANITIZERS)
        target_link_libraries(openstage_test_fx_rack PRIVATE
            openstage_sanitizers)
    endif()
    add_test(NAME openstage.fx_rack COMMAND openstage_test_fx_rack)

    add_executable(openstage_test_header_c11
        tests/test_header_c11.c
    )
    target_include_directories(openstage_test_header_c11 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(openstage_test_header_c11 PRIVATE
        openstage_warnings
    )
    if(OPENSTAGE_ENABLE_SANITIZERS)
        target_link_libraries(openstage_test_header_c11 PRIVATE
            openstage_sanitizers)
    endif()
    add_test(NAME openstage.header_c11 COMMAND openstage_test_header_c11)
endif()
