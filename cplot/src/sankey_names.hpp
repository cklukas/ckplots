// ckplots cplot — the names of a Sankey diagram's nodes, moved apart
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "cplot/scene.hpp"

namespace cplot::detail {

struct SankeyName {
    RectF box;           ///< beside the middle of its node at first
    std::string text;
    std::size_t node = 0;
    bool sink = false;   ///< stands left of its node
    bool joined = false; ///< to its node by a line, because it stands closer to another one
};

/// The nodes of a Sankey diagram, and the canvas their names have.
struct SankeyNodes {
    std::vector<RectF> boxes;
    /// From left to right, none empty, each from top to bottom without overlaps.
    std::vector<std::vector<int>> columns;
    double top = 0.0;    ///< names stay below
    double bottom = 0.0; ///< and above
    double width = 0.0;
};

/// The most comparisons of two names while they are moved apart: at most about
/// half a second. Only diagrams with thousands of names at the same height need
/// more, and most of those have no place in the end.
inline constexpr std::size_t kMostNameWork = 10'000'000;

/// Moves names that overlap up and down until they do not, and joins those to
/// their nodes that no longer stand closest to them. Where there are too many,
/// those of the smallest nodes are taken out of `names`; returns their texts.
std::vector<std::string> place_sankey_names(std::vector<SankeyName>& names,
                                            const SankeyNodes& nodes);

} // namespace cplot::detail
