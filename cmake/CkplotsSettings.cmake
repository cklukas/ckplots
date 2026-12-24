# ckplots — compiler settings shared by every target
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
#
# ckplots promises byte-identical output on every platform. That needs IEEE
# floating point without contraction: ARM compilers fuse a*b+c into one
# rounded FMA by default and x86 compilers do not, so every target compiles
# with contraction off (MSVC: /fp:strict, which also forbids reassociation).

function(ckplots_target target)
    target_compile_features(${target} PUBLIC cxx_std_20)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8 /fp:strict /permissive-)
        if(CKPLOTS_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -ffp-contract=off)
        # GCC 12 reports overlapping copies inside its own std::string for `"text" + string`
        # (GCC bug 105651, solved in GCC 13).
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
            target_compile_options(${target} PRIVATE -Wno-restrict)
        endif()
        if(CKPLOTS_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()
