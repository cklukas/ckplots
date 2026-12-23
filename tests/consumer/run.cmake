# ckplots tests: build the consumer project against ckplots and run it
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
#
#   cmake -DMODE=find_package     -DCKPLOTS_BINARY=<build tree> ... -P run.cmake
#   cmake -DMODE=add_subdirectory -DCKPLOTS_SOURCE=<checkout>  ... -P run.cmake
#
# WORK is a folder of its own that is removed first; BUILD=OFF only configures.
# CONFIG, GENERATOR, CXX_COMPILER and CXX_FLAGS are optional.
cmake_minimum_required(VERSION 3.20)

function(run)
    execute_process(COMMAND ${ARGV} RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "failed (${status}): ${ARGV}")
    endif()
endfunction()

if(NOT WORK)
    message(FATAL_ERROR "WORK names the folder to build in")
endif()
if(NOT CONFIG)
    set(CONFIG Release)
endif()
if(NOT DEFINED BUILD)
    set(BUILD ON)
endif()
set(options -DCMAKE_BUILD_TYPE=${CONFIG} -DCMAKE_TRY_COMPILE_CONFIGURATION=${CONFIG})
if(GENERATOR)
    list(APPEND options -G ${GENERATOR})
endif()
if(CXX_COMPILER)
    list(APPEND options -DCMAKE_CXX_COMPILER=${CXX_COMPILER})
endif()
if(CXX_FLAGS)
    list(APPEND options "-DCMAKE_CXX_FLAGS=${CXX_FLAGS}")
endif()

file(REMOVE_RECURSE "${WORK}")
if(MODE STREQUAL "find_package")
    run(${CMAKE_COMMAND} --install ${CKPLOTS_BINARY} --config ${CONFIG} --prefix ${WORK}/prefix)
    list(APPEND options -DCMAKE_PREFIX_PATH=${WORK}/prefix)
elseif(MODE STREQUAL "add_subdirectory")
    list(APPEND options -DCKPLOTS_SOURCE=${CKPLOTS_SOURCE})
else()
    message(FATAL_ERROR "MODE is find_package or add_subdirectory, not '${MODE}'")
endif()

run(${CMAKE_COMMAND} -S ${CMAKE_CURRENT_LIST_DIR} -B ${WORK}/build ${options})
if(BUILD)
    run(${CMAKE_COMMAND} --build ${WORK}/build --config ${CONFIG} --parallel 4)
    find_program(program NAMES consumer NO_DEFAULT_PATH
                 PATHS ${WORK}/build ${WORK}/build/${CONFIG} REQUIRED)
    run(${program})
endif()
