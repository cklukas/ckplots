# ckplots tests: a project that uses the library, the way its README says
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.20)
project(ckplots_consumer LANGUAGES CXX)

if(CKPLOTS_SOURCE)
    add_subdirectory(${CKPLOTS_SOURCE} ckplots)
    # A project that adds the library gets the library, not its tests,
    # examples or install rules.
    foreach(unwanted ckplots_tests ckplots_bounds_tests ckplots_gallery ckplots_fuzz_chart)
        if(TARGET ${unwanted})
            message(FATAL_ERROR "add_subdirectory(ckplots) brought the target ${unwanted}")
        endif()
    endforeach()
    if(CKPLOTS_INSTALL)
        message(FATAL_ERROR "add_subdirectory(ckplots) brought its install rules")
    endif()
else()
    find_package(ckplots REQUIRED)
endif()

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE ckplots::ckplots)
# No C++ standard is asked for here: the targets bring C++20 with them.
if(MSVC)
    target_compile_options(consumer PRIVATE /W4 /WX)
else()
    target_compile_options(consumer PRIVATE -Wall -Wextra -Wconversion -Werror)
endif()
