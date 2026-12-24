# ckplots tests: fuzz targets for diagram sources and for chart data
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
#
# The same two targets run in two ways:
#
#   * as a test, under any compiler: driver.cpp mutates the seeds a fixed
#     number of times with a fixed recipe, so every machine tries the same
#     inputs and a failure can be repeated;
#   * with -DCKPLOTS_BUILD_FUZZERS=ON and Clang, under libFuzzer, which looks
#     for new paths for as long as it is given:
#       ckplots_fuzz_diagram -max_total_time=600 corpus tests/fuzz/seeds
foreach(_target diagram chart)
    if(CKPLOTS_BUILD_TESTS)
        add_executable(ckplots_smoke_${_target} fuzz_${_target}.cpp driver.cpp
            ../bounds/work_count.cpp)
        target_include_directories(ckplots_smoke_${_target} PRIVATE ${PROJECT_SOURCE_DIR}/tests)
        target_link_libraries(ckplots_smoke_${_target} PRIVATE ckplots_counted)
        ckplots_target(ckplots_smoke_${_target})
        if(MSVC)
            target_compile_definitions(ckplots_smoke_${_target} PRIVATE _CRT_SECURE_NO_WARNINGS)
        endif()
        add_test(NAME ckplots_smoke_${_target}
                 COMMAND ckplots_smoke_${_target} 1500 ${CMAKE_CURRENT_SOURCE_DIR}/seeds)
        set_tests_properties(ckplots_smoke_${_target} PROPERTIES TIMEOUT 1800) # for a hang only
    endif()
    if(CKPLOTS_BUILD_FUZZERS)
        add_executable(ckplots_fuzz_${_target} fuzz_${_target}.cpp)
        target_include_directories(ckplots_fuzz_${_target} PRIVATE ${PROJECT_SOURCE_DIR}/tests)
        target_link_libraries(ckplots_fuzz_${_target} PRIVATE ckplots::ckplots)
        ckplots_target(ckplots_fuzz_${_target})
        # The libraries need the coverage hooks too: configure with
        # -DCMAKE_CXX_FLAGS=-fsanitize=fuzzer-no-link,address,undefined.
        target_link_options(ckplots_fuzz_${_target} PRIVATE -fsanitize=fuzzer)
    endif()
endforeach()
