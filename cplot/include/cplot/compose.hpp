// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Figure-level composition: arrange several already-laid-out scenes into
// one figure. A Scene's content is a group tree, and a group carries its own
// placement — so composing scenes is a matter of hanging each input's root
// under a common root with the transform that puts it in its cell. Nothing
// is copied and no coordinate is rewritten: a composed figure is an ordinary
// Scene, and composing composed figures is just a deeper tree.
//
// This is where multi-panel layout belongs. An individual chart or
// diagram owns only its own content; the *figure* owns how several of
// them sit together on the page.
#pragma once

#include <vector>

#include "color.hpp"
#include "scene.hpp"

namespace cplot {

/// Horizontal placement of a scene within a grid cell wider than it.
enum class HCellAlign { Left, Center, Right };
/// Vertical placement of a scene within a grid cell taller than it.
enum class VCellAlign { Top, Middle, Bottom };

/// How compose_grid arranges its inputs.
///
/// Cells are filled row-major: left to right along a row, then on to the
/// next row. Column widths and row heights are sized to their content —
/// each column is as wide as the widest scene placed in it, each row as
/// tall as the tallest — so panels stay aligned without a shared axis and
/// nothing is scaled or distorted. Each scene is then aligned within its
/// (possibly larger) cell.
struct GridLayout {
    int rows = 1;
    int cols = 1;
    double gutter = 32.0; ///< gap between adjacent cells, in CSS pixels
    double margin = 0.0;  ///< padding around the whole grid, in CSS pixels
    /// Fill behind the whole figure. Transparent by default, so the
    /// composed figure inherits the host page background exactly as a
    /// single diagram does; each input scene keeps its own background.
    Color background = colors::transparent;
    HCellAlign halign = HCellAlign::Center;
    VCellAlign valign = VCellAlign::Middle;
};

/// Arrange `scenes` into a `layout.rows` × `layout.cols` grid and return
/// one combined Scene, ready for any cplot renderer. Inputs fill cells
/// row-major; fewer scenes than cells simply leaves trailing cells empty.
///
/// Each input's content becomes one child group of the result, carrying the
/// translation that places it — so a scene's own coordinates are never
/// rewritten and the cost of composing is the tree, not the geometry. The
/// combined size is the grid's outer extent (columns, rows, gutters, and
/// margin); metadata is not inherited from the inputs — set it on the
/// returned Scene if the figure needs a title.
///
/// Throws cworks::Error if `scenes` is empty, if `rows` or `cols` is less
/// than one, or if there are more scenes than the grid has cells.
Scene compose_grid(const std::vector<Scene>& scenes, const GridLayout& layout);

} // namespace cplot
