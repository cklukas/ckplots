// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: the layered layout of ONE level, a graph whose parts all flow the
// same way. dag_layout.hpp is the interface the diagram builders use; it
// splits a graph into levels wherever a cluster has a direction of its own and
// puts the finished levels into each other.
//
// A level knows nothing of up, down, left and right. It works on two axes:
// `d` (depth) grows with the flow, from one rank to the next, and `b`
// (breadth) runs across it. The four reading directions are one mapping of
// these axes onto the screen, made by the caller, so there is no code here
// that could be right for one direction and wrong for another.
//
// Everything that needs room is an item of a layer: nodes, the bends of long
// edges, and the labels of edges. That is what keeps them apart. A label is
// not placed near a finished line and moved until it seems to fit; the line is
// led to the place its label was given.
#pragma once

#include <string_view>
#include <vector>

#include "dag_layout.hpp"

namespace cdiagram::detail::level {

/// A place on the layout's own axes.
struct Spot {
    double b = 0.0;
    double d = 0.0;
};

/// The extent of something on both axes.
struct Extent {
    double b = 0.0;
    double d = 0.0;

    bool empty() const { return !(b > 0.0) || !(d > 0.0); }
};

/// A box on the layout's axes; `any` distinguishes "nothing" from "a box
/// without size at the origin".
struct Box {
    double b_lo = 0.0;
    double b_hi = 0.0;
    double d_lo = 0.0;
    double d_hi = 0.0;
    bool any = false;

    void add(double blo, double bhi, double dlo, double dhi);
    void unite(const Box& other);
};

/// Room a frame keeps between its line and its contents, on the layout's axes.
struct Insets {
    double b_lo = 0.0;
    double b_hi = 0.0;
    double d_lo = 0.0;
    double d_hi = 0.0;
};

struct Node {
    Extent size{};
    int cluster = -1; ///< innermost cluster, -1 = none
    /// The caller draws a line from here against the flow to the frame of the
    /// cluster with a title around it: that title stands beside the line.
    bool gate = false;
};

/// The title of a frame, in the ways it can be broken into lines.
struct Title {
    /// Low and High are the sides where the flow comes into the frame and where
    /// it leaves; with Beside the title stands along the flow, at the low side
    /// across it.
    enum class Side : unsigned char { Low, High, Beside };
    std::vector<Extent> ways{};  ///< fewest lines first; none = no title
    Side side = Side::Low;
    bool from_high = false;      ///< with Beside: it is read against the flow
    double above = 0.0;          ///< between the frame's line and the title
    double below = 0.0;          ///< between it and what the frame holds
    double pad = 0.0;            ///< between it and the frame's other two sides
};

struct Cluster {
    int parent = -1; ///< lower index than its own, -1 = none
    Insets inset{};  ///< what it says about the title's side is for a frame without one
    Extent min_size{};
    Title title{};
};

struct Edge {
    DagEnd from{};
    DagEnd to{};
    Extent label{};
    Extent from_label{};
    Extent to_label{};
    /// How far the marks at its two ends reach along it, 0 = nothing to keep
    /// the line straight for.
    double from_mark = 0.0;
    double to_mark = 0.0;
    int min_length = 1;
    std::size_t line = 0; ///< see DagEdge::line
    /// StepBefore goes across the flow first and along it then, StepAfter the
    /// other way round.
    DagCurve curve = DagCurve::Smooth;
};

/// What the layout of one diagram uses up, all levels and parts of it together.
struct Account {
    std::string_view type;         ///< of the diagram, for messages
    std::size_t copied_lines = 0;  ///< see DagEdge::copied_lines
    std::size_t bends = 0;         ///< at most kMaxDagParts with the lines

    /// More lines of text that are copies, for the edge from `line`.
    void add_copies(std::size_t lines, std::size_t line);
    /// A bend or a label more, for the edge from `line`, 0 = for a frame.
    void add_bend(std::size_t line);
    [[noreturn]] void refuse(std::size_t line, std::string_view what) const;
};

struct Graph {
    std::vector<Node> nodes{};
    std::vector<Cluster> clusters{};
    std::vector<Edge> edges{};
};

struct Spacing {
    double node = 0.0;     ///< between two nodes of a rank
    double rank = 0.0;     ///< between two ranks
    double edge = 0.0;     ///< between two lines that run side by side
    double label = 0.0;    ///< between a label and the node its line comes from
};

/// Where a title stands: which way it is broken into lines, and the box of it.
struct PlacedTitle {
    int way = -1;  ///< -1 = there is none
    Box box{};
};

/// The finished level, its content between 0 and `size` on both axes.
struct Layout {
    std::vector<Spot> centers{};              ///< per node
    std::vector<Box> frames{};                ///< per cluster; none for an empty one
    std::vector<PlacedTitle> titles{};        ///< per cluster
    std::vector<std::vector<Spot>> routes{};  ///< per edge; empty = not drawn
    std::vector<Box> labels{};                ///< per edge
    std::vector<Box> from_labels{};
    std::vector<Box> to_labels{};
    std::vector<int> crowd{};                 ///< per node: the most lines at one of its two sides
    Extent size{};
};

/// Lay out `graph`. Edges with an end in an empty cluster, or that join a
/// cluster with its own contents, get no route.
Layout lay_out(const Graph& graph, const Spacing& spacing, Account& account);

/// How long the side of a node has to be along the flow for these self-loops,
/// from the innermost out, to pass around each other's labels.
double loop_side(const std::vector<Edge>& loops);

/// How long the side of a node has to be across the flow for so many lines to
/// end there `apart` from each other.
double crowded_side(int lines, double apart);

} // namespace cdiagram::detail::level
