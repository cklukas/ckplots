// ckplots cdiagram — right-angled connections between boxes on a grid
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: the layout of diagrams whose author decides where the boxes stand
// — architecture, block and C4. The builder places the boxes and the frames
// around them; this module finds a way for every connection between them and
// makes room for it. What a builder gets is a drawing that says nothing the
// source does not say:
//
//   * A line touches the two things it joins and nothing else. It passes no
//     box and runs along no border of a box or a frame.
//   * Two lines never share a stretch, not even two between the same boxes.
//     Where they have to cross they cross at a right angle, away from the
//     corners of both; line_jumps() gives the places, for the builder to
//     interrupt one of them.
//   * A label stands on its line, and nothing else runs through it, no border
//     either. The title of a frame has a place beside the lines that enter there.
//   * A line meets a box in the middle of its side, if there is room.
//
// How: the edges of all boxes and frames cut the plane into strips, and the
// strips into cells. A connection is a way from cell to cell (the cheapest,
// where a bend, a crossing and a detour through a foreign frame cost
// something). Each straight stretch of it then gets a track of its own in the
// strip it runs along, and a label takes as much of the strip as it is wide.
// A strip that is too narrow for its tracks is widened, and everything beyond
// it moves away: so there is room by construction, and nothing has to be
// checked or nudged afterwards. A box that spans a widened strip grows.
//
// The result does not depend on the platform: the search counts in integers,
// and every tie is broken by input order.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "canvas.hpp"
#include "cdiagram/render.hpp"
#include "dag_layout.hpp"  // DagNodeSize

namespace cdiagram::detail {

enum class Side { Left, Right, Top, Bottom };

/// A box no line may pass.
struct OrthoBox {
    RectF rect;      ///< where the builder wants it
    int frame = -1;  ///< the innermost frame around it
    /// The drawn shape does not fill the rectangle (a circle in a wide cell):
    /// lines meet it at the middle of its sides only.
    bool centered = false;
};

/// A frame around boxes and other frames, which lines may cross. Frames are
/// listed parents first.
struct OrthoFrame {
    RectF rect;
    int parent = -1;
    double title_band = 0.0;  ///< height of the strip along its top kept for the title
    DagNodeSize title{};      ///< size of the title in it
};

/// One end of a connection.
struct OrthoEnd {
    int index = 0;
    bool is_frame = false;
    std::optional<Side> side{};  ///< where the line has to meet it; none = wherever is best
    /// For a frame: the box inside it that the line stands for. It meets the
    /// frame beside this box if it can.
    int beside = -1;
};

struct OrthoEdge {
    OrthoEnd from{};
    OrthoEnd to{};
    DagNodeSize label{};  ///< the measured label; no size = none
    std::size_t line = 0; ///< of the source, for an error
};

struct OrthoGraph {
    std::string type = "diagram";  ///< as the source writes it, for an error
    std::vector<OrthoBox> boxes;
    std::vector<OrthoFrame> frames;
    std::vector<OrthoEdge> edges;
};

struct OrthoResult {
    std::vector<RectF> boxes;
    std::vector<RectF> frames;
    std::vector<RectF> titles;  ///< where the title of each frame stands
    /// From border to border, every segment horizontal or vertical. Empty
    /// where there is no way (two boxes without a gap between them).
    std::vector<std::vector<Point>> routes;
    std::vector<RectF> label_rects;
    double width = 0.0;
    double height = 0.0;
};

/// Lay out the connections of `graph`, whose rectangles must not overlap
/// except where one is inside a frame. Everything in the result lies between
/// (0, 0) and (width, height). Throws Error for a drawing beyond any size a
/// reader could use, and for more connections than ways are found for within a
/// fixed number of steps: the same on every machine, and about half a second.
OrthoResult layout_ortho(const OrthoGraph& graph);

/// An end of a route at a shape that is drawn inside its box.
struct ShapeEnd {
    std::size_t route = 0;
    bool at_front = false;       ///< the route begins there; else it ends there
    int shape = 0;               ///< ends with the same number are at the same shape
    Point center;
    std::vector<Point> outline;  ///< a closed polygon around `center`
};

/// Lead routes on to the shapes at their ends. A route ends at the rectangle
/// of its box; a circle, a cylinder or a slanted side begins further in. The
/// line goes on straight; where it would miss the shape, or come in the way of
/// a line beside it or at the next side, it turns towards the shape at the
/// last moment. All ends at a shape belong in one call, so that they keep
/// their arrowheads apart as far as the shape has room for them. `labels` are
/// the rectangles of the texts, which interrupt a line that comes too close.
void meet_outlines(std::vector<std::vector<Point>>& routes, const std::vector<ShapeEnd>& ends,
                   const std::vector<RectF>& labels);

/// Whether a route comes into `rect`, or closer to it than `clearance`.
bool runs_through(const std::vector<Point>& route, const RectF& rect, double clearance = 0.0);

/// Where one route crosses another: for each route the places at which it has
/// to be interrupted so that the other visibly passes over it. It is the
/// horizontal line that gives way, or the vertical one where the horizontal one
/// is about to end: a piece of line has to be left there for its arrowhead to
/// stand on. Where both are, they simply cross.
///
/// None at all where the lines cross more than kMostCrossings times, which
/// `too_many` tells: nobody can follow one of them there, with or without
/// interruptions, and the number of crossings grows with the square of the
/// number of lines.
std::vector<std::vector<RectF>> line_jumps(const std::vector<std::vector<Point>>& routes,
                                           bool* too_many = nullptr);
inline constexpr std::size_t kMostCrossings = 10000;

/// The same for the connections of a diagram of `type`: no interruptions, and
/// a note to the author, where the lines cross too often.
std::vector<std::vector<RectF>> line_jumps(const std::vector<std::vector<Point>>& routes,
                                           const RenderOptions& options, std::string_view type);

} // namespace cdiagram::detail
