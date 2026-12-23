// ckplots cdiagram — lines that go across the flow side by side
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A small node with many links has them all in one gap between two ranks, and
// each has to go its way to the side there. These cases state that a reader can
// tell them apart: every one goes across on a height of its own, level, and in
// an order in which none crosses another that it need not cross.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <cworks/microtest.hpp>

#include "dag_layout.hpp"
#include "scene_overlap.hpp"

using cdiagram::detail::DagCurve;
using cdiagram::detail::DagEdge;
using cdiagram::detail::DagGraph;
using cdiagram::detail::DagNodeSize;
using cdiagram::detail::DagParams;
using cdiagram::detail::DagResult;
using cdiagram::detail::FlowDir;
using cdiagram::detail::layout_dag;
using cdiagram::detail::missing_room;
using cplot::Point;

namespace {

/// One node, and under it as many others as wanted, with a link to each.
DagGraph fan(int count, DagCurve curve = DagCurve::Smooth) {
    DagGraph graph;
    graph.nodes.assign(static_cast<std::size_t>(count) + 1, DagNodeSize{100.0, 30.0});
    for (int i = 1; i <= count; ++i) {
        DagEdge edge;
        edge.from = {0};
        edge.to = {i};
        edge.curve = curve;
        graph.edges.push_back(edge);
    }
    return graph;
}

struct Level {
    double y = 0.0;
    double from = 0.0;
    double to = 0.0;
};

/// The longest level piece of a line.
Level level_of(const std::vector<Point>& route) {
    Level best;
    for (std::size_t i = 0; i + 1 < route.size(); ++i) {
        if (std::abs(route[i].y - route[i + 1].y) > 1e-6) continue;
        const Level here{route[i].y, std::min(route[i].x, route[i + 1].x), std::max(route[i].x, route[i + 1].x)};
        if (here.to - here.from > best.to - best.from) best = here;
    }
    return best;
}

bool cross(Point a, Point b, Point c, Point d) {
    const auto side = [](Point p, Point q, Point r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
    return side(a, b, c) * side(a, b, d) < 0.0 && side(c, d, a) * side(c, d, b) < 0.0;
}

int crossings(const DagResult& result) {
    int count = 0;
    for (std::size_t a = 0; a < result.routes.size(); ++a)
        for (std::size_t b = a + 1; b < result.routes.size(); ++b)
            for (std::size_t i = 0; i + 1 < result.routes[a].size(); ++i)
                for (std::size_t j = 0; j + 1 < result.routes[b].size(); ++j)
                    count += cross(result.routes[a][i], result.routes[a][i + 1], result.routes[b][j],
                                   result.routes[b][j + 1]) ? 1 : 0;
    return count;
}

} // namespace

TEST_CASE("lines to the same side go across on tracks of their own") {
    for (const DagCurve curve : {DagCurve::Smooth, DagCurve::Step, DagCurve::StepBefore, DagCurve::Linear}) {
        const DagResult result = layout_dag(fan(7, curve), {});
        CHECK_EQ(crossings(result), 0);
        std::vector<Level> levels;
        for (const std::vector<Point>& route : result.routes) levels.push_back(level_of(route));
        // The one in the middle goes straight down.
        CHECK_EQ(std::count_if(levels.begin(), levels.end(), [](const Level& l) { return l.to > l.from; }), 6);
        for (std::size_t a = 0; a < levels.size(); ++a)
            for (std::size_t b = a + 1; b < levels.size(); ++b) {
                const bool side_by_side = std::min(levels[a].to, levels[b].to) > std::max(levels[a].from, levels[b].from);
                if (side_by_side) CHECK(std::abs(levels[a].y - levels[b].y) >= 7.0 - 1e-6);
            }
        // Three to each side share three tracks.
        std::vector<double> heights;
        for (const Level& l : levels)
            if (l.to > l.from) heights.push_back(l.y);
        std::sort(heights.begin(), heights.end());
        heights.erase(std::unique(heights.begin(), heights.end(), [](double a, double b) { return b - a < 1e-6; }),
                      heights.end());
        CHECK_EQ(heights.size(), 3U);
    }
}

TEST_CASE("the gap between two ranks grows only by what the tracks need") {
    const auto depth = [](int count) { return layout_dag(fan(count), {}).height; };
    // Up to four tracks have room in the usual distance.
    CHECK_APPROX_EPS(depth(9), depth(1), 1e-9);
    // One line alone needs none, even between a label and a node.
    const auto labelled = [](double breadth) {
        DagGraph graph = fan(2);
        graph.nodes[1].w = graph.nodes[2].w = breadth;
        for (DagEdge& edge : graph.edges) edge.label = {60.0, 14.0};
        return layout_dag(graph, {}).height;
    };
    CHECK_APPROX_EPS(labelled(600.0), labelled(60.0), 1e-9);
    const double more = depth(21) - depth(19);
    CHECK_APPROX_EPS(more, 7.0, 1e-6);
}

TEST_CASE("a line that goes across alone keeps its soft curve") {
    // A decision and its two answers: one to each side, neither beside the other.
    const DagResult result = layout_dag(fan(2), {});
    for (const std::vector<Point>& route : result.routes) CHECK(level_of(route).to - level_of(route).from < 1.0);
    // A long way is level even so.
    DagGraph graph = fan(2);
    graph.nodes[1].w = 700.0;
    graph.nodes[2].w = 700.0;
    for (const std::vector<Point>& route : layout_dag(graph, {}).routes)
        CHECK(level_of(route).to - level_of(route).from > 200.0);
}

TEST_CASE("a node at which many lines end asks for the room they need") {
    for (const FlowDir dir : {FlowDir::Down, FlowDir::Up, FlowDir::Right, FlowDir::Left}) {
        const bool upright = dir == FlowDir::Down || dir == FlowDir::Up;
        DagParams params;
        params.dir = dir;
        // Five there and four back are all at the same side.
        DagGraph graph = fan(5);
        for (int i = 2; i <= 5; ++i) graph.edges.push_back({{i}, {0}});
        graph.nodes[0] = {40.0, 40.0};
        const DagResult tight = layout_dag(graph, params);
        const std::vector<DagNodeSize> missing = missing_room(graph, params, tight);
        REQUIRE(missing.size() == graph.nodes.size());
        CHECK_APPROX_EPS(upright ? missing[0].w : missing[0].h, 8.0 * 8.0 + 16.0 - 40.0, 1e-9);
        CHECK_EQ(upright ? missing[0].h : missing[0].w, 0.0);
        for (std::size_t i = 1; i < missing.size(); ++i) CHECK(missing[i].w == 0.0 && missing[i].h == 0.0);

        graph.nodes[0] = {40.0 + missing[0].w, 40.0 + missing[0].h};
        const DagResult roomy = layout_dag(graph, params);
        CHECK(missing_room(graph, params, roomy).empty());
        std::vector<double> at;
        for (std::size_t k = 0; k < graph.edges.size(); ++k) {
            const Point p = k < 5 ? roomy.routes[k].front() : roomy.routes[k].back();
            at.push_back(upright ? p.x - roomy.centers[0].x : p.y - roomy.centers[0].y);
        }
        std::sort(at.begin(), at.end());
        for (std::size_t i = 1; i < at.size(); ++i) CHECK(at[i] - at[i - 1] >= 8.0 - 1e-6);
        CHECK(at.front() >= -32.0 - 1e-6 && at.back() <= 32.0 + 1e-6);
    }
}

TEST_CASE("many links at a small node can be told apart, in all four directions") {
    const std::string parcel =
        "    [*] --> Weighed: the parcel is brought to the counter\n"
        "    Weighed --> Stored: a label is printed\n"
        "    Stored --> Loaded: the van has come\n"
        "    Loaded --> Stored: no room left in it\n"
        "    Stored --> Held: an address is missing\n"
        "    Held --> Renamed: the sender sends a new one\n"
        "    Renamed --> Stored: put back on its shelf\n"
        "    Held --> Opened: somebody has to look inside\n"
        "    Stored --> Opened: it makes a strange noise\n"
        "    Opened --> Stored: closed again with new tape\n"
        "    Opened --> Held: nothing helpful was found\n"
        "    Loaded --> Returned: nobody opened the door\n"
        "    Returned --> Stored: a second try next morning\n"
        "    Held --> Returned: not claimed\n";
    for (const char* dir : {"TB", "BT", "LR", "RL"})
        CHECK_NO_OVERLAPS(std::string("stateDiagram-v2\n    direction ") + dir + "\n" + parcel);
    for (const char* dir : {"TD", "BT", "LR", "RL"})
        for (const char* curve : {"basis", "linear", "step"})
            CHECK_NO_OVERLAPS(std::string("---\nconfig:\n  flowchart:\n    curve: ") + curve + "\n---\nflowchart " + dir +
                              "\n  hub[Hub]\n  hub --> a[Apples] & b[Bread] & c[Cheese] & d[Dates] & e[Eggs] & f[Figs]\n"
                              "  a & b & f --> hub\n  e -->|back to it| hub\n  a & c & f --> g[Grapes]\n");
}

TEST_CASE("an arrowhead keeps its line however many links go across before it") {
    // Links in both directions pass one more layer, right before the items: the
    // tracks may not take the room that the arrowheads need there.
    for (const char* dir : {"TD", "LR"})
        for (const char* hub : {"[Hub]", "((Hub))", "{Hub}", "{{Hub}}"})
            for (const int items : {3, 6, 12})
                for (const int back : {1, 2, 4}) {
                    std::string source = std::string("flowchart ") + dir + "\n  hub" + hub + "\n";
                    for (int i = 0; i < items; ++i) {
                        const std::string item = "n" + std::to_string(i);
                        source += "  hub --> " + item + "[Item " + std::to_string(i) + "]\n";
                        if (i % 3 == 0 && i < 3 * back) source += "  " + item + " --> hub\n";
                        if (i % 5 == 1) source += "  " + item + " --> last" + std::to_string(i) + "[Last]\n";
                    }
                    CHECK_NO_OVERLAPS(source);
                }
    for (const char* dir : {"TB", "LR"}) {
        std::string source = std::string("stateDiagram-v2\n  direction ") + dir + "\n";
        for (int i = 0; i < 9; ++i) {
            const std::string state = "s" + std::to_string(i);
            source += "  [*] --> " + state + "\n  " + state + " --> [*]\n";
        }
        CHECK_NO_OVERLAPS(source);
    }
}
