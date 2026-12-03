# ckplots tests: parsers, layout, geometry, diagnostics and byte-exact SVG goldens
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
file(GLOB _ckplots_test_sources CONFIGURE_DEPENDS *.cpp)
add_executable(ckplots_tests ${_ckplots_test_sources})
target_include_directories(ckplots_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/cdiagram/src)
target_link_libraries(ckplots_tests PRIVATE ckplots::ckplots)
ckplots_target(ckplots_tests)
add_test(NAME ckplots COMMAND ckplots_tests)
# MICROTEST_TRACE names each case before it runs, so a crash (which skips the
# summary line) still shows in --output-on-failure which case it was.
set_tests_properties(ckplots PROPERTIES
    ENVIRONMENT "CDIAGRAM_GOLDEN_DIR=${CMAKE_CURRENT_SOURCE_DIR}/golden;MICROTEST_TRACE=1")
