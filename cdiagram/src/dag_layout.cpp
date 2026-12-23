// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "dag_layout.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include <cworks/app_error.hpp>

#include "cdiagram/error.hpp"
#include "canvas.hpp"
#include "dag_level.hpp"
#include "title_place.hpp"

namespace cdiagram::detail {

namespace {

bool vertical(FlowDir dir) { return dir == FlowDir::Down || dir == FlowDir::Up; }

level::Extent to_axes(DagNodeSize size, FlowDir dir) {
    return vertical(dir) ? level::Extent{size.w, size.h} : level::Extent{size.h, size.w};
}

level::Insets to_axes(const DagInsets& m, FlowDir dir) {
    switch (dir) {
    case FlowDir::Down: return {m.left, m.right, m.top, m.bottom};
    // Up and Left mirror their depth axis, so the frame's screen top is
    // the HIGH-depth side there.
    case FlowDir::Up: return {m.left, m.right, m.bottom, m.top};
    case FlowDir::Right: return {m.top, m.bottom, m.left, m.right};
    case FlowDir::Left: return {m.top, m.bottom, m.right, m.left};
    }
    return {};
}

/// The title is at the top of the screen, whichever side of the level that is.
level::Title to_axes(const DagTitle& t, FlowDir dir) {
    level::Title title;
    for (const DagNodeSize& way : t.ways) title.ways.push_back(to_axes(way, dir));
    title.side = dir == FlowDir::Down ? level::Title::Side::Low
                 : dir == FlowDir::Up ? level::Title::Side::High
                                      : level::Title::Side::Beside;
    title.from_high = dir == FlowDir::Left;
    title.above = t.above;
    title.below = t.below;
    title.pad = t.pad;
    return title;
}

/// d3's names for its step curves speak of x and y, a level of "across the
/// flow first".
DagCurve to_axes(DagCurve curve, FlowDir dir) {
    if (!vertical(dir)) return curve;
    if (curve == DagCurve::StepBefore) return DagCurve::StepAfter;
    if (curve == DagCurve::StepAfter) return DagCurve::StepBefore;
    return curve;
}

/// See DagEdge::from_mark.
double mark_length(double stated) {
    constexpr double kLongest = 64.0;
    return stated > 0.0 ? std::min(stated, kLongest) : 0.0;  // not a number: 0
}

/// All but its two ends, which every level numbers for itself.
level::Edge to_axes(const DagEdge& e, FlowDir dir) {
    level::Edge edge;
    edge.label = to_axes(e.label, dir);
    edge.from_label = to_axes(e.from_label, dir);
    edge.to_label = to_axes(e.to_label, dir);
    edge.from_mark = mark_length(e.from_mark);
    edge.to_mark = mark_length(e.to_mark);
    edge.min_length = e.min_length;
    edge.line = e.line;
    edge.curve = to_axes(e.curve, dir);
    return edge;
}

/// How the clusters of a graph lie in each other.
struct Nesting {
    explicit Nesting(const DagGraph& g)
        : graph(g), n(static_cast<int>(g.nodes.size())), cn(static_cast<int>(g.clusters.size())),
          parent(g.clusters.size(), -1), first_node(g.clusters.size(), n) {
        // Parents precede children by contract; anything else would let a walk
        // up the nesting go on forever, so it is read as top level.
        for (int c = 0; c < cn; ++c)
            if (g.clusters[c].parent >= 0 && g.clusters[c].parent < c) parent[c] = g.clusters[c].parent;
        for (int i = n; i-- > 0;)
            for (int c = cluster_of(i); c >= 0; c = parent[c]) first_node[c] = i;
    }
    int cluster_of(int node) const {
        const int c = static_cast<std::size_t>(node) < graph.node_cluster.size() ? graph.node_cluster[node] : -1;
        return c >= 0 && c < cn ? c : -1;
    }
    bool exists(DagEnd end) const { return end.index >= 0 && end.index < (end.is_cluster ? cn : n); }
    /// The cluster an end lies in. One that names a cluster lies around it.
    int around(DagEnd end) const { return end.is_cluster ? parent[end.index] : cluster_of(end.index); }
    bool covers(int c, int inner) const {
        for (int x = inner; x >= 0; x = parent[x])
            if (x == c) return true;
        return false;
    }

    const DagGraph& graph;
    int n = 0;
    int cn = 0;
    std::vector<int> parent;
    std::vector<int> first_node; ///< of each cluster, n for an empty one
};

/// The direction of each cluster: its own where it has one and nothing inside
/// is joined to the outside, else that around it.
std::vector<FlowDir> directions(const Nesting& nesting, FlowDir dir) {
    std::vector<char> linked(nesting.parent.size(), 0);
    for (const DagEdge& e : nesting.graph.edges) {
        if (!nesting.exists(e.from) || !nesting.exists(e.to)) continue;
        const auto mark = [&](DagEnd inside, DagEnd outside) {
            for (int c = nesting.around(inside); c >= 0 && !nesting.covers(c, nesting.around(outside));
                 c = nesting.parent[c])
                if (!(outside.is_cluster && nesting.covers(outside.index, c))) linked[c] = 1;
        };
        mark(e.from, e.to);
        mark(e.to, e.from);
    }
    std::vector<FlowDir> out(nesting.parent.size(), dir);
    for (int c = 0; c < nesting.cn; ++c) {
        if (nesting.parent[c] >= 0) out[c] = out[nesting.parent[c]];
        const std::optional<FlowDir> own = nesting.graph.clusters[c].dir;
        if (own && !linked[c] && nesting.first_node[c] < nesting.n) out[c] = *own;
    }
    return out;
}

/// A part of the graph that flows in one direction: the whole of it, or a
/// cluster with a direction of its own, which the level around it sees as a
/// single node.
struct Level {
    FlowDir dir = FlowDir::Down;
    level::Graph graph{};
    std::vector<int> node_of{};     ///< per node of the level: the graph's node, or…
    std::vector<int> cluster_of{};  ///< …-1 - the cluster it stands for
    std::vector<int> edge_of{};
    level::Layout layout{};
    Point origin{};

    DagNodeSize size() const {
        const level::Extent s = layout.size;
        return vertical(dir) ? DagNodeSize{s.b, s.d} : DagNodeSize{s.d, s.b};
    }
    Point to_screen(level::Spot s) const {
        switch (dir) {
        case FlowDir::Down: return {origin.x + s.b, origin.y + s.d};
        case FlowDir::Up: return {origin.x + s.b, origin.y + (layout.size.d - s.d)};
        case FlowDir::Right: return {origin.x + s.d, origin.y + s.b};
        case FlowDir::Left: return {origin.x + (layout.size.d - s.d), origin.y + s.b};
        }
        return {};
    }
    RectF to_screen(const level::Box& box) const {
        if (!box.any) return {};
        const Point p = to_screen(level::Spot{box.b_lo, box.d_lo});
        const Point q = to_screen(level::Spot{box.b_hi, box.d_hi});
        return {std::min(p.x, q.x), std::min(p.y, q.y), std::abs(q.x - p.x), std::abs(q.y - p.y)};
    }
};

} // namespace

std::vector<FlowDir> cluster_directions(const DagGraph& graph, FlowDir dir) {
    return directions(Nesting(graph), dir);
}

std::vector<double> loop_sides(const DagGraph& graph, FlowDir dir) {
    const Nesting nesting(graph);
    const std::vector<FlowDir> dir_of = directions(nesting, dir);
    std::vector<std::vector<level::Edge>> loops(graph.nodes.size());
    for (const DagEdge& e : graph.edges) {
        if (!(e.from == e.to) || e.from.is_cluster || !nesting.exists(e.from)) continue;
        const int c = nesting.around(e.from);
        loops[static_cast<std::size_t>(e.from.index)].push_back(
            to_axes(e, c >= 0 ? dir_of[static_cast<std::size_t>(c)] : dir));
    }
    std::vector<double> out;
    for (const std::vector<level::Edge>& own : loops) out.push_back(level::loop_side(own));
    return out;
}

DagResult layout_dag(const DagGraph& graph, const DagParams& params) {
    level::Account account{params.type};
    if (graph.nodes.size() > kMaxDagNodes)
        account.refuse(kMaxDagNodes < graph.node_lines.size() ? graph.node_lines[kMaxDagNodes] : 0,
                       "more than 1024 boxes cannot be drawn");
    if (graph.edges.size() > kMaxDagEdges)
        account.refuse(graph.edges[kMaxDagEdges].line, "more than 4096 connections cannot be drawn");
    if (graph.clusters.size() > kMaxDagClusters)
        account.refuse(graph.clusters[kMaxDagClusters].line, "more than 128 frames cannot be drawn");
    for (const DagEdge& edge : graph.edges) account.add_copies(edge.copied_lines, edge.line);
    DagResult result;
    const int n = static_cast<int>(graph.nodes.size());
    const int cn = static_cast<int>(graph.clusters.size());
    const int m = static_cast<int>(graph.edges.size());
    if (n == 0) return result;

    const Nesting nesting(graph);
    const std::vector<int>& parent = nesting.parent;
    const std::vector<int>& first_node = nesting.first_node;

    // Which clusters are levels of their own: those with another direction
    // than what is around them.
    const std::vector<FlowDir> dir_of = directions(nesting, params.dir);
    std::vector<int> level_of(static_cast<std::size_t>(cn), 0);  // the level a cluster's members are in
    std::vector<int> isolated;                                   // level number - 1 → its cluster
    std::vector<char> is_level(static_cast<std::size_t>(cn), 0);
    for (int c = 0; c < cn; ++c) {
        level_of[c] = parent[c] >= 0 ? level_of[parent[c]] : 0;
        if (dir_of[c] == (parent[c] >= 0 ? dir_of[parent[c]] : params.dir)) continue;
        is_level[c] = 1;
        isolated.push_back(c);
        level_of[c] = static_cast<int>(isolated.size());
    }
    std::vector<Level> levels(isolated.size() + 1);
    levels[0].dir = params.dir;
    for (std::size_t l = 0; l < isolated.size(); ++l) levels[l + 1].dir = dir_of[isolated[l]];
    /// The level a cluster itself stands in, as a frame or as a node.
    const auto level_around = [&](int c) { return parent[c] >= 0 ? level_of[parent[c]] : 0; };

    // Fill the levels. A cluster that is a level stands where its first node
    // was written, so the order of the source survives.
    std::vector<int> local_node(static_cast<std::size_t>(n), -1);
    std::vector<int> local_cluster(static_cast<std::size_t>(cn), -1);
    for (int c = 0; c < cn; ++c) {
        if (is_level[c]) continue;
        Level& level = levels[level_around(c)];
        level::Cluster cluster;
        const int p = parent[c];
        cluster.parent = p >= 0 && !is_level[p] ? local_cluster[p] : -1;
        cluster.inset = to_axes(graph.clusters[c].margin, level.dir);
        cluster.title = to_axes(graph.clusters[c].title, level.dir);
        cluster.min_size =
            to_axes(DagNodeSize{graph.clusters[c].min_width, graph.clusters[c].min_height}, level.dir);
        local_cluster[c] = static_cast<int>(level.graph.clusters.size());
        level.graph.clusters.push_back(cluster);
        level.cluster_of.push_back(c);
    }
    const auto frame_in_level = [&](int c) { return c >= 0 && !is_level[c] ? local_cluster[c] : -1; };
    for (int i = 0; i < n; ++i) {
        // The levels that begin with this node, from the outside in.
        std::vector<int> opened;
        for (int c = nesting.cluster_of(i); c >= 0; c = parent[c])
            if (is_level[c] && first_node[c] == i) opened.push_back(c);
        for (std::size_t j = opened.size(); j-- > 0;) {
            const int c = opened[j];
            Level& level = levels[level_around(c)];
            local_cluster[c] = static_cast<int>(level.graph.nodes.size());
            level.graph.nodes.push_back({{}, frame_in_level(parent[c])});
            level.node_of.push_back(-1 - c);
        }
        const int c = nesting.cluster_of(i);
        Level& level = levels[c >= 0 ? level_of[c] : 0];
        local_node[i] = static_cast<int>(level.graph.nodes.size());
        level.graph.nodes.push_back({to_axes(graph.nodes[i], level.dir), frame_in_level(c)});
        level.node_of.push_back(i);
    }
    for (const int g : graph.gates)
        if (g >= 0 && g < n) {
            const int c = nesting.cluster_of(g);
            levels[c >= 0 ? level_of[c] : 0].graph.nodes[local_node[g]].gate = true;
        }
    for (int k = 0; k < m; ++k) {
        const DagEdge& e = graph.edges[k];
        if (!nesting.exists(e.from) || !nesting.exists(e.to)) continue;
        const auto level_at = [&](DagEnd end) {
            const int c = nesting.around(end);
            return c >= 0 ? level_of[c] : 0;
        };
        // Only a line between a cluster and its own contents spans two levels.
        if (level_at(e.from) != level_at(e.to)) continue;
        Level& level = levels[level_at(e.from)];
        const auto end_in_level = [&](DagEnd end) {
            if (!end.is_cluster) return DagEnd(local_node[end.index]);
            if (is_level[end.index]) return DagEnd(local_cluster[end.index]);
            return DagEnd::on_cluster(local_cluster[end.index]);
        };
        level::Edge edge = to_axes(e, level.dir);
        edge.from = end_in_level(e.from);
        edge.to = end_in_level(e.to);
        level.graph.edges.push_back(edge);
        level.edge_of.push_back(k);
    }

    // Lay out from the inside out: a finished level is a node of known size
    // in the one around it. Levels are numbered from the outside in.
    level::Spacing spacing;
    spacing.node = params.node_sep;
    spacing.rank = params.rank_sep;
    spacing.edge = params.edge_sep;
    spacing.label = params.label_sep;
    /// The frame of a cluster that is a level, around its contents.
    struct Frame {
        DagNodeSize size{};
        double top = 0.0;  ///< above the contents: the margin, or the title
        TitleSpot title{};
    };
    std::vector<Frame> frames(graph.clusters.size());
    const auto frame_around = [&](int c) {
        const DagCluster& cluster = graph.clusters[c];
        const Level& level = levels[level_of[c]];
        const DagNodeSize inner = level.size();
        const double sides = cluster.margin.left + cluster.margin.right;
        Frame frame;
        frame.size.w = std::max(cluster.min_width, inner.w + sides);
        frame.top = cluster.margin.top;
        if (const DagTitle& title = cluster.title; !title.ways.empty()) {
            // No edge joins what is in a level to anything around it, so only
            // the lines from gates can cross the title.
            std::vector<Stretch> lines;
            if (level.dir == FlowDir::Down)
                for (std::size_t i = 0; i < level.node_of.size(); ++i) {
                    if (!level.graph.nodes[i].gate) continue;
                    int around = nesting.cluster_of(level.node_of[i]);
                    while (around != c && graph.clusters[around].title.ways.empty()) around = parent[around];
                    if (around != c) continue;
                    const double x =
                        cluster.margin.left + (frame.size.w - sides - inner.w) / 2.0 + level.layout.centers[i].b;
                    lines.push_back({x, x});
                }
            std::vector<double> widths;
            for (const DagNodeSize& way : title.ways) widths.push_back(way.w);
            frame.title = place_title(widths, lines, title.pad, frame.size.w - title.pad);
            frame.top = title.above + title.ways[frame.title.way].h + title.below;
        }
        frame.size.h = std::max(cluster.min_height, inner.h + frame.top + cluster.margin.bottom);
        return frame;
    };
    for (std::size_t l = levels.size(); l-- > 0;) {
        Level& level = levels[l];
        for (std::size_t i = 0; i < level.node_of.size(); ++i)
            if (const int c = -1 - level.node_of[i]; c >= 0) {
                frames[c] = frame_around(c);
                level.graph.nodes[i].size = to_axes(frames[c].size, level.dir);
            }
        level.layout = level::lay_out(level.graph, spacing, account);
    }

    // And put them into each other from the outside in.
    result.centers.resize(graph.nodes.size());
    result.crowd.resize(graph.nodes.size(), 0);
    result.routes.resize(graph.edges.size());
    result.label_rects.resize(graph.edges.size());
    result.from_label_rects.resize(graph.edges.size());
    result.to_label_rects.resize(graph.edges.size());
    result.cluster_rects.resize(graph.clusters.size());
    result.title_rects.resize(graph.clusters.size());
    result.title_ways.assign(graph.clusters.size(), -1);
    for (Level& level : levels) {
        for (std::size_t i = 0; i < level.node_of.size(); ++i) {
            const Point center = level.to_screen(level.layout.centers[i]);
            if (level.node_of[i] >= 0) {
                result.centers[level.node_of[i]] = center;
                result.crowd[level.node_of[i]] = level.layout.crowd[i];
                continue;
            }
            const int c = -1 - level.node_of[i];
            const DagInsets& margin = graph.clusters[c].margin;
            const auto& [size, top, title] = frames[c];
            const RectF rect{center.x - size.w / 2.0, center.y - size.h / 2.0, size.w, size.h};
            result.cluster_rects[c] = rect;
            if (title.way >= 0) {
                const DagTitle& all = graph.clusters[c].title;
                const DagNodeSize& way = all.ways[title.way];
                result.title_rects[c] = {rect.x + title.at, rect.y + all.above, way.w, way.h};
                result.title_ways[c] = title.way;
            }
            Level& inner = levels[level_of[c]];
            inner.origin = {
                rect.x + margin.left + (rect.w - margin.left - margin.right - inner.size().w) / 2.0,
                rect.y + top + (rect.h - top - margin.bottom - inner.size().h) / 2.0};
        }
        for (std::size_t c = 0; c < level.cluster_of.size(); ++c) {
            result.cluster_rects[level.cluster_of[c]] = level.to_screen(level.layout.frames[c]);
            result.title_rects[level.cluster_of[c]] = level.to_screen(level.layout.titles[c].box);
            result.title_ways[level.cluster_of[c]] = level.layout.titles[c].way;
        }
        for (std::size_t k = 0; k < level.edge_of.size(); ++k) {
            const int e = level.edge_of[k];
            const std::vector<level::Spot> spots = std::move(level.layout.routes[k]);
            std::vector<Point> route;
            route.reserve(spots.size());
            for (const level::Spot& spot : spots) route.push_back(level.to_screen(spot));
            // A cluster that is a level was a node to this one, so a line to
            // it runs on inside; it has to end on the frame like any other.
            const auto frame = [&](DagEnd end) -> std::vector<Point> {
                if (!end.is_cluster || !is_level[end.index]) return {};
                const RectF& r = result.cluster_rects[end.index];
                return box_outline({r.x + r.w / 2.0, r.y + r.h / 2.0}, r.w, r.h);
            };
            result.routes[e] =
                clip_route(std::move(route), frame(graph.edges[e].from), frame(graph.edges[e].to));
            result.label_rects[e] = level.to_screen(level.layout.labels[k]);
            result.from_label_rects[e] = level.to_screen(level.layout.from_labels[k]);
            result.to_label_rects[e] = level.to_screen(level.layout.to_labels[k]);
        }
    }
    result.width = levels[0].size().w;
    result.height = levels[0].size().h;
    return result;
}

std::vector<DagNodeSize> missing_room(const DagGraph& graph, const DagParams& params, const DagResult& layout,
                                      double apart) {
    const std::vector<FlowDir> dir_of = cluster_directions(graph, params.dir);
    std::vector<DagNodeSize> missing(graph.nodes.size());
    bool any = false;
    for (std::size_t i = 0; i < layout.crowd.size(); ++i) {
        const int c = i < graph.node_cluster.size() ? graph.node_cluster[i] : -1;
        const bool upright = vertical(c >= 0 ? dir_of[static_cast<std::size_t>(c)] : params.dir);
        const double more = level::crowded_side(layout.crowd[i], apart) -
                            (upright ? graph.nodes[i].w : graph.nodes[i].h);
        if (more < 0.01) continue;
        (upright ? missing[i].w : missing[i].h) = more;
        any = true;
    }
    if (!any) missing.clear();
    return missing;
}

} // namespace cdiagram::detail
