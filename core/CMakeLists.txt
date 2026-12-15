include(GNUInstallDirs)

add_library(openstage_core SHARED
    src/engine.cpp
)
add_library(openstage::core ALIAS openstage_core)

target_compile_features(openstage_core PUBLIC cxx_std_20)
target_include_directories(openstage_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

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
        Threads::Threads
    )
    target_include_directories(openstage_test_engine_rt PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    add_test(NAME openstage.engine_rt COMMAND openstage_test_engine_rt)

    add_executable(openstage_test_header_c11
        tests/test_header_c11.c
    )
    target_include_directories(openstage_test_header_c11 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    add_test(NAME openstage.header_c11 COMMAND openstage_test_header_c11)
endif()
