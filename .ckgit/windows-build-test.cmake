# ckplots — Windows CI: configure, build and test with the runner's toolchain
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
#
# Run as `cmake.exe -DCKPLOTS_CI_STEP=<configure|build|test> -P <this file>`
# from the checkout. The Windows runner stages MSVC, the Windows SDK, CMake
# and Ninja and sets up their environment; the job steps are argument lists,
# so no shell is needed. The build tree lives under the job's own TMPDIR,
# with a short name: MSVC fails on paths that are too long, and the runner's
# workspace is already nested deep.
cmake_minimum_required(VERSION 3.20)
if(NOT CMAKE_HOST_WIN32)
    message(FATAL_ERROR "This script builds ckplots on Windows only")
endif()
if("$ENV{TMPDIR}" STREQUAL "" OR NOT IS_ABSOLUTE "$ENV{TMPDIR}")
    message(FATAL_ERROR "The job needs an absolute TMPDIR")
endif()
get_filename_component(source "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
file(TO_CMAKE_PATH "$ENV{TMPDIR}" scratch)
set(build "${scratch}/b")
get_filename_component(cmake_bin "${CMAKE_COMMAND}" DIRECTORY)

function(run)
    execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${source}" RESULT_VARIABLE status)
    if(NOT status STREQUAL "0")
        message(FATAL_ERROR "Command failed (${status}): ${ARGV}")
    endif()
endfunction()

if(CKPLOTS_CI_STEP STREQUAL "configure")
    # Each job starts from a fresh build tree. The compiler checks build in
    # Release too: their Debug default compiles with /Zi, whose PDB server
    # the runner's sandbox does not reach (C1902).
    file(REMOVE_RECURSE "${build}")
    run("${CMAKE_COMMAND}" -S "${source}" -B "${build}" -G Ninja
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_CONFIGURATION=Release
        -DCMAKE_CXX_COMPILER=cl.exe
        -DCKPLOTS_BUILD_TESTS=ON -DCKPLOTS_WARNINGS_AS_ERRORS=ON)
elseif(CKPLOTS_CI_STEP STREQUAL "build")
    # -k 0: report every failing file in one run, not only the first.
    run("${CMAKE_COMMAND}" --build "${build}" --parallel 2 -- -k 0)
elseif(CKPLOTS_CI_STEP STREQUAL "test")
    find_program(ctest_program NAMES ctest.exe HINTS "${cmake_bin}" REQUIRED)
    run("${ctest_program}" --test-dir "${build}" --output-on-failure)
else()
    message(FATAL_ERROR "Set CKPLOTS_CI_STEP to configure, build or test")
endif()
