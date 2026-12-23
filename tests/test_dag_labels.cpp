// ckplots cdiagram — layered layout: labels, loops, directions, bounds
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// What the layout promises beyond placing nodes: everything that takes room
// has its room. Each case states the geometry it expects of the numbers; the
// drawings made from them are checked in the tests of the diagram types.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include <cworks/microtest.hpp>

#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "dag_layout.hpp"

using cdiagram::detail::clip_route;
using cdiagram::detail::DagCluster;
using cdiagram::detail::DagCurve;
using cdiagram::detail::DagEdge;
using cdiagram::detail::DagEnd;
using cdiagram::detail::DagGraph;
using cdiagram::detail::DagNodeSize;
using cdiagram::detail::DagParams;
using cdiagram::detail::DagResult;
using cdiagram::detail::FlowDir;
using cdiagram::detail::layout_dag;
using cdiagram::detail::missing_room;
using cplot::Point;
using cplot::RectF;

namespace {

constexpr double kEps = 1e-6;
constexpr FlowDir kDirections[] = {FlowDir::Down, FlowDir::Up, FlowDir::Right, FlowDir::Left};
const DagNodeSize kBox{60.0, 30.0};
const DagNodeSize kLabel{80.0, 16.0};

RectF box_of(const DagResult& result, const DagGraph& graph, int node) {
    const Point c = result.centers[node];
    return {c.x - graph.nodes[node].w / 2.0, c.y - graph.nodes[node].h / 2.0, graph.nodes[node].w,
            graph.nodes[node].h};
}

bool overlaps(const RectF& a, const RectF& b) {
    return a.x < b.x + b.w - kEps && b.x < a.x + a.w - kEps && a.y < b.y + b.h - kEps &&
           b.y < a.y + a.h - kEps;
}

bool contains(const RectF& outer, const RectF& inner) {
    return inner.x >= outer.x - kEps && inner.y >= outer.y - kEps &&
           inner.x + inner.w <= outer.x + outer.w + kEps && inner.y + inner.h <= outer.y + outer.h + kEps;
}

/// Does the line touch the box, up to its very rim?
bool runs_through(const std::vector<Point>& route, const RectF& r) {
    for (std::size_t i = 0; i + 1 < route.size(); ++i) {
        const Point p = route[i], q = route[i + 1];
        double t0 = 0.0, t1 = 1.0;
        const auto clip = [&](double from, double delta, double lo, double hi) {
            if (delta == 0.0) return from > lo && from < hi;
            double a = (lo - from) / delta, b = (hi - from) / delta;
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a);
            t1 = std::min(t1, b);
            return t0 < t1;
        };
        if (clip(p.x, q.x - p.x, r.x + 0.01, r.x + r.w - 0.01) &&
            clip(p.y, q.y - p.y, r.y + 0.01, r.y + r.h - 0.01))
            return true;
    }
    return false;
}

/// Everything the header of dag_layout.hpp promises about what may touch what.
void check_clean(const DagGraph& graph, const DagResult& result) {
    struct Label { RectF rect; std::size_t edge; bool middle; };
    std::vector<Label> labels;
    const RectF canvas{0.0, 0.0, result.width, result.height};
    for (std::size_t k = 0; k < graph.edges.size(); ++k) {
        const auto add = [&](const RectF& rect, DagNodeSize wanted, bool middle) {
            if (wanted.w <= 0.0 || result.routes[k].empty()) return;
            CHECK_APPROX_EPS(rect.w, wanted.w, 1e-6);
            CHECK_APPROX_EPS(rect.h, wanted.h, 1e-6);
            CHECK(contains(canvas, rect));
            labels.push_back({rect, k, middle});
        };
        add(result.label_rects[k], graph.edges[k].label, true);
        add(result.from_label_rects[k], graph.edges[k].from_label, false);
        add(result.to_label_rects[k], graph.edges[k].to_label, false);
    }
    const int n = static_cast<int>(graph.nodes.size());
    for (int i = 0; i < n; ++i) {
        const RectF box = box_of(result, graph, i);
        CHECK(contains(canvas, box));
        for (int j = i + 1; j < n; ++j) CHECK(!overlaps(box, box_of(result, graph, j)));
        for (const Label& label : labels) CHECK(!overlaps(box, label.rect));
    }
    for (std::size_t a = 0; a < labels.size(); ++a)
        for (std::size_t b = a + 1; b < labels.size(); ++b)
            CHECK(!overlaps(labels[a].rect, labels[b].rect));
    for (std::size_t k = 0; k < graph.edges.size(); ++k) {
        for (const Point p : result.routes[k])
            CHECK(p.x >= -kEps && p.y >= -kEps && p.x <= result.width + kEps && p.y <= result.height + kEps);
        for (const Label& label : labels)
            if (label.edge != k || !label.middle) CHECK(!runs_through(result.routes[k], label.rect));
        const DagEdge& e = graph.edges[k];
        for (int i = 0; i < n; ++i) {
            if ((!e.from.is_cluster && e.from.index == i) || (!e.to.is_cluster && e.to.index == i)) continue;
            CHECK(!runs_through(result.routes[k], box_of(result, graph, i)));
        }
    }
}

DagResult laid_out(DagGraph& graph, FlowDir dir = FlowDir::Down) {
    DagParams params;
    params.dir = dir;
    DagResult result = layout_dag(graph, params);
    check_clean(graph, result);
    return result;
}

DagCluster framed(int parent = -1, std::optional<FlowDir> dir = std::nullopt) {
    DagCluster cluster;
    cluster.parent = parent;
    cluster.margin = {12.0, 12.0, 30.0, 12.0};
    cluster.dir = dir;
    return cluster;
}

DagEdge labelled(DagEnd from, DagEnd to, DagNodeSize label = kLabel) {
    DagEdge edge{from, to};
    edge.label = label;
    return edge;
}

} // namespace

TEST_CASE("the label of an edge stands on its line, clear of both nodes, in every direction") {
    for (const FlowDir dir : kDirections) {
        DagGraph graph;
        graph.nodes = {kBox, kBox};
        graph.edges = {labelled(0, 1, {220.0, 40.0})};
        const DagResult result = laid_out(graph, dir);
        const RectF label = result.label_rects[0];
        const Point middle{label.x + label.w / 2.0, label.y + label.h / 2.0};
        // On the line, which is straight here, and between the nodes.
        CHECK_APPROX_EPS(middle.x, (result.centers[0].x + result.centers[1].x) / 2.0, 1e-6);
        CHECK_APPROX_EPS(middle.y, (result.centers[0].y + result.centers[1].y) / 2.0, 1e-6);
        // Room for an arrowhead on both sides of it.
        const RectF grown{label.x - 16.0, label.y - 16.0, label.w + 32.0, label.h + 32.0};
        const bool across = dir == FlowDir::Down || dir == FlowDir::Up;
        for (int i = 0; i < 2; ++i) {
            RectF box = box_of(result, graph, i);
            if (across) box = {box.x, box.y, box.w, box.h};
            CHECK(!overlaps(grown, box));
        }
    }
}

TEST_CASE("labels side by side and labels of long edges have their own room") {
    for (const FlowDir dir : kDirections) {
        DagGraph graph;
        graph.nodes = std::vector<DagNodeSize>(8, kBox);
        graph.edges = {labelled(0, 1), labelled(0, 2, {140.0, 16.0}), labelled(0, 3), labelled(1, 4),
                       labelled(2, 4), labelled(3, 5), labelled(0, 6, {120.0, 34.0}), labelled(4, 6),
                       labelled(5, 6), labelled(0, 5), {6, 7}, labelled(1, 7)};
        laid_out(graph, dir);
    }
}

TEST_CASE("the small labels at the ends of an edge stand beside it, next to their node") {
    for (const FlowDir dir : kDirections) {
        DagGraph graph;
        graph.nodes = {kBox, kBox, kBox};
        DagEdge edge = labelled(0, 1);
        edge.from_label = {20.0, 14.0};
        edge.to_label = {30.0, 14.0};
        DagEdge back = edge;  // the same against the flow
        back.from = 1;
        back.to = 0;
        DagEdge other = edge;
        other.to = 2;
        graph.edges = {edge, back, other};
        const DagResult result = laid_out(graph, dir);
        const auto distance = [&](const RectF& r, int node) {
            const RectF box = box_of(result, graph, node);
            const double dx = std::max({0.0, box.x - r.x - r.w, r.x - box.x - box.w});
            const double dy = std::max({0.0, box.y - r.y - r.h, r.y - box.y - box.h});
            return std::max(dx, dy);
        };
        CHECK(distance(result.from_label_rects[0], 0) < distance(result.from_label_rects[0], 1));
        CHECK(distance(result.to_label_rects[0], 1) < distance(result.to_label_rects[0], 0));
        CHECK(distance(result.from_label_rects[1], 1) < distance(result.from_label_rects[1], 0));
        CHECK(distance(result.to_label_rects[1], 0) < distance(result.to_label_rects[1], 1));
    }
}

TEST_CASE("edges between the same two nodes run apart, whichever way they point") {
    for (const FlowDir dir : kDirections) {
        DagGraph graph;
        graph.nodes = {kBox, kBox};
        graph.edges = {{0, 1}, {0, 1}, {1, 0}, {0, 1}};
        const DagResult result = laid_out(graph, dir);
        // Halfway between the nodes no two of them come close.
        const bool across = dir == FlowDir::Down || dir == FlowDir::Up;
        const double half = across ? (result.centers[0].y + result.centers[1].y) / 2.0
                                   : (result.centers[0].x + result.centers[1].x) / 2.0;
        std::vector<double> places;
        for (const std::vector<Point>& route : result.routes)
            for (std::size_t i = 0; i + 1 < route.size(); ++i) {
                const double a = across ? route[i].y : route[i].x, b = across ? route[i + 1].y : route[i + 1].x;
                if ((a <= half) == (b <= half)) continue;
                const double t = (half - a) / (b - a);
                const double p = across ? route[i].x : route[i].y, q = across ? route[i + 1].x : route[i + 1].y;
                places.push_back(p + (q - p) * t);
            }
        REQUIRE(places.size() == 4u);
        std::sort(places.begin(), places.end());
        for (std::size_t i = 0; i + 1 < places.size(); ++i) CHECK(places[i + 1] - places[i] >= 10.0);
    }
}

TEST_CASE("the label of an end stands beside the line it belongs to") {
    // Four lines between the same two nodes. They begin and end next to each
    // other, and each label has to follow its own line there.
    for (const FlowDir dir : kDirections)
        for (const double breadth : {300.0, 40.0}) {
            const bool upright = dir == FlowDir::Down || dir == FlowDir::Up;
            DagGraph graph;
            graph.nodes.assign(2, upright ? DagNodeSize{breadth, 30.0} : DagNodeSize{30.0, breadth});
            graph.edges = {labelled(0, 1), labelled(0, 1), {1, 0}, {0, 1}};
            graph.edges[1].from_label = graph.edges[1].to_label = {14.0, 12.0};
            graph.edges[2].from_label = {20.0, 12.0};
            graph.edges[3].to_label = {8.0, 12.0};
            const DagResult result = laid_out(graph, dir);
            // Where a line meets its node, and an arrowhead there.
            const auto end_at = [&](std::size_t k, bool first) {
                const DagEdge& e = graph.edges[k];
                const RectF a = box_of(result, graph, e.from.index), b = box_of(result, graph, e.to.index);
                const std::vector<Point> route =
                    clip_route(result.routes[k], result.centers[e.from.index], a.w, a.h,
                               result.centers[e.to.index], b.w, b.h);
                return first ? route.front() : route.back();
            };
            std::vector<RectF> heads;
            for (std::size_t k = 0; k < graph.edges.size(); ++k)
                for (const bool first : {true, false}) {
                    const Point p = end_at(k, first);
                    const Point other = result.centers[(first ? graph.edges[k].to : graph.edges[k].from).index];
                    if (upright) heads.push_back({p.x - 4.0, other.y > p.y ? p.y : p.y - 9.0, 8.0, 9.0});
                    else heads.push_back({other.x > p.x ? p.x : p.x - 9.0, p.y - 4.0, 9.0, 8.0});
                }
            for (std::size_t k = 0; k < graph.edges.size(); ++k)
                for (const bool first : {true, false}) {
                    const RectF& label = (first ? result.from_label_rects : result.to_label_rects)[k];
                    if (label.w <= 0.0) continue;
                    for (const RectF& head : heads) CHECK(!overlaps(head, label));
                    if (breadth < 100.0) continue;
                    const Point p = end_at(k, first);
                    CHECK_APPROX_EPS(upright ? label.x - p.x : label.y - p.y, 8.0, 0.01);
                }
        }
}

TEST_CASE("the label of an end stands near its node, however far the line goes") {
    for (const FlowDir dir : kDirections) {
        const bool upright = dir == FlowDir::Down || dir == FlowDir::Up;
        // A node with lines to six that stand far to either side, one of them
        // in a frame, and lines from all of them to a last one.
        DagGraph graph;
        graph.nodes = {kBox};
        graph.nodes.resize(7, DagNodeSize{120.0, 90.0});
        graph.nodes.push_back(kBox);
        graph.clusters = {DagCluster{}};
        graph.clusters[0].margin = {8.0, 8.0, 20.0, 8.0};
        graph.node_cluster = {-1, -1, -1, -1, -1, -1, 0, -1};
        for (int i = 1; i <= 6; ++i) {
            DagEdge out{0, i}, in{i, 7};
            out.from_label = out.to_label = in.from_label = in.to_label = {14.0, 12.0};
            graph.edges.push_back(out);
            graph.edges.push_back(in);
        }
        // The nodes are as long as six lines need, as they are in every diagram.
        DagParams params;
        params.dir = dir;
        const std::vector<DagNodeSize> missing = missing_room(graph, params, layout_dag(graph, params));
        for (std::size_t i = 0; i < missing.size(); ++i)
            graph.nodes[i] = {graph.nodes[i].w + missing[i].w, graph.nodes[i].h + missing[i].h};
        const DagResult result = laid_out(graph, dir);
        // Side by side, six of them take this much to either side of the node.
        const double room = 3.0 * (14.0 + 8.0 + DagParams{}.edge_sep);
        // Three lines to each side turn there on tracks of their own.
        const double turn = 20.0 + 2.0 * 7.0;
        for (std::size_t k = 0; k < graph.edges.size(); ++k)
            for (const bool first : {true, false}) {
                const DagEnd end = first ? graph.edges[k].from : graph.edges[k].to;
                if (end.index != 0 && end.index != 7) continue;
                const RectF label = (first ? result.from_label_rects : result.to_label_rects)[k];
                const RectF box = box_of(result, graph, end.index);
                const Point middle = result.centers[end.index];
                const double across = upright ? label.x + label.w / 2.0 - middle.x : label.y + label.h / 2.0 - middle.y;
                const double along = upright ? std::max(box.y - label.y - label.h, label.y - box.y - box.h)
                                             : std::max(box.x - label.x - label.w, label.x - box.x - box.w);
                CHECK(std::abs(across) < room);
                CHECK(along > 0.0 && along < turn);
            }
    }
}

TEST_CASE("the label of an end stays with its node beside other lines and frames") {
    const DagNodeSize text{14.0, 12.0};
    for (const FlowDir dir : kDirections) {
        const bool upright = dir == FlowDir::Down || dir == FlowDir::Up;
        // The line of 1 has to cross that from 0 to 4. A frame begins at 2, so
        // it goes past node 5 already where the line to that one arrives.
        DagGraph graph;
        graph.nodes = {{60.0, 60.0}, kBox, kBox, kBox, kBox, kBox, kBox};
        graph.clusters = {DagCluster{}};
        graph.clusters[0].margin = {8.0, 8.0, 20.0, 8.0};
        graph.node_cluster = {-1, -1, 0, -1, -1, 0, -1};
        graph.edges = {{0, 2}, {0, 3}, {0, 4}, {1, 3}, {4, 5}, {6, 4}};
        graph.edges[2].from_label = graph.edges[4].to_label = text;
        const DagResult result = laid_out(graph, dir);
        const auto beside = [&](const RectF& label, int node) {
            const RectF box = box_of(result, graph, node);
            return upright ? label.x <= box.x + box.w + 8.0 && label.x + label.w >= box.x
                           : label.y <= box.y + box.h + 8.0 && label.y + label.h >= box.y;
        };
        CHECK(beside(result.from_label_rects[2], 0));
        CHECK(beside(result.to_label_rects[4], 5));
        CHECK(contains(result.cluster_rects[0], result.to_label_rects[4]));
    }
}

TEST_CASE("a self-loop has room beside its node, and so has its label") {
    for (const FlowDir dir : kDirections) {
        DagGraph graph;
        graph.nodes = {kBox, kBox, kBox, kBox};
        graph.edges = {{0, 1}, {0, 2}, {0, 3}, {1, 1}, labelled(2, 2), labelled(2, 2), labelled(3, 3)};
        const DagResult result = laid_out(graph, dir);
        for (std::size_t k = 3; k < graph.edges.size(); ++k) {
            const int node = graph.edges[k].from.index;
            const RectF box = box_of(result, graph, node);
            const std::vector<Point> route =
                clip_route(result.routes[k], result.centers[node], box.w, box.h, result.centers[node],
                           box.w, box.h);
            REQUIRE(route.size() > 3u);
            // Cut at the node, it leaves and returns at its rim, apart, and
            // stays outside between.
            CHECK(!overlaps(box, {route[1].x, route[1].y, 0.0, 0.0}));
            CHECK(std::abs(route.front().x - route.back().x) + std::abs(route.front().y - route.back().y) > 8.0);
            double reach = 0.0;
            for (const Point p : route)
                reach = std::max({reach, box.x - p.x, p.x - box.x - box.w, box.y - p.y, p.y - box.y - box.h});
            CHECK(reach >= 20.0);
        }
    }
}

TEST_CASE("a self-loop has room for the labels of its ends, each at its own end") {
    const DagNodeSize tall{60.0, 160.0};
    for (const FlowDir dir : kDirections)
        for (const DagNodeSize node : {kBox, tall, DagNodeSize{160.0, 160.0}}) {
            DagGraph graph;
            graph.nodes = {node, kBox, node};
            graph.edges = {{0, 1}, {0, 2}, {0, 0}, {0, 0}, {2, 2}, {2, 2}, {2, 2}};
            for (std::size_t k = 2; k < graph.edges.size(); ++k) {
                if (k != 3) graph.edges[k].from_label = {24.0, 14.0};
                if (k != 5) graph.edges[k].to_label = {40.0, 14.0};
                if (k != 4) graph.edges[k].label = kLabel;
            }
            const DagResult result = laid_out(graph, dir);
            for (std::size_t k = 2; k < graph.edges.size(); ++k) {
                const auto apart = [](const RectF& r, Point p) {
                    return std::max({r.x - p.x, p.x - r.x - r.w, 0.0}) + std::max({r.y - p.y, p.y - r.y - r.h, 0.0});
                };
                const Point first = result.routes[k].front(), last = result.routes[k].back();
                if (graph.edges[k].from_label.w > 0.0)
                    CHECK(apart(result.from_label_rects[k], first) < apart(result.from_label_rects[k], last));
                if (graph.edges[k].to_label.w > 0.0)
                    CHECK(apart(result.to_label_rects[k], last) < apart(result.to_label_rects[k], first));
            }
        }
}

TEST_CASE("self-loops pass around each other's labels on a node of the size they ask for") {
    for (const FlowDir dir : kDirections)
        for (const double mark : {0.0, 21.0}) {
            DagGraph graph;
            graph.nodes = {kBox, kBox, kBox};
            graph.clusters.resize(1);
            graph.clusters[0].margin = {8.0, 8.0, 20.0, 8.0};
            graph.clusters[0].dir = FlowDir::Right;  // the side is another one in here
            graph.node_cluster = {-1, 0, -1};
            for (const int node : {0, 1})
                for (int i = 0; i < 3; ++i) {
                    DagEdge loop = labelled(node, node);
                    loop.from_label = {24.0, 14.0};
                    loop.to_label = {40.0, 14.0};
                    loop.from_mark = loop.to_mark = mark;
                    graph.edges.push_back(loop);
                }
            const std::vector<double> sides = cdiagram::detail::loop_sides(graph, dir);
            REQUIRE(sides.size() == 3u);
            CHECK(sides[0] > 100.0 && sides[1] > 100.0);
            CHECK_EQ(sides[2], 0.0);
            (dir == FlowDir::Down || dir == FlowDir::Up ? graph.nodes[0].h : graph.nodes[0].w) = sides[0];
            graph.nodes[1].w = sides[1];
            const DagResult result = laid_out(graph, dir);
            for (const std::size_t k : {0u, 1u, 3u, 4u}) {
                RectF around{result.routes[k + 1][0].x, result.routes[k + 1][0].y, 0.0, 0.0};
                for (const Point p : result.routes[k + 1]) {
                    const double right = std::max(around.x + around.w, p.x), low = std::max(around.y + around.h, p.y);
                    around = {std::min(around.x, p.x), std::min(around.y, p.y), 0.0, 0.0};
                    around.w = right - around.x;
                    around.h = low - around.y;
                }
                for (const std::vector<RectF>* rects :
                     {&result.label_rects, &result.from_label_rects, &result.to_label_rects})
                    CHECK(contains(around, (*rects)[k]));
            }
        }
}

namespace {

/// Where the line of edge `k` meets what it joins, first and last, and the line
/// between.
std::vector<Point> visible_route(const DagResult& result, const DagGraph& graph, std::size_t k) {
    const auto outline = [&](DagEnd end) -> std::vector<Point> {
        if (end.is_cluster) return {};  // it ends on the frame already
        const RectF box = box_of(result, graph, end.index);
        return cdiagram::detail::box_outline(result.centers[end.index], box.w, box.h);
    };
    return clip_route(result.routes[k], outline(graph.edges[k].from), outline(graph.edges[k].to));
}

/// How far `route` runs straight from its first point.
double straight_length(const std::vector<Point>& route) {
    double length = 0.0;
    for (std::size_t i = 1; i < route.size(); ++i) {
        const double dx = std::abs(route[i].x - route[0].x), dy = std::abs(route[i].y - route[0].y);
        if (dx > 1e-6 && dy > 1e-6) break;
        length = std::max(dx, dy);
    }
    return length;
}

/// Every line runs straight from both ends for as long as its marks are.
void check_marks(const DagGraph& graph, const DagResult& result) {
    for (std::size_t k = 0; k < graph.edges.size(); ++k) {
        if (result.routes[k].empty()) continue;
        std::vector<Point> route = visible_route(result, graph, k);
        CHECK(straight_length(route) >= graph.edges[k].from_mark - 1e-6);
        std::reverse(route.begin(), route.end());
        CHECK(straight_length(route) >= graph.edges[k].to_mark - 1e-6);
    }
}

DagEdge marked(DagEnd from, DagEnd to, double from_mark, double to_mark) {
    DagEdge edge{from, to};
    edge.from_mark = from_mark;
    edge.to_mark = to_mark;
    return edge;
}

} // namespace

TEST_CASE("a line runs straight along the marks at its ends") {
    for (const FlowDir dir : kDirections) {
        // Nodes of different depth, lines that go far across, over several
        // ranks, back against the flow, and past each other.
        DagGraph graph;
        graph.nodes = {{60, 30}, {90, 90}, {30, 14}, {120, 40}, {40, 60}, {50, 20}, {50, 20}};
        graph.edges = {marked(0, 1, 21, 16), marked(0, 2, 0, 21), marked(0, 3, 13, 0),
                       marked(1, 4, 21, 21), marked(2, 4, 40, 9), marked(3, 4, 8, 30),
                       marked(4, 0, 21, 16), marked(0, 4, 21, 21), marked(5, 2, 21, 21),
                       marked(6, 2, 13, 21), marked(0, 0, 21, 21)};
        graph.edges[1].label = kLabel;
        graph.edges[3].from_label = graph.edges[3].to_label = {20, 12};
        graph.edges[9].to_label = {20, 12};
        check_marks(graph, laid_out(graph, dir));
        for (const DagCurve curve : {DagCurve::Linear, DagCurve::Step, DagCurve::StepBefore, DagCurve::StepAfter}) {
            for (DagEdge& edge : graph.edges) edge.curve = curve;
            check_marks(graph, laid_out(graph, dir));
        }
    }
}

TEST_CASE("marks have their room at the frame of a cluster too") {
    for (const FlowDir dir : kDirections)
        for (const std::optional<FlowDir> own : {std::optional<FlowDir>(), std::optional<FlowDir>(FlowDir::Right)}) {
            DagGraph graph;
            graph.nodes.assign(8, kBox);
            graph.clusters.resize(3);
            graph.clusters[0].margin = graph.clusters[1].margin = {8, 8, 20, 8};
            graph.clusters[1].parent = 0;
            graph.clusters[1].dir = own;
            graph.clusters[2].margin = {8, 8, 20, 8};
            graph.node_cluster = {-1, -1, 0, 1, 1, 2, -1, -1};
            graph.edges = {marked(0, DagEnd::on_cluster(0), 21, 21), marked(1, DagEnd::on_cluster(0), 13, 21),
                           marked(1, DagEnd::on_cluster(1), 13, 30), marked(DagEnd::on_cluster(0), 6, 21, 21),
                           marked(DagEnd::on_cluster(1), 7, 16, 21), marked(3, 4, 21, 21),
                           marked(DagEnd::on_cluster(0), DagEnd::on_cluster(2), 21, 21),
                           marked(DagEnd::on_cluster(2), DagEnd::on_cluster(2), 21, 13), {0, 1}};
            check_marks(graph, laid_out(graph, dir));
        }
}

TEST_CASE("marks at the same side stand next to each other") {
    constexpr double kWide = 13.0;
    for (const FlowDir dir : kDirections) {
        const bool upright = dir == FlowDir::Down || dir == FlowDir::Up;
        for (const double room : {17.0, 4.0}) {
            // Five lines to other nodes, three of them parallel, and two loops:
            // on a node that has the room for their marks, and on one that has
            // not, where they are still in order and on the node.
            DagGraph graph;
            graph.nodes.assign(4, DagNodeSize{5 * room, 5 * room});
            graph.edges = {marked(0, 1, 21, 21), marked(0, 1, 21, 21), marked(0, 1, 21, 21), marked(0, 2, 21, 21),
                           marked(0, 3, 21, 21), marked(3, 3, 21, 21), marked(3, 3, 21, 21)};
            const DagResult result = laid_out(graph, dir);
            check_marks(graph, result);
            std::vector<double> at;
            const RectF box = box_of(result, graph, 0);
            for (std::size_t k = 0; k < 5; ++k) {
                const Point p = visible_route(result, graph, k).front();
                CHECK(upright ? p.x >= box.x && p.x <= box.x + box.w : p.y >= box.y && p.y <= box.y + box.h);
                at.push_back(upright ? p.x : p.y);
            }
            std::sort(at.begin(), at.end());
            for (std::size_t i = 1; i < at.size(); ++i) CHECK(at[i] - at[i - 1] > (room > 10.0 ? kWide : 0.5));
            std::vector<double> loops;
            for (std::size_t k = 5; k < 7; ++k) {
                const std::vector<Point> route = visible_route(result, graph, k);
                REQUIRE(route.size() > 2u);
                for (const Point p : {route.front(), route.back()}) loops.push_back(upright ? p.y : p.x);
            }
            std::sort(loops.begin(), loops.end());
            for (std::size_t i = 1; i < loops.size(); ++i) CHECK(loops[i] - loops[i - 1] > (room > 10.0 ? kWide : 0.5));
        }
    }
}

TEST_CASE("the length of a mark is bounded, and no mark changes nothing") {
    const auto with = [](double length) {
        DagGraph graph;
        graph.nodes = {kBox, kBox, kBox, kBox};
        graph.clusters.resize(1);
        graph.clusters[0].margin = {8, 8, 20, 8};
        graph.node_cluster = {-1, -1, -1, 0};
        graph.edges = {{0, 1}, {0, 2}, labelled(1, 1), labelled(0, 1), {1, DagEnd::on_cluster(0)}, {2, 0}};
        for (DagEdge& edge : graph.edges) edge.from_mark = edge.to_mark = length;
        return layout_dag(graph, DagParams{});
    };
    const auto same = [](const DagResult& a, const DagResult& b) {
        if (a.width != b.width || a.height != b.height) return false;
        for (std::size_t k = 0; k < a.routes.size(); ++k) {
            if (a.routes[k].size() != b.routes[k].size()) return false;
            for (std::size_t i = 0; i < a.routes[k].size(); ++i)
                if (a.routes[k][i].x != b.routes[k][i].x || a.routes[k][i].y != b.routes[k][i].y) return false;
        }
        return true;
    };
    constexpr double kInf = std::numeric_limits<double>::infinity();
    const DagResult none = with(0.0), longest = with(64.0);
    for (const double length : {-0.0, -1.0, -1e300, -kInf, std::numeric_limits<double>::quiet_NaN()})
        CHECK(same(with(length), none));
    for (const double length : {65.0, 1e300, kInf}) CHECK(same(with(length), longest));
    CHECK(!same(none, longest));
    CHECK(none.height < longest.height);
}

TEST_CASE("an edge spans as many ranks as it asks for") {
    DagGraph graph;
    graph.nodes = {kBox, kBox, kBox};
    graph.edges = {{0, 1}, {0, 2}};
    graph.edges[1].min_length = 3;
    const DagResult result = laid_out(graph);
    const double one = result.centers[1].y - result.centers[0].y;
    CHECK(result.centers[2].y - result.centers[0].y >= 2.0 * one);
}

TEST_CASE("lines that meet a frame at its corner do so next to each other") {
    // Both lie to the right of the frame they lead to.
    for (const FlowDir dir : kDirections) {
        DagGraph graph;
        graph.nodes = {kBox, kBox, kBox, kBox, kBox};
        graph.node_cluster = {-1, -1, -1, -1, 0};
        graph.clusters = {framed()};
        for (int i = 0; i < 4; ++i) graph.edges.push_back(labelled(i, DagEnd::on_cluster(0)));
        const DagResult result = laid_out(graph, dir);
        const bool across_x = dir == FlowDir::Down || dir == FlowDir::Up;
        std::vector<double> tips;
        for (const std::vector<Point>& route : result.routes)
            tips.push_back(across_x ? route.back().x : route.back().y);
        std::sort(tips.begin(), tips.end());
        for (std::size_t i = 1; i < tips.size(); ++i) CHECK(tips[i] - tips[i - 1] > 8.0);
    }
}

TEST_CASE("the direction of each cluster is known before the layout") {
    // 0 and 1 in the first cluster, 2 in one inside the second, 3 outside.
    DagGraph graph;
    graph.nodes = {kBox, kBox, kBox, kBox};
    graph.node_cluster = {0, 0, 2, -1};
    graph.clusters = {framed(-1, FlowDir::Right), framed(-1, FlowDir::Left), framed(1, std::nullopt)};
    graph.edges = {labelled(0, 1), labelled(3, DagEnd::on_cluster(0)), labelled(3, DagEnd::on_cluster(1))};
    using Directions = std::vector<FlowDir>;
    // Links to a cluster as a whole leave it its direction, which what lies
    // in it takes over.
    CHECK(cdiagram::detail::cluster_directions(graph, FlowDir::Down) ==
          (Directions{FlowDir::Right, FlowDir::Left, FlowDir::Left}));
    // A link out of what lies in it takes it away.
    graph.edges.push_back(labelled(2, 3));
    CHECK(cdiagram::detail::cluster_directions(graph, FlowDir::Down) ==
          (Directions{FlowDir::Right, FlowDir::Down, FlowDir::Down}));
    CHECK(cdiagram::detail::cluster_directions(DagGraph{}, FlowDir::Down).empty());
}

TEST_CASE("a cluster nothing leaves keeps its own direction") {
    // 0 --> 1 inside the cluster, 2 --> the cluster as a whole.
    for (const FlowDir outside : kDirections)
        for (const FlowDir inside : kDirections) {
            DagGraph graph;
            graph.nodes = {kBox, kBox, kBox};
            graph.node_cluster = {0, 0, -1};
            graph.clusters = {framed(-1, inside)};
            graph.edges = {labelled(0, 1), labelled(2, DagEnd::on_cluster(0))};
            const DagResult result = laid_out(graph, outside);
            const auto flows = [&](Point a, Point b, FlowDir dir) {
                switch (dir) {
                case FlowDir::Down: return b.y - a.y > 40.0 && std::abs(b.x - a.x) < 1.0;
                case FlowDir::Up: return a.y - b.y > 40.0 && std::abs(b.x - a.x) < 1.0;
                case FlowDir::Right: return b.x - a.x > 40.0 && std::abs(b.y - a.y) < 1.0;
                case FlowDir::Left: return a.x - b.x > 40.0 && std::abs(b.y - a.y) < 1.0;
                }
                return false;
            };
            CHECK(flows(result.centers[0], result.centers[1], inside));
            const RectF frame = result.cluster_rects[0];
            CHECK(contains(frame, box_of(result, graph, 0)));
            CHECK(contains(frame, box_of(result, graph, 1)));
            CHECK(!overlaps(frame, box_of(result, graph, 2)));
            // The line to it ends on the frame, not at something inside.
            const Point tip = result.routes[1].back();
            const double off = std::min({std::abs(tip.x - frame.x), std::abs(tip.x - frame.x - frame.w),
                                         std::abs(tip.y - frame.y), std::abs(tip.y - frame.y - frame.h)});
            CHECK(off < 1e-6);
        }
}

TEST_CASE("a cluster with a link out of it follows the direction around it") {
    DagGraph graph;
    graph.nodes = {kBox, kBox, kBox};
    graph.node_cluster = {0, 0, -1};
    graph.clusters = {framed(-1, FlowDir::Right)};
    graph.edges = {{0, 1}, {1, 2}};
    const DagResult result = laid_out(graph);
    CHECK_APPROX_EPS(result.centers[0].x, result.centers[1].x, 1e-6);
    CHECK(result.centers[1].y > result.centers[0].y + 40.0);
}

TEST_CASE("directions nest: each cluster asks only what is around it") {
    // The outer cluster runs left to right, the one inside it top down. One
    // more inside is linked to its neighbour and follows it.
    DagGraph graph;
    graph.nodes = std::vector<DagNodeSize>(6, kBox);
    graph.clusters = {framed(-1, FlowDir::Right), framed(0, FlowDir::Down), framed(0, FlowDir::Up)};
    graph.node_cluster = {1, 1, 2, 2, 0, -1};
    graph.edges = {{0, 1}, {2, 3}, {3, 4}, {DagEnd::on_cluster(1), DagEnd::on_cluster(2)},
                   {5, DagEnd::on_cluster(0)}};
    const DagResult result = laid_out(graph);
    CHECK(result.centers[1].y > result.centers[0].y + 40.0);
    CHECK_APPROX_EPS(result.centers[0].x, result.centers[1].x, 1e-6);
    CHECK(result.centers[3].x > result.centers[2].x + 40.0);
    CHECK(result.centers[4].x > result.centers[3].x + 40.0);
    CHECK(contains(result.cluster_rects[0], result.cluster_rects[1]));
    CHECK(contains(result.cluster_rects[0], result.cluster_rects[2]));
    CHECK(!overlaps(result.cluster_rects[1], result.cluster_rects[2]));
    CHECK(result.cluster_rects[0].y > box_of(result, graph, 5).y + 40.0);
}

TEST_CASE("no cluster swallows a node or a frame it does not hold") {
    // Three clusters whose members alternate in what a sweep over the lines
    // alone would find.
    for (const FlowDir dir : kDirections) {
        DagGraph graph;
        graph.nodes = std::vector<DagNodeSize>(12, kBox);
        graph.clusters = {framed(), framed(), framed(1)};
        graph.node_cluster = {-1, 0, 1, 0, 1, 2, 2, -1, 0, 1, -1, 2};
        graph.edges = {{0, 1}, {0, 2}, {0, 3}, {0, 4}, {1, 5}, {2, 8}, labelled(3, 9), labelled(4, 6),
                       {5, 7}, {8, 10}, labelled(9, 11), {7, 10}, labelled(7, DagEnd::on_cluster(2)),
                       {DagEnd::on_cluster(0), 10}};
        const DagResult result = laid_out(graph, dir);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 12; ++i) {
                bool inside = false;
                for (int x = graph.node_cluster[i]; x >= 0; x = graph.clusters[x].parent)
                    inside = inside || x == c;
                if (inside) CHECK(contains(result.cluster_rects[c], box_of(result, graph, i)));
                else CHECK(!overlaps(result.cluster_rects[c], box_of(result, graph, i)));
            }
        CHECK(!overlaps(result.cluster_rects[0], result.cluster_rects[1]));
        CHECK(contains(result.cluster_rects[1], result.cluster_rects[2]));
    }
}

TEST_CASE("a cluster and a node that share their ranks are joined across") {
    // 2 comes after 0 and before 1, which are both in the cluster; no order
    // of ranks puts it before or after the whole of it.
    for (const FlowDir dir : kDirections) {
        DagGraph graph;
        graph.nodes = {kBox, kBox, kBox};
        graph.node_cluster = {0, 0, -1};
        graph.clusters = {framed()};
        graph.edges = {{0, 2}, {2, 1}, labelled(2, DagEnd::on_cluster(0))};
        const DagResult result = laid_out(graph, dir);
        CHECK(!result.routes[2].empty());
        CHECK(!overlaps(result.cluster_rects[0], box_of(result, graph, 2)));
    }
}

TEST_CASE("a line between a cluster and what it holds is not made up") {
    DagGraph graph;
    graph.nodes = {kBox, kBox};
    graph.node_cluster = {0, 0};
    graph.clusters = {framed()};
    graph.edges = {{0, 1}, {0, DagEnd::on_cluster(0)}, {DagEnd::on_cluster(0), DagEnd::on_cluster(0)}};
    const DagResult result = laid_out(graph);
    CHECK(result.routes[1].empty());
    CHECK(!result.routes[2].empty());  // but a frame can have a loop
}

TEST_CASE("parts that nothing joins stand side by side and do not touch") {
    DagGraph graph;
    graph.nodes = {kBox, kBox, {200.0, 300.0}, kBox, kBox};
    graph.edges = {labelled(0, 1), {2, 3}};
    const DagResult result = laid_out(graph);
    // The tall node does not stretch the part beside it.
    CHECK(result.centers[1].y - result.centers[0].y < 100.0);
}

TEST_CASE("routes with straight, stepped and linear corners stay on their way") {
    for (const DagCurve curve : {DagCurve::Linear, DagCurve::Step, DagCurve::StepBefore, DagCurve::StepAfter})
        for (const FlowDir dir : kDirections) {
            DagGraph graph;
            graph.nodes = std::vector<DagNodeSize>(6, kBox);
            graph.edges = {labelled(0, 1), {0, 2}, {0, 3}, {1, 4}, {2, 5}, labelled(0, 5), {5, 0}};
            for (DagEdge& e : graph.edges) e.curve = curve;
            const DagResult result = laid_out(graph, dir);
            if (curve == DagCurve::Linear) continue;
            for (const std::vector<Point>& route : result.routes)
                for (std::size_t i = 0; i + 1 < route.size(); ++i)
                    CHECK(std::abs(route[i].x - route[i + 1].x) < 1e-9 ||
                          std::abs(route[i].y - route[i + 1].y) < 1e-9);
        }
}

TEST_CASE("the largest graphs the layout accepts are laid out in time") {
    const auto milliseconds = [](DagGraph& graph) {
        const auto start = std::chrono::steady_clock::now();
        const DagResult result = layout_dag(graph, DagParams{});
        CHECK(result.width > 0.0);
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    // Generous limits: this has to hold in a debug build under a sanitizer.
    {
        DagGraph chain;  // a thousand nodes in a row, each with a label
        chain.nodes = std::vector<DagNodeSize>(1024, kBox);
        for (int i = 0; i + 1 < 1024; ++i) chain.edges.push_back(labelled(i, i + 1));
        CHECK(milliseconds(chain) < 20000.0);
    }
    {
        DagGraph star;  // everything from one node
        star.nodes = std::vector<DagNodeSize>(1024, kBox);
        for (int i = 1; i < 1024; ++i) star.edges.push_back(labelled(0, i));
        CHECK(milliseconds(star) < 20000.0);
    }
    {
        DagGraph dense;  // 4,096 lines, most of them many ranks long
        dense.nodes = std::vector<DagNodeSize>(200, kBox);
        for (int k = 0; k < 4096; ++k) dense.edges.push_back({k % 199, k % 199 + 1 + k % 7 % (199 - k % 199)});
        CHECK(milliseconds(dense) < 60000.0);
    }
}

TEST_CASE("a graph too large to route is refused, not half drawn") {
    DagGraph graph;  // lines across a chain a thousand ranks long
    graph.nodes = std::vector<DagNodeSize>(1024, kBox);
    for (int i = 0; i + 1 < 1024; ++i) graph.edges.push_back({i, i + 1});
    for (int k = 0; k < 3000; ++k) graph.edges.push_back({k % 100, 1023 - k % 90});
    CHECK_THROWS_AS(layout_dag(graph, DagParams{}), cdiagram::Error);
}

TEST_CASE("clip_route cuts a line where it leaves one outline and meets the other") {
    using cdiagram::detail::box_outline;
    using cdiagram::detail::circle_outline;
    using cdiagram::detail::diamond_outline;
    using cdiagram::detail::pill_outline;
    const std::vector<Point> line{{0.0, 0.0}, {0.0, 100.0}};
    const auto cut = [&](const std::vector<Point>& a, const std::vector<Point>& b) {
        const std::vector<Point> r = clip_route(line, a, b);
        return Point{r.front().y, r.back().y};
    };
    CHECK_APPROX_EPS(cut(box_outline({0, 0}, 40, 20), box_outline({0, 100}, 40, 30)).x, 10.0, 1e-9);
    CHECK_APPROX_EPS(cut(box_outline({0, 0}, 40, 20), box_outline({0, 100}, 40, 30)).y, 85.0, 1e-9);
    CHECK_APPROX_EPS(cut(circle_outline({0, 0}, 25), diamond_outline({0, 100}, 40, 30)).x, 25.0, 0.05);
    // Off the middle, a round or slanted outline is met further in.
    CHECK_APPROX_EPS(cut(circle_outline({15, 0}, 25), diamond_outline({10, 100}, 40, 30)).x, 20.0, 0.05);
    CHECK_APPROX_EPS(cut(circle_outline({15, 0}, 25), diamond_outline({10, 100}, 40, 30)).y, 92.5, 1e-9);
    CHECK_APPROX_EPS(cut(pill_outline({0, 0}, 80, 20), {}).x, 10.0, 0.05);
    CHECK(cut({}, {}).y == 100.0);
}
