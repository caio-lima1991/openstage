include(GNUInstallDirs)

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
    set(_openstage_cxx_standard "${CMAKE_CXX_STANDARD}")
    set(_openstage_c_extensions "${CMAKE_C_EXTENSIONS}")
    set(_openstage_cxx_flags "${CMAKE_CXX_FLAGS}")
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_C_EXTENSIONS ON)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        # Clang >= 20 rejects this legacy pattern in the vendored
        # atomic_queue headers. Newer upstream versions no longer need it.
        string(APPEND CMAKE_CXX_FLAGS
            " -Wno-missing-template-arg-list-after-template-kw")
    endif()
    FetchContent_MakeAvailable(sfizz)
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

add_library(openstage_core SHARED
    src/engine.cpp
    src/slot_piano.cpp
)
add_library(openstage::core ALIAS openstage_core)

target_compile_features(openstage_core PUBLIC cxx_std_20)
target_include_directories(openstage_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(openstage_core PRIVATE
    openstage_warnings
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

# Static core for embedding into self-contained plugin bundles (LV2, VST3, ...).
# EXCLUDE_FROM_ALL keeps it out of the default build unless a plugin uses it.
add_library(openstage_core_static STATIC EXCLUDE_FROM_ALL
    src/engine.cpp
    src/slot_piano.cpp
)
add_library(openstage::core_static ALIAS openstage_core_static)

target_compile_features(openstage_core_static PUBLIC cxx_std_20)
target_include_directories(openstage_core_static
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_link_libraries(openstage_core_static PRIVATE
    openstage_warnings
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

install(TARGETS openstage_core
    EXPORT openstageTargets
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT openstageTargets
    FILE openstageTargets.cmake
    NAMESPACE openstage::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/openstage
)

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
