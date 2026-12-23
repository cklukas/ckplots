// ckplots cdiagram — the shapes of flowchart nodes
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: every shape a flowchart node can have, by the names and aliases
// Mermaid gives them, and what each looks like around a text of a given size.
//
// A shape is described once, as a Figure: its size, the place of the text in
// it, and the parts to draw. The layout takes the size, the edges end at the
// outline, and the drawing takes the parts, so the three cannot disagree. All
// coordinates are relative to the middle of the figure.
//
// Usage:
//
//     const Figure figure = figure_of(Shape::Document, {text_w, text_h}, padding, flow);
//     graph.nodes.push_back(figure.size);
//     ...
//     draw_figure(canvas, figure, center, style, line_color);
//     clip_route(route, outline_at(figure, center), ...);
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "canvas.hpp"
#include "dag_layout.hpp"

namespace cdiagram::detail::flow {

enum class Shape {
    Rect, Rounded, Stadium, Subroutine, Cylinder, Circle, DoubleCircle, Odd, Diamond, Hexagon,
    LeanRight, LeanLeft, Trapezoid, InvTrapezoid, Ellipse,
    Bang, BowRect, Brace, BraceRight, Braces, Bolt, Browser, Bucket, Card, Cloud, Console,
    CrossedCircle, CurvedTrapezoid, Datastore, Delay, DividedRect, Document, Documents, FilledCircle,
    FlippedTriangle, Folder, Fork, FramedCircle, HorizontalCylinder, Hourglass, LinedCylinder,
    LinedDocument, LinedRect, NotchedPentagon, PaperTape, Person, SlopedRect, SmallCircle,
    StackedRect, TaggedDocument, TaggedRect, Text, Triangle, WindowPane,
};

/// What a node with `icon:` or `img:` asks for. This library ships no icons
/// and loads no files, so it draws a labelled placeholder of the size the
/// picture would have.
struct Picture {
    bool image = false;       ///< `img`, else `icon`
    std::string name;         ///< the icon's name or the image's address
    std::string form;         ///< of an icon: square, circle, rounded or empty
    bool label_above = false; ///< `pos: t`
    double w = 0.0;           ///< 0 = not given
    double h = 0.0;
};

/// The shape Mermaid knows by `name` (`doc`, `document`), if there is one.
std::optional<Shape> shape_by_name(std::string_view name);
/// Every name shape_by_name knows, for a suggestion.
const std::vector<std::string>& shape_names();

/// How a part is painted, from the node's style: its fill and its line; its
/// line only; or solid in the colour of the line.
enum class Ink { Body, Line, Solid };

struct Disc {
    Point center{};
    double radius = 0.0;
};

struct Part {
    std::variant<RectF, Disc, std::vector<Point>, cplot::PathItem> form;
    Ink ink = Ink::Body;
    bool edgeless = false; ///< filled, but without its line
};

struct Figure {
    DagNodeSize size{};
    Point text{};             ///< the middle of the text
    bool holds_text = true;   ///< false for a symbol without room for any
    bool text_on_fill = true; ///< false where the text stands on the page
    std::vector<Part> parts{};
    std::vector<Point> outline{};
};

/// Space between the text and the outline of a plain box.
struct Padding {
    double x = 16.0;
    double y = 9.0;
};

/// `flow` is the direction around the node: a fork's bar lies across it.
Figure figure_of(Shape shape, DagNodeSize text, Padding padding, FlowDir flow);

/// The placeholder for a picture, with the text above or below it.
Figure figure_of(const Picture& picture, DagNodeSize text);

/// Draw a figure with its middle at `center`.
void draw_figure(Canvas& canvas, const Figure& figure, Point center, const ShapeStyle& style);

/// The figure's outline in the canvas, for clip_route.
std::vector<Point> outline_at(const Figure& figure, Point center);

} // namespace cdiagram::detail::flow
