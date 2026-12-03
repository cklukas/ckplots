# ckplots cplot — scene model, deterministic text metrics, SVG, chart layout
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
file(GLOB _ckplots_cplot_sources CONFIGURE_DEPENDS src/*.cpp)
add_library(ckplots_cplot STATIC ${_ckplots_cplot_sources})
add_library(ckplots::cplot ALIAS ckplots_cplot)
target_include_directories(ckplots_cplot PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(ckplots_cplot PUBLIC ckplots::base)
ckplots_target(ckplots_cplot)
