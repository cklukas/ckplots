# ckplots tests: parsers, layout, geometry, diagnostics and byte-exact SVG goldens
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
file(GLOB _ckplots_test_sources CONFIGURE_DEPENDS *.cpp)
add_executable(ckplots_tests ${_ckplots_test_sources})
target_include_directories(ckplots_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/cdiagram/src)
target_compile_definitions(ckplots_tests PRIVATE
    CKPLOTS_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
target_link_libraries(ckplots_tests PRIVATE ckplots::ckplots)
ckplots_target(ckplots_tests)
add_test(NAME ckplots COMMAND ckplots_tests)
# MICROTEST_TRACE names each case before it runs, so a crash (which skips the
# summary line) still shows in --output-on-failure which case it was.
set_tests_properties(ckplots PROPERTIES
    ENVIRONMENT "CDIAGRAM_GOLDEN_DIR=${CMAKE_CURRENT_SOURCE_DIR}/golden;MICROTEST_TRACE=1")

# The tests of the library's limits do not measure time, which depends on the
# machine and on what else it does. They count steps: a second copy of the
# library calls a counter in every branch (bounds/work_count.hpp), optimized
# alike in every build, or a debug build would count twice as many. Microsoft's
# compiler cannot count; there the same inputs run without.
if(MSVC)
    add_library(ckplots_counted INTERFACE)
    target_link_libraries(ckplots_counted INTERFACE ckplots::ckplots)
else()
    add_library(ckplots_counted STATIC)
    foreach(_part ckplots_base ckplots_cplot ckplots_cdiagram)
        get_target_property(_sources ${_part} SOURCES)
        target_sources(ckplots_counted PRIVATE ${_sources})
        target_include_directories(ckplots_counted PUBLIC
            $<TARGET_PROPERTY:${_part},INTERFACE_INCLUDE_DIRECTORIES>)
    endforeach()
    ckplots_target(ckplots_counted)
    target_compile_options(ckplots_counted PRIVATE -O2 -fsanitize-coverage=trace-pc)
    target_compile_definitions(ckplots_counted INTERFACE CKPLOTS_COUNTS_STEPS)
endif()

add_executable(ckplots_bounds_tests bounds/test_bounds.cpp bounds/test_chart_bounds.cpp
    bounds/test_hostile_input.cpp bounds/test_label_bounds.cpp bounds/test_layered_bounds.cpp
    bounds/test_layered_scene.cpp bounds/test_structure_bounds.cpp bounds/test_repeated_text.cpp
    bounds/test_sankey_bounds.cpp
    bounds/work_count.cpp bounds/work_meter.cpp test_main.cpp)
target_include_directories(ckplots_bounds_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/cplot/src ${PROJECT_SOURCE_DIR}/cdiagram/src)
target_link_libraries(ckplots_bounds_tests PRIVATE ckplots_counted)
ckplots_target(ckplots_bounds_tests)
add_test(NAME ckplots_bounds COMMAND ckplots_bounds_tests)
# The timeout is for a hang only, where the steps are not counted.
set_tests_properties(ckplots_bounds PROPERTIES TIMEOUT 1800 ENVIRONMENT "MICROTEST_TRACE=1")

# Every public header compiles on its own and without a warning under the
# stricter settings a caller may use: one source file per header, with nothing
# but the include in it. Building the target is the test.
set(_ckplots_header_checks "")
foreach(_part base cplot cdiagram)
    file(GLOB_RECURSE _headers CONFIGURE_DEPENDS RELATIVE ${PROJECT_SOURCE_DIR}/${_part}/include
         ${PROJECT_SOURCE_DIR}/${_part}/include/*.hpp)
    foreach(_header ${_headers})
        string(MAKE_C_IDENTIFIER "${_header}" _name)
        set(_check ${CMAKE_CURRENT_BINARY_DIR}/headers/${_name}.cpp)
        file(CONFIGURE OUTPUT ${_check} CONTENT "#include <${_header}>\n#include <${_header}>\n")
        list(APPEND _ckplots_header_checks ${_check})
    endforeach()
endforeach()
add_library(ckplots_header_checks OBJECT ${_ckplots_header_checks})
target_link_libraries(ckplots_header_checks PRIVATE ckplots::ckplots)
ckplots_target(ckplots_header_checks)
if(NOT MSVC)
    target_compile_options(ckplots_header_checks PRIVATE -Wconversion -Wshadow)
endif()

# Another project uses the library, once installed and found with
# find_package, once as a subdirectory (configured only: it would build the
# libraries a second time). See tests/consumer.
if(CKPLOTS_INSTALL)
    add_test(NAME ckplots_consumer_installed
             COMMAND ${CMAKE_COMMAND}
                 -DMODE=find_package
                 -DCKPLOTS_SOURCE=${PROJECT_SOURCE_DIR}
                 -DCKPLOTS_BINARY=${PROJECT_BINARY_DIR}
                 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/consumer-installed
                 -DCONFIG=$<CONFIG>
                 -DGENERATOR=${CMAKE_GENERATOR}
                 -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
                 -DCXX_FLAGS=${CMAKE_CXX_FLAGS}
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/consumer/run.cmake)
endif()
add_test(NAME ckplots_consumer_subdirectory
         COMMAND ${CMAKE_COMMAND}
             -DMODE=add_subdirectory
             -DBUILD=OFF
             -DCKPLOTS_SOURCE=${PROJECT_SOURCE_DIR}
             -DWORK=${CMAKE_CURRENT_BINARY_DIR}/consumer-subdirectory
             -DCONFIG=$<CONFIG>
             -DGENERATOR=${CMAKE_GENERATOR}
             -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
             -DCXX_FLAGS=${CMAKE_CXX_FLAGS}
             -P ${CMAKE_CURRENT_SOURCE_DIR}/consumer/run.cmake)

# The tests read their settings with std::getenv, which the Microsoft C
# runtime marks deprecated (C4996) in favour of _dupenv_s; under /WX that
# warning would fail the build. The libraries themselves read no environment.
if(MSVC)
    target_compile_definitions(ckplots_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_definitions(ckplots_bounds_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
