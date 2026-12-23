// ckplots cplot — a name at a mark is never read as the name of another
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include <cplot/draw.hpp>
#include <cplot/figure.hpp>
#include <cplot/structured_charts.hpp>

#include <cdiagram/render.hpp>

#include "cworks/microtest.hpp"
#include "chart_probe.hpp"
#include "label_rules.hpp"

using namespace cplot;
using label_rules::Disc;
using label_rules::Named;
using label_rules::Report;

namespace {

/// The same numbers on every platform.
class Random {
public:
    explicit Random(std::uint32_t seed) : state_(seed) {}
    double operator()(double lo, double hi) {
        state_ = state_ * 1664525u + 1013904223u;
        return lo + (hi - lo) * (static_cast<double>(state_ >> 8) / 16777216.0);
    }

private:
    std::uint32_t state_;
};

std::vector<Disc> discs_of(const Scene& scene) {
    std::vector<Disc> out;
    for (const CircleItem& c : chart_test::items<CircleItem>(scene))
        out.push_back({c.center, c.radius});
    return out;
}

/// The names of `names`, each with the circle drawn for it, in order.
std::vector<Named> pair_up(const std::vector<std::string>& names, const std::vector<Disc>& discs) {
    REQUIRE(names.size() == discs.size());
    std::vector<Named> out;
    for (std::size_t i = 0; i < names.size(); ++i) out.push_back({names[i], discs[i]});
    return out;
}

void expect_clean(const Report& report, const std::string& what) {
    for (const std::string& line : report.broken)
        std::fprintf(stderr, "%s: %s\n", what.c_str(), line.c_str());
    CHECK(report.broken.empty());
}

struct Spot {
    const char* name;
    double x, y, radius;
};

/// Fifteen places of different size, many of them close together: two large
/// ones above each other, a chain of three that touch, a pair, one at the edge.
const std::vector<Spot> kPlaces{
    {"northern-harbour-old-town", 0.050, 0.950, 13.0}, {"mill-lane", 0.252, 0.476, 6.4},
    {"northern-harbour-lt", 0.222, 0.470, 8.5},        {"oak-6.4-field", 0.390, 0.448, 10.6},
    {"upper-meadows-3", 0.950, 0.356, 22.0},           {"elm-7-road", 0.336, 0.329, 9.0},
    {"riverside-w3.1-park", 0.388, 0.233, 7.0},        {"hill-t2.1-top", 0.522, 0.231, 14.1},
    {"quarry-4-west", 0.909, 0.224, 17.6},             {"oak-6.4", 0.303, 0.197, 10.9},
    {"fern-garden-1.3-conserve", 0.312, 0.152, 8.2},   {"upper-orchard-3.5", 0.342, 0.146, 8.0},
    {"upper-terrace-6.5", 0.836, 0.129, 14.3},         {"northern-canal-lock-07", 0.222, 0.081, 6.8},
    {"elm-7.2-row", 0.831, 0.050, 11.9}};

QuadrantChart places() {
    QuadrantChart chart;
    chart.title = "Rent against visitors";
    chart.x_axis = {"Cheap", "Expensive"};
    chart.y_axis = {"Quiet", "Busy"};
    chart.quadrants = {"Expensive and busy", "Cheap and busy", "Cheap niche", "Expensive niche"};
    for (const Spot& spot : kPlaces) {
        chart.point(spot.name, spot.name, spot.x, spot.y);
        chart.points.back().radius = spot.radius;
    }
    return chart;
}

} // namespace

TEST_CASE("quadrant: every name of a crowded chart belongs to its own circle") {
    std::vector<std::string> names;
    for (const Spot& spot : kPlaces) names.push_back(spot.name);
    std::size_t joined = 0;
    for (const auto& [width, height] : {std::pair{440.0, 420.0}, std::pair{560.0, 500.0},
                                        std::pair{700.0, 640.0}}) {
        Figure figure;
        figure.size(width, height).quadrant(places());
        const Scene scene = figure.build_scene();
        const std::vector<Disc> discs = discs_of(scene);
        const Report report = label_rules::check(scene, pair_up(names, discs), discs);
        expect_clean(report, "places at " + std::to_string(width));
        CHECK_EQ(report.drawn + scene.unplaced_labels.size(), names.size());
        joined += report.joined;
        if (width < 500.0) {
            CHECK(report.drawn + 1 >= names.size());
            continue;
        }
        CHECK(scene.unplaced_labels.empty());
        if (width < 600.0) continue;

        // No name lies on a middle line where each has room in one half.
        const RectF frame = [&] {
            for (const RectItem& r : chart_test::items<RectItem>(scene))
                if (r.style.stroke) return r.rect;
            return RectF{};
        }();
        REQUIRE(frame.w > 0.0);
        const double mx = frame.x + frame.w / 2.0, my = frame.y + frame.h / 2.0;
        for (const TextItem& text : chart_test::items<TextItem>(scene)) {
            if (std::find(names.begin(), names.end(), text.text) == names.end()) continue;
            const RectF box = text_bounds(text, default_text_measurer());
            CHECK(!label_rules::passes({mx, frame.y}, {mx, frame.y + frame.h}, box));
            CHECK(!label_rules::passes({frame.x, my}, {frame.x + frame.w, my}, box));
        }
    }
    CHECK(joined >= 1u);
}

TEST_CASE("names keep their rules for random points of every density and size") {
    for (const std::size_t count : {4u, 12u, 30u, 60u, 150u})
        for (const double largest : {3.0, 9.0, 24.0})
            for (std::uint32_t seed = 1; seed <= 6; ++seed) {
                Random random(seed * 7919u + static_cast<std::uint32_t>(count));
                std::vector<std::string> names;
                std::vector<double> xs, ys, radii;
                for (std::size_t i = 0; i < count; ++i) {
                    names.push_back("n" + std::to_string(i) +
                                    std::string(static_cast<std::size_t>(random(1, 14)), 'a'));
                    // Half of them in clusters.
                    const bool near = i > 0 && random(0, 1) < 0.5;
                    const auto beside = [&](double v) {
                        return std::clamp(v + random(-0.06, 0.06), 0.0, 1.0);
                    };
                    xs.push_back(near ? beside(xs.back()) : random(0, 1));
                    ys.push_back(near ? beside(ys.back()) : random(0, 1));
                    radii.push_back(random(2.0, largest));
                }
                const std::string what = std::to_string(count) + " points up to " +
                                         std::to_string(largest) + ", seed " + std::to_string(seed);

                QuadrantChart chart;
                chart.quadrants = {"One", "Two", "Three", "Four"};
                for (std::size_t i = 0; i < count; ++i) {
                    chart.point(std::to_string(i), names[i], xs[i], ys[i]);
                    chart.points.back().radius = radii[i];
                }
                Figure quadrant;
                quadrant.size(560, 500).quadrant(chart);
                const Scene first = quadrant.build_scene();
                std::vector<Disc> discs = discs_of(first);
                const Report a = label_rules::check(first, pair_up(names, discs), discs);
                expect_clean(a, "quadrant, " + what);
                // One may be shut in by larger circles that overlap it.
                if (count <= 12) CHECK(a.drawn + 1 >= count);
                if (count <= 30) CHECK(a.drawn * 10 >= count * 8);

                Figure scatter;
                scatter.size(760, 500);
                scatter.axes().x_axis().range(-0.05, 1.05);
                scatter.axes().y_axis().range(-0.05, 1.05);
                PointLabelLayout options;
                options.leader_width = 0.77; // tells connectors from grid lines
                scatter.axes().point_label_options(options);
                scatter.axes().scatter(xs, ys).marker_size(largest / 2.0).point_labels(names);
                const Scene second = scatter.build_scene();
                discs = discs_of(second);
                expect_clean(label_rules::check(second, pair_up(names, discs), discs, 0.77),
                             "scatter, " + what);

                Figure bubble;
                bubble.size(760, 500);
                // Wide enough that none reaches over the edge: those come last.
                bubble.axes().x_axis().range(-0.1, 1.1);
                bubble.axes().y_axis().range(-0.1, 1.1);
                bubble.axes().point_label_options(options);
                bubble.axes().bubble(xs, ys, radii).radius_range(2.0, largest).point_labels(names);
                const Scene third = bubble.build_scene();
                discs = discs_of(third);
                expect_clean(label_rules::check(third, pair_up(names, discs), discs, 0.77),
                             "bubble, " + what);
            }
}

TEST_CASE("names without room are listed, in the scene, the file and the diagnostics") {
    std::string source = "quadrantChart\n  title Crowd\n";
    std::vector<std::string> names;
    for (int i = 0; i < 200; ++i) {
        names.push_back("Coincident point " + std::to_string(i));
        source += "  " + names.back() + ": [0.5, 0.5]\n";
    }
    cworks::Diagnostics diagnostics;
    cdiagram::RenderOptions options;
    options.diagnostics = &diagnostics;
    const Scene scene = cdiagram::render(source, options);
    const std::vector<Disc> discs = discs_of(scene);
    const Report report = label_rules::check(scene, pair_up(names, discs), discs);
    expect_clean(report, "coincident");
    CHECK(report.drawn >= 10u);
    REQUIRE(!scene.unplaced_labels.empty());
    CHECK_EQ(report.drawn + scene.unplaced_labels.size(), names.size());
    CHECK(scene.meta_description.find(scene.unplaced_labels.front()) != std::string::npos);
    CHECK(std::any_of(diagnostics.begin(), diagnostics.end(), [&](const cworks::Diagnostic& d) {
        return d.message.find("no room for") != std::string::npos &&
               d.message.find(scene.unplaced_labels.front()) != std::string::npos;
    }));

    // The author's own description stays, and comes first.
    const Scene described =
        cdiagram::render(source + "  accDescr: Two hundred at one place\n", options);
    CHECK(described.meta_description.starts_with("Two hundred at one place\n"));
}

TEST_CASE("draw_series tells its caller which names it left out") {
    Figure figure;
    std::vector<double> at(80, 0.5);
    std::vector<std::string> names;
    for (int i = 0; i < 80; ++i) names.push_back("same spot " + std::to_string(i));
    ScatterSeries series(at, at);
    series.point_labels(names);
    Scale x = Scale::linear(0.0, 1.0), y = Scale::linear(0.0, 1.0);
    x.set_pixel_range(0.0, 200.0);
    y.set_pixel_range(150.0, 0.0);
    std::vector<std::string> left_out;
    DrawOptions options;
    options.unplaced_labels = &left_out;
    Scene scene;
    scene.width = 200.0;
    scene.height = 150.0;
    scene.root.add(draw_series(series, x, y, {0, 0, 200, 150}, figure.current_theme(), options));
    CHECK_EQ(chart_test::items<TextItem>(scene).size() + left_out.size(), names.size());
    CHECK(!left_out.empty());
}

TEST_CASE("the names of points without a marker are told apart as well") {
    Figure figure;
    figure.size(500, 360);
    std::vector<double> xs, ys;
    std::vector<std::string> names;
    for (int i = 0; i < 12; ++i) {
        xs.push_back(i * 0.35);
        ys.push_back(i % 2 == 0 ? 1.0 : 1.2);
        names.push_back("station " + std::to_string(i));
    }
    PointLabelLayout options;
    options.leader_width = 0.77;
    figure.axes().point_label_options(options);
    figure.axes().y_axis().range(0.0, 3.0);
    figure.axes().line(xs, ys).marker(Marker::None).point_labels(names);
    const Scene scene = figure.build_scene();
    std::vector<Disc> spots;
    for (const PolylineItem& line : chart_test::items<PolylineItem>(scene))
        if (line.points.size() == xs.size())
            for (const Point p : line.points) spots.push_back({p, 1.6});
    expect_clean(label_rules::check(scene, pair_up(names, spots), spots, 0.77), "line");
}

TEST_CASE("point labels keep off the author's notes and lines") {
    Figure figure;
    figure.size(520, 360);
    figure.axes().x_axis().range(0.0, 10.0);
    figure.axes().y_axis().range(0.0, 10.0);
    PointLabelLayout options;
    options.leader_width = 0.77;
    figure.axes().point_label_options(options);
    figure.axes().scatter({5.0}, {5.0}).point_labels(std::vector<std::string>{"the point"});
    figure.axes().text(5.9, 5.0, "a note right of it");
    figure.axes().hline(5.35, "limit");
    const Scene scene = figure.build_scene();
    const std::vector<Disc> discs = discs_of(scene);
    expect_clean(label_rules::check(scene, {{"the point", discs.front()}}, discs, 0.77), "note");
    for (const TextItem& text : chart_test::items<TextItem>(scene)) {
        if (text.text != "the point") continue;
        const RectF box = text_bounds(text, default_text_measurer());
        for (const LineItem& line : chart_test::items<LineItem>(scene))
            if (!line.style.dash.lengths.empty() && line.style.stroke_width > 1.0)
                CHECK(!label_rules::passes(line.a, line.b, box));
    }
}

TEST_CASE("pie: a slice too small for its label has it outside, joined by a line") {
    for (const double width : {640.0, 420.0, 300.0}) {
        Figure figure;
        figure.size(width, 420);
        figure.axes().legend(LegendPosition::None);
        figure.axes()
            .pie({"a", "b", "c", "d", "e", "f"}, {60.0, 34.0, 2.0, 1.6, 1.4, 1.0})
            .slice_labels(PieLabelMode::Percent);
        const Scene scene = figure.build_scene();
        CHECK(scene.unplaced_labels.empty());
        CHECK_EQ(chart_test::text_outside(scene), "");
        const std::vector<SectorItem> slices = chart_test::items<SectorItem>(scene);
        REQUIRE(slices.size() == 6u);
        const Disc pie{slices.front().center, slices.front().radius_outer};
        CHECK(pie.radius > width * 0.2);
        std::vector<RectF> percents;
        std::size_t outside = 0;
        for (const TextItem& text : chart_test::items<TextItem>(scene)) {
            const RectF box = text_bounds(text, default_text_measurer());
            for (const RectF& other : percents) CHECK(!label_rules::overlap(box, other));
            percents.push_back(box);
            if (label_rules::gap(pie, box) > 0.0) {
                ++outside;
                // A line in the colour of its slice ends at it.
                bool led = false;
                for (const PolylineItem& line : chart_test::items<PolylineItem>(scene))
                    led = led || (label_rules::to_box(line.points.back(), box) < 6.0 &&
                                  std::abs(label_rules::between(line.points.front(), pie.center) -
                                           pie.radius) < 0.01);
                CHECK(led);
            } else {
                CHECK((text.text == "60%" || text.text == "34%"));
            }
        }
        CHECK_EQ(percents.size(), 6u);
        CHECK_EQ(outside, 4u);
    }
}

TEST_CASE("pie: a label the slice carries stays on it, in a doughnut as well") {
    for (const double hole : {0.0, 0.5}) {
        Figure figure;
        figure.size(420, 420);
        figure.axes().legend(LegendPosition::None);
        figure.axes().pie({"a", "b", "c"}, {5.0, 3.0, 2.0})
            .slice_labels(PieLabelMode::Percent)
            .inner_radius(hole);
        const Scene scene = figure.build_scene();
        CHECK_EQ(chart_test::items<TextItem>(scene).size(), 3u);
        CHECK(chart_test::items<PolylineItem>(scene).empty());
        CHECK(chart_test::items<SectorItem>(scene).front().radius_outer > 180.0);
    }
    Figure whole; // one slice has no edge to lie across
    whole.size(300, 300);
    whole.axes().pie({"all of it"}, {5.0}).slice_labels(PieLabelMode::LabelPercent);
    CHECK(chart_test::items<PolylineItem>(whole.build_scene()).empty());
}

TEST_CASE("pie: callouts that would not fit beside the pie are listed, the smallest first") {
    std::vector<std::string> names;
    std::vector<double> values;
    for (int i = 0; i < 30; ++i) {
        names.push_back("slice " + std::to_string(i));
        values.push_back(100.0 + i);
    }
    Figure figure;
    figure.size(560, 260);
    figure.axes().legend(LegendPosition::Labeled);
    figure.axes().pie(names, values);
    const Scene scene = figure.build_scene();
    REQUIRE(!scene.unplaced_labels.empty());
    CHECK_EQ(scene.unplaced_labels.front(), "slice 0");
    CHECK_EQ(chart_test::text_outside(scene), "");
    std::vector<RectF> boxes;
    for (const TextItem& text : chart_test::items<TextItem>(scene)) {
        const RectF box = text_bounds(text, default_text_measurer());
        for (const RectF& other : boxes) CHECK(!label_rules::overlap(box, other));
        boxes.push_back(box);
    }
    CHECK_EQ(boxes.size() + scene.unplaced_labels.size(), names.size());
}

TEST_CASE("sankey: names of thin nodes never touch, and lead to their own node") {
    for (const int count : {6, 14, 26, 60}) {
        SankeyChart chart;
        chart.node("all", "Everything");
        for (int i = 0; i < count; ++i) {
            const std::string id = "part " + std::to_string(i);
            chart.node(id, id);
            chart.link("all", id, i % 3 == 0 ? 20.0 : 1.0);
        }
        Figure figure;
        figure.size(640, 420).sankey(chart);
        const Scene scene = figure.build_scene();
        CHECK_EQ(chart_test::text_outside(scene), "");
        std::vector<RectF> nodes;
        for (const RectItem& r : chart_test::items<RectItem>(scene))
            if (r.style.fill && r.style.fill->a == 1.0 && r.rect.w < 40.0) nodes.push_back(r.rect);
        REQUIRE(nodes.size() == static_cast<std::size_t>(count) + 1);
        std::vector<LineItem> connectors;
        for (const LineItem& line : chart_test::items<LineItem>(scene))
            if (line.style.cap == LineCap::Round) connectors.push_back(line);
        const auto apart = [](const RectF& a, const RectF& b) {
            return std::hypot(std::max({0.0, a.x - (b.x + b.w), b.x - (a.x + a.w)}),
                              std::max({0.0, a.y - (b.y + b.h), b.y - (a.y + a.h)}));
        };
        std::vector<RectF> boxes;
        std::size_t joined = 0;
        for (const TextItem& text : chart_test::items<TextItem>(scene)) {
            const RectF box = text_bounds(text, default_text_measurer());
            for (const RectF& other : boxes) CHECK(!label_rules::overlap(box, other));
            boxes.push_back(box);
            const std::size_t own =
                text.text == "Everything" ? 0u : 1u + std::stoul(text.text.substr(5));
            double nearest = 1e300;
            for (std::size_t i = 0; i < nodes.size(); ++i)
                if (i != own) nearest = std::min(nearest, apart(box, nodes[i]));
            const bool led = std::any_of(
                connectors.begin(), connectors.end(), [&](const LineItem& line) {
                    return label_rules::to_box(line.a, nodes.at(own)) <= 1.5 &&
                           label_rules::to_box(line.b, box) <= 2.5;
                });
            CHECK(led || nearest >= apart(box, nodes.at(own)) + 2.9);
            joined += led ? 1 : 0;
        }
        CHECK_EQ(boxes.size() + scene.unplaced_labels.size(), static_cast<std::size_t>(count) + 1);
        if (count == 6) CHECK(scene.unplaced_labels.empty());
        if (count == 26) CHECK(joined > 0u);
        if (count == 60) CHECK(!scene.unplaced_labels.empty());
    }
}

TEST_CASE("sankey: names wider than the way to the next column are all drawn") {
    SankeyChart chart;
    for (int i = 0; i < 8; ++i) {
        const std::string number = std::to_string(i);
        chart.node("in" + number, "A source with a long name " + number);
        chart.node("mid" + number, "Station " + number);
        chart.node("out" + number, "Drain " + number);
        chart.link("in" + number, "mid" + number, 1.0 + i);
        chart.link("mid" + number, "out" + number, 1.0 + i);
    }
    Figure figure;
    figure.size(300, 460).sankey(chart);
    const Scene scene = figure.build_scene();
    CHECK(scene.unplaced_labels.empty());
    std::vector<RectF> boxes;
    for (const TextItem& text : chart_test::items<TextItem>(scene)) {
        const RectF box = text_bounds(text, default_text_measurer());
        for (const RectF& other : boxes) CHECK(!label_rules::overlap(box, other));
        boxes.push_back(box);
    }
    CHECK_EQ(boxes.size(), 24u);
}
