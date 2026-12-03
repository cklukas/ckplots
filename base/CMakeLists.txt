# ckplots base — text, YAML, diagnostics, formatting, limits, base64, math
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
file(GLOB _ckplots_base_sources CONFIGURE_DEPENDS src/*.cpp src/math/*.cpp)
add_library(ckplots_base STATIC ${_ckplots_base_sources})
add_library(ckplots::base ALIAS ckplots_base)
target_include_directories(ckplots_base PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
ckplots_target(ckplots_base)
