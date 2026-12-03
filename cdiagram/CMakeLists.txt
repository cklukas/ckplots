# ckplots cdiagram — Mermaid-compatible diagram parsers and layout
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
file(GLOB _ckplots_cdiagram_sources CONFIGURE_DEPENDS src/*.cpp)
add_library(ckplots_cdiagram STATIC ${_ckplots_cdiagram_sources})
add_library(ckplots::cdiagram ALIAS ckplots_cdiagram)
target_include_directories(ckplots_cdiagram PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(ckplots_cdiagram PUBLIC ckplots::cplot)
ckplots_target(ckplots_cdiagram)
