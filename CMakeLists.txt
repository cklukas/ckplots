# ckplots — deterministic charts and Mermaid-compatible diagrams as SVG
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.20)
project(ckplots VERSION 0.1.2 LANGUAGES CXX)

# Use as a subproject (add_subdirectory) or install and find_package(ckplots).
# The libraries need a C++20 compiler and the standard library only.
# PROJECT_IS_TOP_LEVEL says the same from CMake 3.21 on; under 3.20 it is empty
# and would leave the tests and the install rules out of a build of ckplots
# itself.
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(_ckplots_top_level ON)
else()
    set(_ckplots_top_level OFF)
endif()
option(CKPLOTS_BUILD_TESTS "Build the ckplots test suite" ${_ckplots_top_level})
option(CKPLOTS_BUILD_EXAMPLES "Build the example programs" ${_ckplots_top_level})
option(CKPLOTS_BUILD_FUZZERS "Build the libFuzzer targets (needs Clang)" OFF)
option(CKPLOTS_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ${_ckplots_top_level})
option(CKPLOTS_INSTALL "Generate the install and export rules" ${_ckplots_top_level})

include(GNUInstallDirs)
include(cmake/CkplotsSettings.cmake)

add_subdirectory(base)
add_subdirectory(cplot)
add_subdirectory(cdiagram)

add_library(ckplots INTERFACE)
add_library(ckplots::ckplots ALIAS ckplots)
target_link_libraries(ckplots INTERFACE ckplots::cdiagram ckplots::cplot ckplots::base)

if(CKPLOTS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
if(CKPLOTS_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()
if(CKPLOTS_BUILD_TESTS OR CKPLOTS_BUILD_FUZZERS)
    add_subdirectory(tests/fuzz)
endif()

if(CKPLOTS_INSTALL)
    include(CMakePackageConfigHelpers)
    install(TARGETS ckplots ckplots_base ckplots_cplot ckplots_cdiagram
            EXPORT ckplotsTargets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
            INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(DIRECTORY base/include/ cplot/include/ cdiagram/include/
            DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(EXPORT ckplotsTargets NAMESPACE ckplots::
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ckplots)
    configure_package_config_file(cmake/ckplotsConfig.cmake.in
            ${CMAKE_CURRENT_BINARY_DIR}/ckplotsConfig.cmake
            INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ckplots)
    write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/ckplotsConfigVersion.cmake
            COMPATIBILITY SameMinorVersion)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/ckplotsConfig.cmake
                  ${CMAKE_CURRENT_BINARY_DIR}/ckplotsConfigVersion.cmake
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ckplots)
endif()
