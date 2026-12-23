// ckplots cdiagram — what a block diagram says
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: the blocks and connections of a block diagram as its parser
// (block_parse.cpp) leaves them for the layout (block.cpp).
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "cdiagram/render.hpp"
#include "flow_shapes.hpp"
#include "links.hpp"
#include "source.hpp"
#include "styleprops.hpp"

namespace cdiagram::detail::block {

enum class Kind {
    Shape,      ///< a text in one of the flowchart's shapes
    Arrow,      ///< a block arrow: `id<["label"]>(right)`
    Composite,  ///< `block … end`: a grid of its own
    Space,      ///< an empty cell
};

struct Block {
    Kind kind = Kind::Shape;
    std::string id;     ///< empty for a space and for a `block` without one
    std::string label;  ///< source text
    flow::Shape shape = flow::Shape::Rect;
    int span = 1;       ///< columns of its parent it takes
    int parent = 0;
    /// Where a block arrow points.
    bool left = false, right = false, up = false, down = false;
    /// Of a composite: its columns, 0 for `auto` (one row), and its contents.
    int columns = 0;
    std::vector<int> children;
    std::size_t line = 0;
};

enum class Stroke { Normal, Thick, Dotted, Invisible };
enum class Marker { None, Arrow, Circle, Cross };

struct Edge {
    int from = 0;
    int to = 0;
    Stroke stroke = Stroke::Normal;
    Marker start = Marker::None;
    Marker end = Marker::None;
    std::string label;
    std::size_t line = 0;
};

struct Model {
    std::vector<Block> blocks;  ///< the whole diagram first, parents before children
    std::vector<Edge> edges;
    StyleSheet sheet;
    LinkTable links;
};

Model parse(const Document& document, const RenderOptions& options);

} // namespace cdiagram::detail::block
