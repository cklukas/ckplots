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

# Input bounds run on their own with a short timeout: a lost bound turns a
# refusal into a run of minutes, which should fail here, not stall the suite.
add_executable(ckplots_bounds_tests bounds/test_bounds.cpp bounds/test_structure_bounds.cpp test_main.cpp)
target_include_directories(ckplots_bounds_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ckplots_bounds_tests PRIVATE ckplots::ckplots)
ckplots_target(ckplots_bounds_tests)
add_test(NAME ckplots_bounds COMMAND ckplots_bounds_tests)
set_tests_properties(ckplots_bounds PROPERTIES TIMEOUT 120 ENVIRONMENT "MICROTEST_TRACE=1")

# The tests read their settings with std::getenv, which the Microsoft C
# runtime marks deprecated (C4996) in favour of _dupenv_s; under /WX that
# warning would fail the build. The libraries themselves read no environment.
if(MSVC)
    target_compile_definitions(ckplots_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_definitions(ckplots_bounds_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
