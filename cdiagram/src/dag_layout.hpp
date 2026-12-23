// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: a deterministic layered ("Sugiyama") graph layout, the kind of
// layout Mermaid draws flowcharts with (dagre, ELK). Nodes are assigned to
// ranks, ordered within them so that few edges cross, and given coordinates.
// Shared by flowchart, class, ER, state, requirement, C4 and mindmap.
//
// What a builder gets is a drawing in which nothing covers anything else,
// because everything that takes room takes part in the layout:
//
//   * Edge labels. An edge states the measured size of its label and of the
//     two small labels beside its ends (a cardinality, a role); the result
//     says where each stands. No label lies on a node, on another label or on
//     an arrowhead, and no other edge runs through it. Do not move labels
//     afterwards; state their size.
//   * Self-loops. An edge from a node to itself is routed beside the node, its
//     label beside the loop, with the room for both kept free.
//   * Clusters (Mermaid's `subgraph`) are a constraint of the layout, not a
//     frame painted afterwards: members stay together in every rank, the frame
//     has its margin reserved, and the result carries the rectangle the layout
//     made room for. An edge may name a cluster instead of a node; it is then
//     ranked against the cluster's whole membership and ends on its frame.
//   * The title of a cluster is at the top of its frame, where edges come in
//     (DagTitle). They cross the frame straight, in line with where they go
//     inside, and the title stands beside them or, where it cannot, leaves
//     enough of each to be followed. Do not place titles yourself.
//   * A cluster may have a reading direction of its own (DagCluster::dir). It
//     is honoured, at any depth of nesting, unless something inside the
//     cluster is joined to something outside it: then the cluster follows the
//     direction around it. This is Mermaid's documented rule.
//
// Determinism is a hard requirement: every tie-break is by input index,
// iteration counts are fixed, no map is iterated in hash order, and nothing is
// computed with operations whose rounding is left to the platform — so the
// same graph always lays out to the same coordinates.
//
// The layout of one direction is in dag_level.hpp.
#pragma once

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include <cplot/scene.hpp>

namespace cdiagram::detail {

using cplot::Point;
using cplot::RectF;

/// Reading direction of the layout (Mermaid's TD/TB, BT, LR, RL).
enum class FlowDir { Down, Up, Right, Left };

struct DagNodeSize {
    double w = 0.0;
    double h = 0.0;
};

/// Space reserved outside a cluster's members, in screen axes — the
/// caller draws its frame there. The label band is a `top` inset
/// whichever way the graph flows, because the band is horizontal.
struct DagInsets {
    double left = 0.0;
    double right = 0.0;
    double top = 0.0;
    double bottom = 0.0;
};

/// The title at the top of a cluster's frame. A title can be broken into lines
/// in several ways, and which of them is best depends on how wide the frame
/// turns out to be and where lines run through its top, so the caller measures
/// them all and the layout chooses:
///
///   * The title has as few lines of text as fit the frame.
///   * An edge that crosses the top of the frame does so straight, in line with
///     the node it goes to, and the title stands beside it: at the left if there
///     is room, else further right, else broken into one line more.
///   * If there is no such place, the title stands in the way of as few edges as
///     possible, and the frame is deeper by what a reader has to see of the line
///     between the title and the next thing on its way. The caller interrupts
///     the line at the title (split_route in canvas.hpp).
struct DagTitle {
    /// Its measured sizes, those with fewer lines first. None = no title.
    /// DagCluster::min_width has to have room for one of them.
    std::vector<DagNodeSize> ways{};
    double above = 4.0;  ///< between the frame's line and the title
    double below = 4.0;  ///< between it and the contents, at least
    double pad = 12.0;   ///< between it and the frame's left and right side
};

/// One `subgraph … end` boundary. Clusters must be listed parents
/// before children (`parent` < own index); a forward or self reference
/// is treated as top level rather than followed into a loop.
struct DagCluster {
    int parent = -1;      ///< enclosing cluster, -1 at top level
    std::size_t line = 0; ///< as DagEdge::line
    DagInsets margin;     ///< frame space reserved around the members; with a title, that sets the top
    double min_width = 0.0;   ///< smallest frame the caller can draw…
    double min_height = 0.0;  ///< …e.g. one that fits a title band
    std::optional<FlowDir> dir{};  ///< its own direction (see above); none = that around it
    DagTitle title{};
};

/// One end of an edge. Implicitly a node index, so plain graphs read as
/// before; `DagEnd::on_cluster(c)` addresses a cluster's frame instead.
struct DagEnd {
    int index = 0;
    bool is_cluster = false;

    constexpr DagEnd(int node_index = 0) : index(node_index) {}  // NOLINT: node ends read as indices
    static constexpr DagEnd on_cluster(int cluster_index) {
        DagEnd end;
        end.index = cluster_index;
        end.is_cluster = true;
        return end;
    }
    constexpr bool operator==(const DagEnd& other) const {
        return index == other.index && is_cluster == other.is_cluster;
    }
};

/// How the corners of an edge are drawn. The layout decides where an edge
/// runs; this only changes the line, and with every one of them it stays
/// clear of nodes and labels.
enum class DagCurve {
    Smooth,      ///< rounded
    Linear,      ///< straight from corner to corner
    Step,        ///< at right angles, turning in the middle between two ranks
    StepBefore,  ///< at right angles, vertical first (as d3 has it)
    StepAfter,   ///< at right angles, horizontal first
};

struct DagEdge {
    DagEnd from{};
    DagEnd to{};
    std::size_t line = 0;  ///< where the source has it, 0 = nowhere: for messages
    /// The measured label, on the line at its middle. No size = no label.
    DagNodeSize label{};
    /// Small labels beside the line, next to its two ends.
    DagNodeSize from_label{};
    DagNodeSize to_label{};
    /// How far the marks drawn at its two ends reach along the line, in px. The
    /// line runs straight that far from the node, frame or loop's side it ends
    /// at, and the ranks stand far enough apart for it. Lines at the same side
    /// that have marks spread over it, 15 px apart where it is long enough: a
    /// node with many of them should be sized for that. With 0 a line may bend
    /// after a few px, which is enough for a plain arrowhead. More than 64 px,
    /// or no number, is no mark's length and is read as 64 and as 0.
    double from_mark = 0.0;
    double to_mark = 0.0;
    /// How many ranks the edge spans at least (Mermaid's extra dashes).
    int min_length = 1;
    DagCurve curve = DagCurve::Smooth;
    /// How many lines of text the caller draws for it that are written once in
    /// the source and drawn for another edge too. They count for kMaxDagParts.
    std::size_t copied_lines = 0;
};

/// The graph to lay out. `node_cluster` is parallel to `nodes` and names
/// each node's INNERMOST cluster (-1 for none); it may be left empty
/// when `clusters` is, which is the plain layered case.
struct DagGraph {
    std::vector<DagNodeSize> nodes;
    std::vector<DagEdge> edges;
    std::vector<DagCluster> clusters;
    std::vector<int> node_cluster;
    /// Nodes from which the caller draws a line on, against the flow, to the
    /// frame of the titled cluster around them: the title keeps clear of it.
    std::vector<int> gates{};
    /// Where the source has each node, for messages: parallel to `nodes`, or empty.
    std::vector<std::size_t> node_lines{};
};

/// A larger graph is refused.
inline constexpr std::size_t kMaxDagNodes = 1024;
inline constexpr std::size_t kMaxDagEdges = 4096;
inline constexpr std::size_t kMaxDagClusters = 128;

/// What a few bytes of source can ask for in any number: the bends of edges that
/// pass many ranks, and the lines of a text that many edges have. A picture has
/// this many of the two together. A bend is up to 18 points of a curve, which
/// take as much of the picture and of its SVG as a line of text does, a kilobyte
/// or less; the layout refuses a graph before it takes that memory.
inline constexpr std::size_t kMaxDagParts = 65536;

struct DagParams {
    FlowDir dir = FlowDir::Down;
    double node_sep = 36.0;  ///< gap between nodes within a rank
    double rank_sep = 54.0;  ///< gap between ranks
    double edge_sep = 20.0;  ///< gap between edges side by side
    /// Gap between a label on an edge and the node the edge comes from: room
    /// for the marker at its end and a piece of line. More where the edges
    /// state longer marks.
    double label_sep = 24.0;
    /// The diagram type, with which the message of a refusal begins.
    std::string_view type = "graph";
};

struct DagResult {
    std::vector<Point> centers;              ///< one per input node
    std::vector<std::vector<Point>> routes;  ///< one polyline per input edge
    /// Where the labels of each edge stand; a zero rectangle where the edge
    /// states no size or is not routed.
    std::vector<RectF> label_rects;
    std::vector<RectF> from_label_rects;
    std::vector<RectF> to_label_rects;
    /// One frame per cluster, in the same coordinates as `centers`. A
    /// cluster with no members gets a zero rectangle and is not drawn.
    std::vector<RectF> cluster_rects;
    /// Where the title of each cluster stands, and which of its ways of being
    /// broken into lines was chosen; a zero rectangle and -1 without a title.
    std::vector<RectF> title_rects;
    std::vector<int> title_ways;
    /// Per node, how many lines end at the busier of the two sides at which
    /// they do (see missing_room).
    std::vector<int> crowd;
    double width = 0.0;
    double height = 0.0;
};

/// The direction the members of each cluster are laid out in, when the graph as
/// a whole flows in `dir`: its own, or that around it (see DagCluster::dir).
/// For a node whose size depends on it. The sizes in `graph` are not read.
std::vector<FlowDir> cluster_directions(const DagGraph& graph, FlowDir dir);

/// How long the side of each node that its self-loops leave from should at
/// least be — the height where it flows down or up, else the width — so that
/// they pass around each other's labels; 0 without loops. A smaller node gets
/// their labels beyond the outermost loop, where they are harder to tell apart.
std::vector<double> loop_sides(const DagGraph& graph, FlowDir dir);

/// Lay out `graph`. Everything in the result lies between (0, 0) and
/// (width, height), loops and labels included.
///
/// A route begins and ends INSIDE the nodes it joins, straight behind the
/// place where it should meet them; the caller cuts it at the outlines it
/// drew (clip_route in canvas.hpp). An end that names a cluster is already
/// cut: it lies exactly on that cluster's frame. A route is empty when there
/// is nothing to draw it between: an end names a cluster without members, or
/// one end is a cluster and the other is inside it.
DagResult layout_dag(const DagGraph& graph, const DagParams& params);

/// What the nodes lack in size for the lines at their sides to end `apart` from
/// each other, across the flow; empty when nothing is missing. How many lines
/// end at which side depends on the ranks, so it is read from the finished
/// `layout`. A caller that can draw its nodes larger does so and lays the graph
/// out again; the number of lines at each side does not depend on the sizes.
std::vector<DagNodeSize> missing_room(const DagGraph& graph, const DagParams& params, const DagResult& layout,
                                      double apart = 8.0);

} // namespace cdiagram::detail
