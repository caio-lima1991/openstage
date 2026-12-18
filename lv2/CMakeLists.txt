include(GNUInstallDirs)

# ---------------------------------------------------------------------------
# LV2 bundle
#
# The plugin URI and the SFZ path parameter URI are configurable at configure
# time.  The module is linked against a static copy of the core engine so the
# generated openstage.lv2 bundle is self-contained with respect to OpenStage
# (only the usual third-party libraries such as sfizz remain external).
# ---------------------------------------------------------------------------

set(OPENSTAGE_LV2_URI
    "https://openstage.audio/plugins/openstage"
    CACHE STRING "URI of the OpenStage LV2 plugin")
set(OPENSTAGE_LV2_SFZ_URI "${OPENSTAGE_LV2_URI}#sfzPath")

set(OPENSTAGE_LV2_BUNDLE_NAME "openstage.lv2")
set(OPENSTAGE_LV2_PLUGIN_NAME "openstage")
set(OPENSTAGE_LV2_BINARY
    "${OPENSTAGE_LV2_PLUGIN_NAME}${CMAKE_SHARED_MODULE_SUFFIX}")

set(OPENSTAGE_LV2_BUNDLE_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/${OPENSTAGE_LV2_BUNDLE_NAME}")

set(OPENSTAGE_LV2_INSTALL_DIR
    "${CMAKE_INSTALL_LIBDIR}/lv2"
    CACHE PATH "Directory where the openstage.lv2 bundle is installed")

find_package(PkgConfig REQUIRED)
pkg_check_modules(OPENSTAGE_LV2_PC REQUIRED IMPORTED_TARGET lv2)
pkg_get_variable(OPENSTAGE_LV2_SPEC_DIR lv2 lv2dir)
pkg_get_variable(OPENSTAGE_LV2_INCLUDE_DIR lv2 includedir)

file(MAKE_DIRECTORY "${OPENSTAGE_LV2_BUNDLE_DIR}")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/manifest.ttl.in"
    "${OPENSTAGE_LV2_BUNDLE_DIR}/manifest.ttl"
    @ONLY
)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/openstage.ttl.in"
    "${OPENSTAGE_LV2_BUNDLE_DIR}/openstage.ttl"
    @ONLY
)

add_library(openstage_lv2 MODULE
    lv2_plugin.cpp
)
target_compile_features(openstage_lv2 PRIVATE cxx_std_20)
target_include_directories(openstage_lv2 PRIVATE
    "${OPENSTAGE_LV2_INCLUDE_DIR}"
)
target_compile_definitions(openstage_lv2 PRIVATE
    OPENSTAGE_LV2_URI="${OPENSTAGE_LV2_URI}"
)
target_link_libraries(openstage_lv2 PRIVATE
    openstage::core_static
    openstage_warnings
    PkgConfig::OPENSTAGE_LV2_PC
)
if(OPENSTAGE_ENABLE_SANITIZERS)
    target_link_libraries(openstage_lv2 PRIVATE openstage_sanitizers)
endif()

# The static core defines its C ABI entry points with default visibility.
# Hide everything that comes from static libraries so the module exports only
# the LV2 descriptor entry point.
if(UNIX AND NOT APPLE)
    target_link_options(openstage_lv2 PRIVATE "-Wl,--exclude-libs,ALL")
endif()

set_target_properties(openstage_lv2 PROPERTIES
    PREFIX ""
    OUTPUT_NAME "${OPENSTAGE_LV2_PLUGIN_NAME}"
    LIBRARY_OUTPUT_DIRECTORY "${OPENSTAGE_LV2_BUNDLE_DIR}"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
)

# Convenience target that materialises the complete bundle in the build tree.
add_custom_target(openstage_lv2_bundle DEPENDS
    openstage_lv2
    "${OPENSTAGE_LV2_BUNDLE_DIR}/manifest.ttl"
    "${OPENSTAGE_LV2_BUNDLE_DIR}/openstage.ttl"
)

install(TARGETS openstage_lv2
    LIBRARY DESTINATION
        "${OPENSTAGE_LV2_INSTALL_DIR}/${OPENSTAGE_LV2_BUNDLE_NAME}"
)
install(FILES
    "${OPENSTAGE_LV2_BUNDLE_DIR}/manifest.ttl"
    "${OPENSTAGE_LV2_BUNDLE_DIR}/openstage.ttl"
    DESTINATION
        "${OPENSTAGE_LV2_INSTALL_DIR}/${OPENSTAGE_LV2_BUNDLE_NAME}"
)

if(OPENSTAGE_BUILD_TESTS)
    find_program(OPENSTAGE_LV2LINT_EXECUTABLE lv2lint)
    if(OPENSTAGE_LV2LINT_EXECUTABLE)
        add_test(
            NAME openstage.lv2lint
            COMMAND "${OPENSTAGE_LV2LINT_EXECUTABLE}"
                -I "${OPENSTAGE_LV2_BUNDLE_DIR}"
                -E warn
                "${OPENSTAGE_LV2_URI}"
        )
        set(_openstage_lv2lint_env
            "LV2_PATH=${OPENSTAGE_LV2_SPEC_DIR}:$ENV{LV2_PATH}")
        if(OPENSTAGE_ENABLE_SANITIZERS)
            # lv2lint is a non-instrumented executable that dlopens the
            # sanitizer-built plugin module. Preload the ASan runtime so the
            # module's instrumentation symbols resolve. Leak checking is
            # disabled here because lv2lint/lilv itself retains allocations
            # at exit; the engine tests run with full leak detection enabled.
            set(_openstage_sanitizer_preload "")
            foreach(_candidate
                    libclang_rt.asan-x86_64.so
                    libclang_rt.asan-aarch64.so
                    libasan.so)
                execute_process(
                    COMMAND "${CMAKE_C_COMPILER}"
                        "-print-file-name=${_candidate}"
                    OUTPUT_VARIABLE _openstage_sanitizer_path
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET)
                if(IS_ABSOLUTE "${_openstage_sanitizer_path}"
                   AND EXISTS "${_openstage_sanitizer_path}")
                    list(APPEND _openstage_sanitizer_preload
                        "${_openstage_sanitizer_path}")
                endif()
            endforeach()
            if(_openstage_sanitizer_preload)
                list(JOIN _openstage_sanitizer_preload ":" _preload)
                list(APPEND _openstage_lv2lint_env
                    "LD_PRELOAD=${_preload}"
                    "ASAN_OPTIONS=detect_leaks=0")
            else()
                message(STATUS
                    "openstage: ASan runtime not found; lv2lint may fail to "
                    "load the sanitizer-built module")
            endif()
        endif()
        set_tests_properties(openstage.lv2lint PROPERTIES
            ENVIRONMENT "${_openstage_lv2lint_env}"
        )
    else()
        message(STATUS
            "openstage: lv2lint not found; LV2 validation test disabled")
    endif()
endif()
