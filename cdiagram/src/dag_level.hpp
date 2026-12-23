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
};

struct Cluster {
    int parent = -1; ///< lower index than its own, -1 = none
    Insets inset{};
    Extent min_size{};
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
    /// StepBefore goes across the flow first and along it then, StepAfter the
    /// other way round.
    DagCurve curve = DagCurve::Smooth;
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

/// The finished level, its content between 0 and `size` on both axes.
struct Layout {
    std::vector<Spot> centers{};              ///< per node
    std::vector<Box> frames{};                ///< per cluster; none for an empty one
    std::vector<std::vector<Spot>> routes{};  ///< per edge; empty = not drawn
    std::vector<Box> labels{};                ///< per edge
    std::vector<Box> from_labels{};
    std::vector<Box> to_labels{};
    Extent size{};
};

/// Lay out `graph`. Edges with an end in an empty cluster, or that join a
/// cluster with its own contents, get no route.
Layout lay_out(const Graph& graph, const Spacing& spacing);

/// How long the side of a node has to be along the flow for these self-loops,
/// from the innermost out, to pass around each other's labels.
double loop_side(const std::vector<Edge>& loops);

} // namespace cdiagram::detail::level
