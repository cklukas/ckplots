// ckplots cdiagram — what a C4 diagram says
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: the elements, boundaries and relations of a C4 diagram as its
// parser (c4_parse.cpp) leaves them for the layout (c4.cpp).
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "cdiagram/render.hpp"
#include "links.hpp"
#include "ortho_layout.hpp"  // Side
#include "source.hpp"

namespace cdiagram::detail::c4 {

enum class Level { Person, System, Container, Component };
enum class Form { Box, Database, Queue };

struct Element {
    std::string alias;
    std::string label;        ///< source text, like all texts here
    std::string technology;
    std::string description;
    Level level = Level::System;
    Form form = Form::Box;
    bool external = false;
    int boundary = -1;
    std::optional<Color> fill, ink, border;
    std::size_t line = 0;
};

enum class TitleAlign { Left, Right };

/// A boundary, or a deployment node: a frame around elements and other
/// boundaries.
struct Boundary {
    std::string alias;
    std::string label;
    std::string type;
    std::string description;
    bool deployment = false;
    TitleAlign align = TitleAlign::Left;
    int parent = -1;
    std::optional<Color> fill, ink, border;
    std::size_t line = 0;
};

/// One end of a relation.
struct End {
    int index = 0;
    bool boundary = false;
};

struct Relation {
    End from, to;
    std::string label;
    std::string technology;
    std::string description;
    std::optional<Side> side;  ///< `Rel_R` and the like: where it leaves
    bool head_at_start = false;
    bool head_at_end = true;
    std::optional<Color> line_color, text_color;
    double offset_x = 0.0, offset_y = 0.0;
    std::size_t line = 0;
};

struct Model {
    std::vector<Element> elements;
    std::vector<Boundary> boundaries;  ///< parents first
    std::vector<Relation> relations;
    LinkTable links;
    int shapes_in_row = 4;
    int boundaries_in_row = 2;
    bool numbered = false;  ///< C4Dynamic
    bool wrap = true;       ///< off: every text keeps its lines, however long
};

Model parse(const Document& document, const RenderOptions& options);

} // namespace cdiagram::detail::c4
