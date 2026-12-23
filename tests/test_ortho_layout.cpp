// ckplots tests — right-angled connections between boxes on a grid
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <cworks/microtest.hpp>

#include <ckplots/math.hpp>

#include "../cdiagram/src/ortho_layout.hpp"
#include "scene_lines.hpp"

using cdiagram::detail::layout_ortho;
using cdiagram::detail::line_jumps;
using cdiagram::detail::meet_outlines;
using cdiagram::detail::OrthoBox;
using cdiagram::detail::OrthoEdge;
using cdiagram::detail::OrthoEnd;
using cdiagram::detail::OrthoFrame;
using cdiagram::detail::OrthoGraph;
using cdiagram::detail::OrthoResult;
using cdiagram::detail::Side;
using cplot::Point;
using cplot::RectF;

namespace {

OrthoBox box(double x, double y, double w = 80.0, double h = 40.0) { return {{x, y, w, h}, -1, false}; }

OrthoEnd at_box(int index, std::optional<Side> side = std::nullopt) { return {index, false, side, -1}; }

/// The same numbers on every machine.
struct Dice {
    std::uint32_t state;
    int roll(int sides) {
        state = state * 1664525U + 1013904223U;
        return static_cast<int>((state >> 16U) % static_cast<std::uint32_t>(sides));
    }
};

/// One line alone at a shape.
void meet_outline(std::vector<Point>& route, bool at_front, Point center, const std::vector<Point>& outline) {
    std::vector<std::vector<Point>> routes = {route};
    meet_outlines(routes, {{0, at_front, 0, center, outline}}, {});
    route = routes.front();
}

std::vector<Point> circle_of(double radius) {
    std::vector<Point> circle;
    for (int i = 0; i < 72; ++i) {
        const double angle = 3.14159265358979323846 * i / 36.0;
        circle.push_back({radius * ckplots::math::cos(angle), radius * ckplots::math::sin(angle)});
    }
    return circle;
}

std::string name_of(const OrthoEnd& end) {
    return (end.is_frame ? "frame " : "box ") + std::to_string(end.index);
}

/// Whether two segments have a point in common.
bool cross(Point a, Point b, Point c, Point d) {
    if (std::max(a.x, b.x) < std::min(c.x, d.x) || std::max(c.x, d.x) < std::min(a.x, b.x) ||
        std::max(a.y, b.y) < std::min(c.y, d.y) || std::max(c.y, d.y) < std::min(a.y, b.y))
        return false;
    const auto side = [](Point p, Point q, Point r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
    return side(a, b, c) * side(a, b, d) <= 0.0 && side(c, d, a) * side(c, d, b) <= 0.0;
}

bool apart(const RectF& a, const RectF& b) { return !cdiagram_test::overlap_detail::meet(a, b, 0.0); }

/// Everything the module promises about a result, as sentences about what is
/// not so.
std::string broken_promises(const OrthoGraph& graph, const OrthoResult& out) {
    cdiagram_test::LinePicture picture;
    for (std::size_t i = 0; i < out.boxes.size(); ++i) picture.nodes.push_back({"box " + std::to_string(i), out.boxes[i]});
    for (std::size_t i = 0; i < out.frames.size(); ++i) picture.frames.push_back({"frame " + std::to_string(i), out.frames[i]});
    for (std::size_t k = 0; k < graph.edges.size(); ++k)
        picture.lines.push_back({name_of(graph.edges[k].from), name_of(graph.edges[k].to), out.routes[k]});
    std::vector<std::string> problems = cdiagram_test::line_problems(picture);

    const RectF canvas{0.0, 0.0, out.width, out.height};
    const auto holds = [](const RectF& r, const RectF& o) { return cdiagram_test::overlap_detail::holds(r, o, 0.01); };
    for (std::size_t k = 0; k < graph.edges.size(); ++k) {
        const std::string line = "edge " + std::to_string(k);
        const OrthoEdge& edge = graph.edges[k];
        if (out.routes[k].empty()) continue;  // reported above
        for (const Point p : out.routes[k])
            if (!cdiagram_test::overlap_detail::holds(canvas, p)) problems.push_back(line + " leaves the canvas");
        for (std::size_t i = 0; i + 1 < out.routes[k].size(); ++i)
            if ((out.routes[k][i].x != out.routes[k][i + 1].x) == (out.routes[k][i].y != out.routes[k][i + 1].y))
                problems.push_back(line + " has a segment that is neither level nor upright");
        for (const auto& [end, p] : {std::pair{&edge.from, out.routes[k].front()}, std::pair{&edge.to, out.routes[k].back()}}) {
            if (!end->side) continue;
            const RectF& r = end->is_frame ? out.frames[static_cast<std::size_t>(end->index)]
                                           : out.boxes[static_cast<std::size_t>(end->index)];
            const double off = *end->side == Side::Left ? p.x - r.x
                               : *end->side == Side::Right ? p.x - r.x - r.w
                               : *end->side == Side::Top ? p.y - r.y : p.y - r.y - r.h;
            if (std::abs(off) > 0.01) problems.push_back(line + " is not at the side it names");
        }
        if (edge.label.w <= 0.0) continue;
        const RectF& label = out.label_rects[k];
        if (std::abs(label.w - edge.label.w) > 0.01 || std::abs(label.h - edge.label.h) > 0.01)
            problems.push_back(line + " has a label of another size");
        if (!holds(canvas, label)) problems.push_back(line + " has its label outside");
        bool on_line = false;
        for (std::size_t i = 0; i + 1 < out.routes[k].size(); ++i)
            on_line = on_line || cdiagram_test::lines_detail::distance({label.x + label.w / 2.0, label.y + label.h / 2.0},
                                                                       out.routes[k][i], out.routes[k][i + 1]) < 0.01;
        if (!on_line) problems.push_back(line + " has its label beside it");
        for (std::size_t i = 0; i < out.boxes.size(); ++i)
            if (!apart(label, out.boxes[i])) problems.push_back(line + " has its label on box " + std::to_string(i));
        for (std::size_t f = 0; f < out.frames.size(); ++f) {
            if (!apart(label, out.frames[f]) && !holds(out.frames[f], label))
                problems.push_back(line + " has its label on the border of frame " + std::to_string(f));
            if (graph.frames[f].title.w > 0.0 && !apart(label, out.titles[f]))
                problems.push_back(line + " has its label on the title of frame " + std::to_string(f));
        }
        for (std::size_t j = 0; j < graph.edges.size(); ++j) {
            if (j > k && graph.edges[j].label.w > 0.0 && !apart(label, out.label_rects[j]))
                problems.push_back("the labels of " + std::to_string(k) + " and " + std::to_string(j) + " overlap");
            if (j == k) continue;
            for (std::size_t i = 0; i + 1 < out.routes[j].size(); ++i)
                if (cdiagram_test::lines_detail::near(out.routes[j][i], out.routes[j][i + 1], label, 1.0))
                    problems.push_back("edge " + std::to_string(j) + " runs through the label of " + std::to_string(k));
        }
    }
    for (std::size_t f = 0; f < graph.frames.size(); ++f) {
        if (graph.frames[f].title.w <= 0.0) continue;
        if (!holds(out.frames[f], out.titles[f])) problems.push_back("a title leaves its frame");
        for (std::size_t k = 0; k < graph.edges.size(); ++k)
            for (std::size_t i = 0; i + 1 < out.routes[k].size(); ++i)
                if (cdiagram_test::lines_detail::near(out.routes[k][i], out.routes[k][i + 1], out.titles[f], 0.0))
                    problems.push_back("edge " + std::to_string(k) + " runs through the title of frame " + std::to_string(f));
    }
    for (std::size_t i = 0; i < out.boxes.size(); ++i)
        for (std::size_t j = i + 1; j < out.boxes.size(); ++j)
            if (!apart(out.boxes[i], out.boxes[j])) problems.push_back("two boxes overlap");
    return cdiagram_test::joined(problems);
}

/// Boxes on a grid with holes, two frames with titles around parts of it, and
/// connections of every kind between them.
OrthoGraph random_graph(std::uint32_t seed) {
    Dice dice{seed * 7919U + 17U};
    OrthoGraph graph;
    const int cols = 2 + dice.roll(4), rows = 2 + dice.roll(3);
    const double gap = 8.0 + dice.roll(5) * 12.0, pad = 14.0, band = 22.0;
    const int split = 1 + dice.roll(cols - 1);
    const double cell_w = 90.0, cell_h = 48.0;
    const double left_w = split * (cell_w + gap) - gap, right_w = (cols - split) * (cell_w + gap) - gap;
    const double height = rows * (cell_h + gap) - gap;
    const double second = left_w + 2.0 * pad + 24.0;
    graph.frames.push_back({{0.0, 0.0, left_w + 2.0 * pad, height + 2.0 * pad + band}, -1, band, {70.0, 16.0}});
    graph.frames.push_back({{second, 0.0, right_w + 2.0 * pad, height + 2.0 * pad + band}, -1, band, {60.0, 16.0}});
    for (int row = 0; row < rows; ++row)
        for (int col = 0; col < cols; ++col) {
            if (dice.roll(5) == 0) continue;
            const bool right = col >= split;
            OrthoBox made;
            made.rect = {(right ? second + (col - split) * (cell_w + gap) : col * (cell_w + gap)) + pad,
                         band + pad + row * (cell_h + gap), cell_w, cell_h};
            made.frame = right ? 1 : 0;
            made.centered = dice.roll(6) == 0;
            graph.boxes.push_back(made);
        }
    while (graph.boxes.size() < 2) graph.boxes.push_back(box(second + 700.0 + 200.0 * static_cast<double>(graph.boxes.size()), 0.0));
    const int boxes = static_cast<int>(graph.boxes.size());
    constexpr Side sides[] = {Side::Left, Side::Right, Side::Top, Side::Bottom};
    const auto end = [&]() {
        OrthoEnd made = at_box(dice.roll(boxes));
        if (dice.roll(2) == 0) made.side = sides[dice.roll(4)];
        if (dice.roll(8) == 0 && graph.boxes[static_cast<std::size_t>(made.index)].frame >= 0) {
            made.beside = made.index;
            made.index = graph.boxes[static_cast<std::size_t>(made.index)].frame;
            made.is_frame = true;
        }
        return made;
    };
    const int edges = 1 + dice.roll(boxes * 2);
    for (int k = 0; k < edges; ++k) {
        OrthoEdge edge{end(), end(), {}};
        if (edge.from.is_frame && edge.to.is_frame && edge.from.index == edge.to.index) edge.to = at_box(0);
        if (dice.roll(2) == 0) edge.label = {20.0 + dice.roll(90), 14.0 + 14.0 * dice.roll(3)};
        graph.edges.push_back(edge);
    }
    return graph;
}

} // namespace

TEST_CASE("ortho: two neighbours are joined by one straight line") {
    OrthoGraph graph;
    graph.boxes = {box(0.0, 0.0), box(140.0, 0.0), box(0.0, 100.0)};
    graph.edges = {{at_box(0), at_box(1), {}}, {at_box(0), at_box(2), {}}};
    const OrthoResult out = layout_ortho(graph);
    CHECK_EQ(out.routes[0].size(), 2U);
    CHECK_EQ(out.routes[1].size(), 2U);
    CHECK_APPROX(out.routes[0][0].y, out.boxes[0].y + 20.0);
    CHECK_APPROX(out.routes[1][0].x, out.boxes[0].x + 40.0);
    CHECK_NOTHING(broken_promises(graph, out), std::string());
}

TEST_CASE("ortho: a line goes around a box that is in its way") {
    OrthoGraph graph;
    graph.boxes = {box(0.0, 0.0), box(120.0, 0.0), box(240.0, 0.0)};
    graph.edges = {{at_box(0, Side::Right), at_box(2, Side::Left), {}}};
    const OrthoResult out = layout_ortho(graph);
    CHECK(out.routes[0].size() >= 4U);
    CHECK_NOTHING(broken_promises(graph, out), std::string());
}

TEST_CASE("ortho: lines between the same two boxes lie side by side without crossing") {
    OrthoGraph graph;
    graph.boxes = {box(0.0, 0.0), box(0.0, 120.0)};
    for (int k = 0; k < 5; ++k) graph.edges.push_back({at_box(0), at_box(1), {30.0, 14.0}});
    const OrthoResult out = layout_ortho(graph);
    for (const std::vector<Point>& route : out.routes) CHECK_EQ(route.size(), 2U);
    CHECK_NOTHING(broken_promises(graph, out), std::string());
}

TEST_CASE("ortho: a line from a box to itself is a loop beside it") {
    OrthoGraph graph;
    graph.boxes = {box(0.0, 0.0)};
    graph.edges = {{at_box(0, Side::Right), at_box(0, Side::Right), {}}, {at_box(0, Side::Bottom), at_box(0, Side::Left), {}},
                   {at_box(0), at_box(0), {40.0, 14.0}}};
    CHECK_NOTHING(broken_promises(graph, layout_ortho(graph)), std::string());
}

TEST_CASE("ortho: a label makes the room it needs") {
    OrthoGraph graph;
    graph.boxes = {box(0.0, 0.0), box(90.0, 0.0)};
    graph.edges = {{at_box(0, Side::Right), at_box(1, Side::Left), {120.0, 30.0}}};
    const OrthoResult out = layout_ortho(graph);
    CHECK(out.boxes[1].x - out.boxes[0].x - out.boxes[0].w > 120.0);
    CHECK_NOTHING(broken_promises(graph, out), std::string());
}

TEST_CASE("ortho: boxes without a gap between them have no way, and that is not hidden") {
    OrthoGraph graph;
    graph.boxes = {box(0.0, 0.0), box(80.0, 0.0)};
    graph.edges = {{at_box(0, Side::Right), at_box(1, Side::Left), {30.0, 14.0}}};
    const OrthoResult out = layout_ortho(graph);
    CHECK(out.routes[0].empty());
    CHECK_APPROX(out.label_rects[0].w, 0.0);
}

TEST_CASE("ortho: nothing in, nothing out; frames alone are kept") {
    CHECK(layout_ortho({}).boxes.empty());
    OrthoGraph graph;
    graph.frames = {{{0.0, 0.0, 100.0, 60.0}, -1, 20.0, {150.0, 16.0}}};
    const OrthoResult out = layout_ortho(graph);
    CHECK_EQ(out.frames.size(), 1U);
    CHECK(out.titles[0].w <= out.frames[0].w);
}

TEST_CASE("ortho: lines meet a box in the middle of its side") {
    // The box below begins further left, which divides the strips unevenly.
    OrthoGraph graph;
    graph.boxes = {box(0.0, 0.0, 200.0), box(0.0, 100.0, 60.0), box(300.0, 0.0)};
    graph.edges = {{at_box(0, Side::Bottom), at_box(0, Side::Bottom), {}}};
    OrthoResult out = layout_ortho(graph);
    CHECK_APPROX((out.routes[0].front().x + out.routes[0].back().x) / 2.0, out.boxes[0].x + out.boxes[0].w / 2.0);
    graph.edges = {{at_box(0, Side::Right), at_box(2, Side::Left), {}}};
    out = layout_ortho(graph);
    CHECK_APPROX(out.routes[0].front().y, out.boxes[0].y + out.boxes[0].h / 2.0);
    CHECK_NOTHING(broken_promises(graph, out), std::string());
}

TEST_CASE("ortho: a label stays on one side of the border its line crosses") {
    OrthoGraph graph;
    OrthoBox inside = box(140.0, 20.0);
    inside.frame = 0;
    graph.boxes = {box(0.0, 20.0), inside};
    graph.frames = {{{120.0, 0.0, 120.0, 80.0}, -1, 0.0, {}}};
    graph.edges = {{at_box(0, Side::Right), at_box(1, Side::Left), {50.0, 14.0}}};
    const OrthoResult out = layout_ortho(graph);
    CHECK_NOTHING(broken_promises(graph, out), std::string());
}

TEST_CASE("ortho: lines from all sides reach a round shape without meeting") {
    for (const double radius : {4.5, 20.0, 34.0, 48.0, 60.0, 100.0})
        for (int count = 1; count <= 8; ++count) {
            const double half = std::max(radius, 7.0 * (count - 1) + 16.0);
            std::vector<cdiagram::detail::ShapeEnd> ends;
            std::vector<std::vector<Point>> routes;
            for (int side = 0; side < 4; ++side)
                for (int k = 0; k < count; ++k) {
                    const double off = 14.0 * (k - (count - 1) / 2.0);
                    const auto turned = [&](double far) {
                        return side == 0 ? Point{-far, off} : side == 1 ? Point{far, off}
                               : side == 2 ? Point{off, -far} : Point{off, far};
                    };
                    ends.push_back({routes.size(), false, 0, {0.0, 0.0}, circle_of(radius)});
                    routes.push_back({turned(half + 50.0), turned(half)});
                }
            meet_outlines(routes, ends, {});
            for (const std::vector<Point>& route : routes) {
                const Point end = route.back();
                CHECK_APPROX_EPS(std::sqrt(end.x * end.x + end.y * end.y), radius, 0.01 * radius);
            }
            for (std::size_t a = 0; a < routes.size(); ++a)
                for (std::size_t b = a + 1; b < routes.size(); ++b)
                    for (std::size_t i = 0; i + 1 < routes[a].size(); ++i)
                        for (std::size_t j = 0; j + 1 < routes[b].size(); ++j)
                            CHECK(!cross(routes[a][i], routes[a][i + 1], routes[b][j], routes[b][j + 1]));
        }
}

TEST_CASE("ortho: lines at one side of a small circle keep their arrowheads apart") {
    // A label pushes two of them far aside; alone, each would arrive close to
    // the corner of the sector, 2 px from its neighbour.
    const std::vector<double> offs = {5.0, 19.0, 45.0};
    std::vector<std::vector<Point>> routes;
    std::vector<cdiagram::detail::ShapeEnd> ends;
    for (const double off : offs) {
        ends.push_back({routes.size(), routes.size() == 1, 0, {0.0, 0.0}, circle_of(22.0)});
        routes.push_back({{-150.0, off}, {-61.0, off}});
        if (routes.size() == 2) std::reverse(routes.back().begin(), routes.back().end());
    }
    meet_outlines(routes, ends, {});
    std::reverse(routes[1].begin(), routes[1].end());
    for (std::size_t i = 0; i < routes.size(); ++i) {
        CHECK_APPROX(routes[i].front().y, offs[i]);
        CHECK(routes[i].back().x < 0.0);
        if (i > 0) CHECK(routes[i].back().y - routes[i - 1].back().y > 9.9);
    }
}

TEST_CASE("ortho: a line that is led on to a shape stays level to the last digit") {
    // Else nobody would see any more that it crosses another one.
    const double y = 107.52, middle = 93.0999999;
    std::vector<std::vector<Point>> routes = {{{360.95, y}, {252.02, y}}};
    meet_outlines(routes, {{0, true, 0, {397.96, middle}, cdiagram::detail::box_outline({397.96, middle}, 74.0, 66.2)}}, {});
    CHECK(routes[0].front().y == y);
    CHECK_EQ(line_jumps({routes[0], {{300.0, 0.0}, {300.0, 200.0}}})[0].size(), 1U);
}

TEST_CASE("ortho: a line turns to a shape below a label, not beside it") {
    // A loop over a circle with its label on top.
    std::vector<std::vector<Point>> routes = {{{-7.0, -28.0}, {-7.0, -44.0}, {32.0, -44.0}, {32.0, -28.0}}};
    const RectF label{0.0, -51.0, 25.0, 14.0};
    const cdiagram::detail::ShapeEnd end{0, false, 0, {0.0, 0.0}, circle_of(28.0)};
    std::vector<std::vector<Point>> alone = routes;
    meet_outlines(alone, {end}, {});
    const std::vector<Point> plain(alone[0].end() - 2, alone[0].end());
    CHECK_APPROX(plain[0].y, -40.0);
    CHECK_EQ(cdiagram::detail::split_route(plain, {label}).size(), 2U);  // the text interrupts it
    meet_outlines(routes, {end}, {label});
    const std::vector<Point> last(routes[0].end() - 2, routes[0].end());
    const std::vector<std::vector<Point>> drawn = cdiagram::detail::split_route(last, {label});
    CHECK_EQ(drawn.size(), 1U);
    CHECK(drawn[0].front().y == last[0].y && drawn[0].back().y == last[1].y);
    CHECK(last[0].y > plain[0].y && last[0].y < -32.0);  // no later than the text asks for
}

TEST_CASE("ortho: a crossing does not hide where a line turns to a shape") {
    // The level line bends 4 px behind the crossing: the upright one gives way.
    const std::vector<std::vector<RectF>> jumps =
        line_jumps({{{0.0, 50.0}, {104.0, 50.0}, {130.0, 60.0}, {160.0, 60.0}}, {{100.0, 0.0}, {100.0, 100.0}}});
    CHECK(jumps[0].empty());
    CHECK_EQ(jumps[1].size(), 1U);
}

namespace {

/// What split_route promises, said in the simplest way: the gaps are taken out
/// one after the other, each from everything the ones before it have left.
std::vector<std::vector<Point>> split_one_by_one(const std::vector<Point>& route, const std::vector<RectF>& gaps,
                                                 double pad) {
    std::vector<std::vector<Point>> pieces{route};
    for (const RectF& gap : gaps) {
        std::vector<std::vector<Point>> left;
        for (const std::vector<Point>& way : pieces) {
            // One piece at a time, with a single gap.
            for (std::vector<Point>& piece : cdiagram::detail::split_route(way, {gap}, pad))
                if (piece.size() > 1) left.push_back(std::move(piece));
        }
        pieces = std::move(left);
    }
    return pieces;
}

} // namespace

TEST_CASE("ortho: a line is cut at many places as if it were cut at one after the other") {
    for (std::uint32_t seed = 1; seed <= 400; ++seed) {
        Dice dice{seed};
        std::vector<Point> route{{dice.roll(400) / 4.0, dice.roll(400) / 4.0}};
        for (int i = dice.roll(6) + 1; i > 0; --i) {
            Point next = route.back();
            const int way = dice.roll(4);  // level, upright, slanted, or nowhere
            if (way == 0 || way == 2) next.x = dice.roll(400) / 4.0;
            if (way == 1 || way == 2) next.y = dice.roll(400) / 4.0;
            route.push_back(next);
        }
        std::vector<RectF> gaps;
        for (int i = dice.roll(30); i > 0; --i)
            gaps.push_back({dice.roll(400) / 4.0, dice.roll(400) / 4.0, dice.roll(12) / 2.0, dice.roll(12) / 2.0});
        const double pad = dice.roll(3);
        const std::vector<std::vector<Point>> all = cdiagram::detail::split_route(route, gaps, pad),
                                              each = split_one_by_one(route, gaps, pad);
        REQUIRE(all.size() == each.size());
        for (std::size_t i = 0; i < all.size(); ++i) {
            REQUIRE(all[i].size() == each[i].size());
            for (std::size_t k = 0; k < all[i].size(); ++k)
                CHECK(all[i][k].x == each[i][k].x && all[i][k].y == each[i][k].y);
        }
    }
}

TEST_CASE("ortho: one gap takes out of a line what lies in it") {
    const std::vector<Point> route = {{0.0, 0.0}, {100.0, 0.0}, {100.0, 50.0}};
    const auto split = [&](const RectF& gap) { return cdiagram::detail::split_route(route, {gap}, 0.0); };
    CHECK_EQ(split({40.0, -5.0, 10.0, 10.0}).size(), 2U);
    CHECK_EQ(split({40.0, 5.0, 10.0, 10.0}).size(), 1U);   // beside it
    CHECK_EQ(split({40.0, 0.0, 10.0, 10.0}).size(), 1U);   // along its border
    const std::vector<std::vector<Point>> corner = split({90.0, -5.0, 20.0, 20.0});
    REQUIRE(corner.size() == 2U);
    CHECK_APPROX(corner[0].back().x, 90.0);
    CHECK_APPROX(corner[1].front().y, 15.0);
    CHECK_EQ(split({-5.0, -5.0, 200.0, 10.0}).size(), 1U);  // the first stretch is gone
    CHECK(split({-5.0, -5.0, 200.0, 100.0}).empty());
    CHECK_EQ(cdiagram::detail::split_route(route, {{40.0, -5.0, 0.0, 10.0}}, 3.0).size(), 1U);  // no gap at all
}

TEST_CASE("ortho: lines that cross ten thousand times are not interrupted") {
    const auto grid = [](int lines) {
        std::vector<std::vector<Point>> routes;
        for (int i = 0; i < lines; ++i) {
            const double at = 40.0 + 10.0 * i, end = 80.0 + 10.0 * lines;
            routes.push_back({{0.0, at}, {end, at}});
            routes.push_back({{at, 0.0}, {at, end}});
        }
        return routes;
    };
    bool too_many = false;
    std::size_t gaps = 0;
    for (const std::vector<RectF>& one : line_jumps(grid(100), &too_many)) gaps += one.size();
    CHECK(!too_many);
    CHECK_EQ(gaps, cdiagram::detail::kMostCrossings);
    const std::vector<std::vector<RectF>> none = line_jumps(grid(101), &too_many);
    CHECK(too_many);
    CHECK_EQ(none.size(), 202U);
    for (const std::vector<RectF>& one : none) CHECK(one.empty());
}

TEST_CASE("ortho: a refusal names the type, the connection and the limit") {
    const auto refusal = [](const OrthoGraph& graph) {
        try {
            (void)layout_ortho(graph);
        } catch (const cworks::Error& error) {
            return std::string(error.what());
        }
        return std::string();
    };
    OrthoGraph far;
    far.type = "block";
    far.boxes = {{{0.0, 0.0, 2e7, 10.0}}};
    CHECK_EQ(refusal(far), "block: the diagram is too large to be drawn: it is more than 10000000 px wide or high");
    OrthoGraph fine;
    fine.type = "C4Context";
    for (int i = 0; i < 600; ++i) fine.boxes.push_back({{30.0 * i, 30.0 * i, 20.0, 20.0}});
    CHECK_EQ(refusal(fine), "C4Context: the diagram is too large to be drawn: the borders of its boxes cut it into "
                            "1442401 cells, where 1000000 are the most");
}

TEST_CASE("ortho: whether a route comes near a text") {
    const std::vector<Point> route = {{50.0, 0.0}, {50.0, 100.0}};
    CHECK(cdiagram::detail::runs_through(route, {20.0, 30.0, 60.0, 14.0}));
    CHECK(!cdiagram::detail::runs_through(route, {70.0, 30.0, 60.0, 14.0}));
    CHECK(cdiagram::detail::runs_through(route, {70.0, 30.0, 60.0, 14.0}, 21.0));
}

TEST_CASE("ortho: every promise holds for any graph") {
    for (std::uint32_t seed = 1; seed <= 300; ++seed) {
        const OrthoGraph graph = random_graph(seed);
        const OrthoResult out = layout_ortho(graph);
        const std::string problems = broken_promises(graph, out);
        CHECK_NOTHING(problems, "seed " + std::to_string(seed));
    }
}

TEST_CASE("ortho: the same graph always gives the same picture") {
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        const OrthoGraph graph = random_graph(seed);
        const OrthoResult a = layout_ortho(graph), b = layout_ortho(graph);
        CHECK(a.width == b.width && a.height == b.height);
        for (std::size_t k = 0; k < a.routes.size(); ++k)
            for (std::size_t i = 0; i < a.routes[k].size(); ++i)
                CHECK(a.routes[k][i].x == b.routes[k][i].x && a.routes[k][i].y == b.routes[k][i].y);
    }
}

TEST_CASE("ortho: where two lines cross, the level one is interrupted") {
    const std::vector<std::vector<Point>> routes = {{{0.0, 50.0}, {100.0, 50.0}}, {{40.0, 0.0}, {40.0, 100.0}},
                                                    {{100.0, 0.0}, {100.0, 100.0}}};
    const std::vector<std::vector<RectF>> jumps = line_jumps(routes);
    CHECK_EQ(jumps[0].size(), 1U);  // and none at its own end
    CHECK_APPROX(jumps[0][0].x + jumps[0][0].w / 2.0, 40.0);
    CHECK(jumps[1].empty());
    CHECK(jumps[2].empty());
}

TEST_CASE("ortho: a crossing leaves every line a piece for its arrowhead to stand on") {
    // The level line ends just behind the crossing: the upright one gives way.
    const std::vector<std::vector<RectF>> jumps =
        line_jumps({{{0.0, 50.0}, {52.0, 50.0}}, {{40.0, 0.0}, {40.0, 100.0}}});
    CHECK(jumps[0].empty());
    CHECK_EQ(jumps[1].size(), 1U);
    // Around a corner there is more of it.
    CHECK_EQ(line_jumps({{{0.0, 50.0}, {52.0, 50.0}, {52.0, 90.0}}, {{40.0, 0.0}, {40.0, 100.0}}})[0].size(), 1U);
    // Both end there: they simply cross.
    for (const std::vector<RectF>& gaps : line_jumps({{{0.0, 50.0}, {52.0, 50.0}}, {{40.0, 0.0}, {40.0, 62.0}}}))
        CHECK(gaps.empty());
}

TEST_CASE("ortho: a line goes on to the shape inside its box") {
    const std::vector<Point> diamond = {{50.0, 0.0}, {100.0, 50.0}, {50.0, 100.0}, {0.0, 50.0}};
    std::vector<Point> straight = {{60.0, -40.0}, {60.0, 0.0}};
    meet_outline(straight, false, {50.0, 50.0}, diamond);
    CHECK_EQ(straight.size(), 2U);
    CHECK_APPROX(straight.back().x, 60.0);
    CHECK_APPROX(straight.back().y, 10.0);
    // One that would pass it turns to it.
    std::vector<Point> beside = {{120.0, 160.0}, {120.0, 120.0}};
    meet_outline(beside, false, {50.0, 50.0}, diamond);
    CHECK_EQ(beside.size(), 3U);
    CHECK(beside.back().x < 100.0 && beside.back().x > 50.0);
    std::vector<Point> backwards = {{120.0, 120.0}, {120.0, 160.0}};
    meet_outline(backwards, true, {50.0, 50.0}, diamond);
    CHECK_APPROX(backwards.front().x, beside.back().x);
    CHECK_APPROX(backwards.front().y, beside.back().y);
}
