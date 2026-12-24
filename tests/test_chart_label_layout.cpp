// ckplots cplot — label placement and clipping regressions
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#include <cplot/figure.hpp>
#include <cplot/scene.hpp>
#include <cplot/structured_charts.hpp>
#include <cplot/text.hpp>
#include <cplot/svg.hpp>
#include "cworks/microtest.hpp"

using namespace cplot;

namespace {
double intersection(const RectF& a, const RectF& b) {
    return std::max(0.0, std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x)) *
           std::max(0.0, std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y));
}
std::map<std::string, RectF> text_boxes(const Scene& scene) {
    std::map<std::string, RectF> out;
    for (const auto& placed : collect_items(scene.root))
        if (const auto* t = std::get_if<TextItem>(placed.item))
            out[t->text] = text_bounds(*t, default_text_measurer());
    return out;
}
/// How far a box is from a disc; 0 when they touch.
double off_disc(const RectF& box, Point center, double radius) {
    return std::hypot(center.x - std::clamp(center.x, box.x, box.x + box.w),
                      center.y - std::clamp(center.y, box.y, box.y + box.h)) - radius;
}
/// Whether a line runs through a box; looked at in steps of a quarter pixel.
bool crosses(const std::vector<Point>& line, const RectF& box) {
    for (std::size_t i = 1; i < line.size(); ++i) {
        const Point a = line[i - 1];
        const Point b = line[i];
        const int steps = static_cast<int>(std::hypot(b.x - a.x, b.y - a.y) * 4.0) + 1;
        for (int k = 0; k <= steps; ++k) {
            const double t = static_cast<double>(k) / steps;
            const double x = a.x + t * (b.x - a.x);
            const double y = a.y + t * (b.y - a.y);
            if (x > box.x && x < box.x + box.w && y > box.y && y < box.y + box.h) return true;
        }
    }
    return false;
}
void inside(const RectF& a, const RectF& b) {
    CHECK(a.x >= b.x - 0.05);
    CHECK(a.y >= b.y - 0.05);
    CHECK(a.x + a.w <= b.x + b.w + 0.05);
    CHECK(a.y + a.h <= b.y + b.h + 0.05);
}
}

TEST_CASE("quadrant labels avoid clusters headings markers and plot edges") {
    QuadrantChart chart;
    chart.quadrants = {"Upper right", "Upper left", "Lower left", "Lower right"};
    chart.point("a", "Nearby label alpha", .25, .60);
    chart.point("b", "Nearby label beta", .28, .61);
    chart.point("c", "Edge label with a long name", .96, .25);
    chart.point("d", "Near heading", .23, .47);
    chart.point("e", "Bottom cluster one", .61, .08);
    chart.point("f", "Bottom cluster two", .62, .09);
    chart.point("g", "Large marker", .72, .70);
    chart.points.back().radius = 15.0;
    chart.points.back().stroke_width = 6.0;
    Figure fig;
    fig.size(800, 700).quadrant(chart);
    const Scene scene = fig.build_scene();
    const auto boxes = text_boxes(scene);
    RectF plot;
    std::vector<CircleItem> dots;
    for (const auto& item : collect_items(scene.root)) {
        if (const auto* r = std::get_if<RectItem>(item.item); r && r->style.stroke)
            plot = r->rect;
        if (const auto* c = std::get_if<CircleItem>(item.item)) dots.push_back(*c);
    }
    REQUIRE(dots.size() == chart.points.size());
    for (std::size_t i = 0; i < chart.points.size(); ++i) {
        const auto& p = chart.points[i];
        const RectF box = boxes.at(p.label);
        inside(box, plot);
        CHECK_APPROX(dots[i].center.x, plot.x + plot.w * p.x);
        CHECK_APPROX(dots[i].center.y, plot.y + plot.h * (1.0 - p.y));
        for (const auto& [name, other] : boxes)
            if (name != p.label) CHECK(intersection(box, other) < 0.001);
        for (const auto& dot : dots) {
            const double radius = dot.radius + (dot.style.stroke ? dot.style.stroke_width / 2 : 0);
            CHECK(off_disc(box, dot.center, radius) > 0.5);
        }
    }
    // Headings are labels too: no text may cover any marker in this fixture.
    for (const auto& [name, box] : boxes) {
        (void)name;
        for (const auto& dot : dots) {
            const double radius = dot.radius + (dot.style.stroke ? dot.style.stroke_width / 2 : 0);
            CHECK(off_disc(box, dot.center, radius) > 0.5);
        }
    }
    CHECK_EQ(SvgRenderer().render(fig.build_scene()), SvgRenderer().render(fig.build_scene()));
}

TEST_CASE("coincident quadrant labels are drawn apart, or listed, and deterministic") {
    for (int count : {3, 200}) {
        QuadrantChart chart;
        for (int i = 0; i < count; ++i)
            chart.point(std::to_string(i), "Coincident point " + std::to_string(i), .5, .5);
        Figure fig;
        fig.size(560, 500).quadrant(chart);
        const Scene scene = fig.build_scene();
        const auto boxes = text_boxes(scene);
        CHECK_EQ(boxes.size() + scene.unplaced_labels.size(), static_cast<std::size_t>(count));
        for (const auto& [name, box] : boxes) {
            (void)name;
            CHECK(std::isfinite(box.x));
            CHECK(std::isfinite(box.y));
            inside(box, {0, 0, scene.width, scene.height});
        }
        if (count == 3) CHECK(scene.unplaced_labels.empty());
        for (const auto& [a, box] : boxes)
            for (const auto& [b, other] : boxes)
                if (a != b) CHECK(intersection(box, other) < 0.001);
        CHECK_EQ(SvgRenderer().render(fig.build_scene()), SvgRenderer().render(fig.build_scene()));
    }
}

TEST_CASE("rotated category tick bounds fit ordinary and reversed subplot cells") {
    const std::vector<std::string> labels{
        "A long first category label", "Second category", "Third category",
        "Fourth category", "Fifth category", "A long final category label"};
    for (bool reversed : {false, true}) {
        Figure fig;
        fig.size(1200, 480).subplots(1, 2);
        for (int panel = 0; panel < 2; ++panel) {
            auto& axes = fig.axes(0, panel);
            axes.bar(labels, {1, 2, 3, 4, 5, 6});
            axes.x_axis().reverse(reversed);
        }
        const Scene scene = fig.build_scene();
        std::size_t count = 0;
        for (const auto& placed : collect_items(scene.root)) {
            const auto* text = std::get_if<TextItem>(placed.item);
            if (!text || std::find(labels.begin(), labels.end(), text->text) == labels.end()) continue;
            CHECK(text->rotation < 0);
            const RectF box = text_bounds(*text, default_text_measurer());
            inside(box, {text->pos.x < 600 ? 0.0 : 600.0, 0, 600, 480});
            ++count;
        }
        CHECK_EQ(count, labels.size() * 2);
    }
}

TEST_CASE("unrotated long endpoint labels fit without unnecessary rotation") {
    Figure fig;
    fig.size(1000, 400);
    const std::vector<std::string> labels{"A fairly long first category", "Middle",
                                         "A fairly long last category"};
    fig.axes().bar(labels, {1, 2, 3});
    const Scene scene = fig.build_scene();
    for (const auto& placed : collect_items(scene.root)) {
        const auto* text = std::get_if<TextItem>(placed.item);
        if (!text || std::find(labels.begin(), labels.end(), text->text) == labels.end()) continue;
        CHECK_EQ(text->rotation, 0.0);
        inside(text_bounds(*text, default_text_measurer()), {0, 0, 1000, 400});
    }
}

namespace {
double cross2(Point a, Point b, Point c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}
bool on_seg(Point p, Point a, Point b) {
    return p.x >= std::min(a.x, b.x) - 1e-7 && p.x <= std::max(a.x, b.x) + 1e-7 &&
           p.y >= std::min(a.y, b.y) - 1e-7 && p.y <= std::max(a.y, b.y) + 1e-7;
}
bool segs_intersect(Point a, Point b, Point c, Point d) {
    const double d1 = cross2(c, d, a), d2 = cross2(c, d, b);
    const double d3 = cross2(a, b, c), d4 = cross2(a, b, d);
    if (((d1 > 1e-7 && d2 < -1e-7) || (d1 < -1e-7 && d2 > 1e-7)) &&
        ((d3 > 1e-7 && d4 < -1e-7) || (d3 < -1e-7 && d4 > 1e-7)))
        return true;
    return (std::abs(d1) <= 1e-7 && on_seg(a, c, d)) ||
           (std::abs(d2) <= 1e-7 && on_seg(b, c, d)) ||
           (std::abs(d3) <= 1e-7 && on_seg(c, a, b)) ||
           (std::abs(d4) <= 1e-7 && on_seg(d, a, b));
}
bool seg_hits_rect(Point a, Point b, const RectF& r) {
    auto in = [&](Point p) {
        return p.x >= r.x && p.x <= r.x + r.w && p.y >= r.y && p.y <= r.y + r.h;
    };
    if (in(a) || in(b)) return true;
    const Point tl{r.x, r.y}, tr{r.x + r.w, r.y}, br{r.x + r.w, r.y + r.h}, bl{r.x, r.y + r.h};
    return segs_intersect(a, b, tl, tr) || segs_intersect(a, b, tr, br) ||
           segs_intersect(a, b, br, bl) || segs_intersect(a, b, bl, tl);
}
} // namespace

TEST_CASE("crowded scatter points place farther labels with non-crossing leader lines") {
    Figure fig;
    fig.size(760, 500);
    Axes& ax = fig.axes();
    ax.x_axis().range(0.0, 100.0);
    ax.y_axis().range(0.0, 100.0);
    // Data line running across the upper half so leader lines must not cross it.
    const std::vector<double> line_x{5.0, 95.0};
    const std::vector<double> line_y{80.0, 80.0};
    ax.line(line_x, line_y).marker(Marker::None);
    // Tight 3x3 cluster around (50, 50): the interior dots have no room on the
    // 8 adjacent slots and must move onto outer rings with leader lines.
    const std::vector<double> xs{48.0, 50.0, 52.0, 48.0, 50.0, 52.0, 48.0, 50.0, 52.0};
    const std::vector<double> ys{48.0, 48.0, 48.0, 50.0, 50.0, 50.0, 52.0, 52.0, 52.0};
    const std::vector<std::string> names{"p-sw", "p-s", "p-se", "p-w", "p-center",
                                         "p-e",  "p-nw", "p-n", "p-ne"};
    ax.scatter(xs, ys).marker(Marker::Circle).marker_size(4.0).point_labels(names);
    const Scene scene = fig.build_scene();
    const auto boxes = text_boxes(scene);

    // Collect emitted leader lines (round-capped 0.8 px lines) and scatter dots.
    std::vector<LineItem> leaders;
    std::vector<CircleItem> dots;
    for (const auto& placed : collect_items(scene.root)) {
        if (const auto* line = std::get_if<LineItem>(placed.item);
            line && line->style.cap == LineCap::Round &&
            std::abs(line->style.stroke_width - 0.8) < 1e-6)
            leaders.push_back(*line);
        if (const auto* c = std::get_if<CircleItem>(placed.item)) dots.push_back(*c);
    }
    CHECK(!leaders.empty());
    // More labels are placed than would fit adjacently alone.
    std::size_t placed_names = 0;
    for (const std::string& name : names)
        if (boxes.count(name)) ++placed_names;
    CHECK(placed_names >= 6u);

    // No two leader lines may cross.
    for (std::size_t i = 0; i < leaders.size(); ++i)
        for (std::size_t j = i + 1; j < leaders.size(); ++j)
            CHECK(!segs_intersect(leaders[i].a, leaders[i].b, leaders[j].a, leaders[j].b));

    // No leader line may cross any placed point label.
    for (const LineItem& leader : leaders)
        for (const std::string& name : names)
            if (boxes.count(name))
                CHECK(!seg_hits_rect(leader.a, leader.b, boxes.at(name)));

    // No two point labels may overlap.
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (!boxes.count(names[i])) continue;
        for (std::size_t j = i + 1; j < names.size(); ++j) {
            if (!boxes.count(names[j])) continue;
            CHECK(intersection(boxes.at(names[i]), boxes.at(names[j])) < 0.001);
        }
    }

    // Deterministic output.
    CHECK_EQ(SvgRenderer().render(fig.build_scene()), SvgRenderer().render(fig.build_scene()));
}

TEST_CASE("point label leader lines can be styled or disabled") {
    const std::vector<double> xs{48.0, 50.0, 52.0, 48.0, 50.0, 52.0, 48.0, 50.0, 52.0};
    const std::vector<double> ys{48.0, 48.0, 48.0, 50.0, 50.0, 50.0, 52.0, 52.0, 52.0};
    const std::vector<std::string> names{"p-sw", "p-s", "p-se", "p-w", "p-center",
                                         "p-e",  "p-nw", "p-n", "p-ne"};
    auto build = [&](PointLabelLayout opts) {
        Figure fig;
        fig.size(760, 500);
        Axes& ax = fig.axes();
        ax.x_axis().range(0.0, 100.0);
        ax.y_axis().range(0.0, 100.0);
        ax.point_label_options(std::move(opts));
        ax.scatter(xs, ys).marker(Marker::Circle).marker_size(4.0).point_labels(names);
        return fig.build_scene();
    };

    // Custom style propagates to emitted leader LineItem.
    PointLabelLayout styled;
    styled.leader_color = Color::rgb(0xCC0000);
    styled.leader_width = 1.4;
    styled.leader_dash = DashPattern{{3.0, 2.0}};
    const Scene s_styled = build(styled);
    std::size_t styled_leaders = 0;
    for (const auto& placed : collect_items(s_styled.root)) {
        if (const auto* line = std::get_if<LineItem>(placed.item);
            line && line->style.cap == LineCap::Round &&
            std::abs(line->style.stroke_width - 1.4) < 1e-6) {
            CHECK(line->style.stroke.has_value());
            CHECK_EQ(line->style.stroke->r, static_cast<std::uint8_t>(0xCC));
            CHECK_EQ(line->style.dash.lengths.size(), 2u);
            ++styled_leaders;
        }
    }
    CHECK(styled_leaders >= 1u);

    // Disabling leader lines emits no leader lines.
    PointLabelLayout off;
    off.leader_lines = false;
    off.leader_color = Color::rgb(0xCC0000);
    off.leader_width = 1.4;
    const Scene s_off = build(off);
    std::size_t off_leaders = 0;
    for (const auto& placed : collect_items(s_off.root)) {
        if (const auto* line = std::get_if<LineItem>(placed.item);
            line && line->style.cap == LineCap::Round &&
            std::abs(line->style.stroke_width - 1.4) < 1e-6)
            ++off_leaders;
    }
    CHECK_EQ(off_leaders, 0u);
}

namespace {
/// The rules every optional point label keeps, whatever the crowd: labels stay
/// in the plot and off each other and all markers; connectors cross neither
/// labels, markers of other points, data lines nor each other. Returns how
/// many of `names` were drawn. Connectors are told apart by their width.
std::size_t check_label_rules(const Scene& scene, const std::vector<std::string>& names,
                              double leader_width) {
    std::map<std::string, RectF> boxes;
    for (const auto& [text, box] : text_boxes(scene))
        if (std::find(names.begin(), names.end(), text) != names.end()) boxes[text] = box;
    std::vector<LineItem> leaders;
    std::vector<CircleItem> dots;
    std::vector<std::pair<Point, Point>> lines;
    for (const auto& placed : collect_items(scene.root)) {
        if (const auto* l = std::get_if<LineItem>(placed.item);
            l && std::abs(l->style.stroke_width - leader_width) < 1e-9)
            leaders.push_back(*l);
        if (const auto* c = std::get_if<CircleItem>(placed.item)) dots.push_back(*c);
        if (const auto* p = std::get_if<PolylineItem>(placed.item))
            for (std::size_t i = 1; i < p->points.size(); ++i)
                lines.push_back({p->points[i - 1], p->points[i]});
    }
    for (auto a = boxes.begin(); a != boxes.end(); ++a) {
        inside(a->second, {0, 0, scene.width, scene.height});
        for (auto b = std::next(a); b != boxes.end(); ++b)
            CHECK(intersection(a->second, b->second) < 1e-6);
        for (const CircleItem& d : dots)
            CHECK(off_disc(a->second, d.center, d.radius) > 0.5);
        for (const auto& [p, q] : lines) CHECK(!seg_hits_rect(p, q, a->second));
        for (const LineItem& l : leaders) CHECK(!seg_hits_rect(l.a, l.b, a->second));
    }
    for (std::size_t i = 0; i < leaders.size(); ++i) {
        for (std::size_t j = i + 1; j < leaders.size(); ++j)
            CHECK(!segs_intersect(leaders[i].a, leaders[i].b, leaders[j].a, leaders[j].b));
        for (const auto& [p, q] : lines) CHECK(!segs_intersect(leaders[i].a, leaders[i].b, p, q));
        for (const CircleItem& d : dots) {
            // Its own dot lies just before its start; it must miss the rest.
            const double r = d.radius * 0.7;
            CHECK(!seg_hits_rect(leaders[i].a, leaders[i].b,
                                 {d.center.x - r, d.center.y - r, 2 * r, 2 * r}));
        }
    }
    return boxes.size();
}
}

TEST_CASE("a crowded log-scale chart with a front line labels every point") {
    // Columns of points at nearly the same x, a pile near the bottom edge, a
    // staircase the labels may not touch: greedy placement lost six of these.
    const std::vector<double> fx{1.1, 3.5, 6.1, 7.2, 20.4}, fy{28.5, 48.2, 55.7, 72, 82.8};
    const std::vector<double> xs{37,   54.2, 65.4, 81.4, 24.2, 74.9, 17.8, 15.6, 51.7, 19,  13.8,
                                 18.6, 6.6,  17.7, 18.6, 19.3, 67.4, 15.2, 18.6, 9.1,  19,  21.5,
                                 4.6,  19.6, 4.7,  2.9,  6.6,  5.3,  4.9,  5.1,  5.1};
    const std::vector<double> ys{81.1, 77.3, 77.2, 74.2, 66.6, 65.7, 65.3, 65.2, 62.4, 60.3, 59.5,
                                 52.6, 50.4, 49.6, 49,   44.3, 43.1, 41.2, 40.4, 40.1, 37.8, 31.4,
                                 30.6, 30.3, 27.7, 23.1, 23.1, 11.1, 10.8, 9.4,  7.3};
    const std::vector<int> lengths{13, 13, 12, 12, 17, 15, 22, 21, 16, 21, 11, 23, 7,  14, 23, 13,
                                   12, 20, 15, 8,  13, 23, 10, 10, 16, 18, 12, 17, 23, 20, 23};
    const std::string letters = "abcdefghijklmnopqrstuvwxyz";
    std::vector<std::string> front, others;
    for (std::size_t i = 0; i < fx.size(); ++i) front.push_back("front-" + letters.substr(i, 9));
    for (std::size_t i = 0; i < xs.size(); ++i)
        others.push_back(std::to_string(10 + i) +
                         (letters + letters).substr(i % 26, static_cast<std::size_t>(lengths[i]) - 2));
    Figure fig;
    fig.size(760, 500);
    Axes& ax = fig.axes();
    ax.x_axis().log10().range(0.846, 106);
    ax.y_axis().range(0, 110);
    std::vector<double> sx{fx[0]}, sy{fy[0]};
    for (std::size_t i = 1; i < fx.size(); ++i) {
        sx.insert(sx.end(), {fx[i], fx[i]});
        sy.insert(sy.end(), {fy[i - 1], fy[i]});
    }
    PointLabelLayout opts;
    opts.leader_width = 0.77; // tells connectors from grid lines
    ax.point_label_options(opts);
    ax.line(sx, sy).marker(Marker::None);
    ax.scatter(fx, fy).bold().point_labels(front);
    ax.scatter(xs, ys).point_labels(others);
    const Scene scene = fig.build_scene();
    std::vector<std::string> names = front;
    names.insert(names.end(), others.begin(), others.end());
    CHECK_EQ(check_label_rules(scene, names, 0.77), names.size());
    CHECK_EQ(SvgRenderer().render(fig.build_scene()), SvgRenderer().render(fig.build_scene()));
}

TEST_CASE("point labels keep their rules at every density") {
    std::uint32_t state = 12345;
    const auto next = [&](double lo, double hi) { // a small LCG: same on every platform
        state = state * 1664525u + 1013904223u;
        return lo + (hi - lo) * (static_cast<double>(state >> 8) / 16777216.0);
    };
    // The largest is more than ever look for a place.
    for (const std::size_t count : {std::size_t{20}, std::size_t{60}, std::size_t{120},
                                    std::size_t{400}, std::size_t{1500}}) {
        std::vector<double> xs, ys;
        std::vector<std::string> names;
        for (std::size_t i = 0; i < count; ++i) {
            xs.push_back(next(2, 98));
            ys.push_back(next(2, 98));
            names.push_back("point " + std::to_string(i));
        }
        Figure fig;
        fig.size(760, 500);
        Axes& ax = fig.axes();
        ax.x_axis().range(0, 100);
        ax.y_axis().range(0, 100);
        PointLabelLayout opts;
        opts.leader_width = 0.77;
        ax.point_label_options(opts);
        ax.scatter(xs, ys).point_labels(names);
        const std::size_t drawn = check_label_rules(fig.build_scene(), names, 0.77);
        if (count <= 60) CHECK_EQ(drawn, count);
        if (count >= 60 && count <= 400) CHECK(drawn >= 60u);
        CHECK(drawn > 0u); // between 1500 points hardly any text has room
    }
}

TEST_CASE("a boxed-in label leaves over a data line rather than being dropped") {
    // The walls stand too close for the text, so every place for it is outside.
    const auto draw = [](double half_gap, double wall_width) {
        Figure fig;
        fig.size(760, 500);
        Axes& ax = fig.axes();
        ax.x_axis().range(0, 100);
        ax.y_axis().range(0, 100);
        ax.line({50 - half_gap, 50 - half_gap, 50 + half_gap, 50 + half_gap, 50 - half_gap},
                {42, 58, 58, 42, 42})
            .marker(Marker::None)
            .stroke_width(wall_width);
        ax.scatter({50.0}, {50.0}).point_labels(std::vector<std::string>{"a boxed-in name"});
        return fig.build_scene();
    };
    const auto walls_hit = [](const Scene& scene, const RectF& box) {
        for (const auto& placed : collect_items(scene.root))
            if (const auto* p = std::get_if<PolylineItem>(placed.item))
                for (std::size_t i = 1; i < p->points.size(); ++i) {
                    const double half = p->style.stroke_width / 2.0;
                    if (seg_hits_rect(p->points[i - 1], p->points[i],
                                      {box.x - half, box.y - half, box.w + 2 * half,
                                       box.h + 2 * half}))
                        return true;
                }
        return false;
    };
    for (const double wall : {1.6, 9.0}) {
        const Scene tight = draw(4, wall);
        const auto boxes = text_boxes(tight);
        REQUIRE(boxes.count("a boxed-in name") == 1u);
        CHECK(!walls_hit(tight, boxes.at("a boxed-in name")));
        CHECK(boxes.at("a boxed-in name").y > 0);
    }
    // With room inside the walls it stays there, beside its point.
    const Scene roomy = draw(40, 1.6);
    const RectF box = text_boxes(roomy).at("a boxed-in name");
    CHECK(!walls_hit(roomy, box));
    CHECK(std::abs(box.y + box.h / 2 - 250) < 40);
}

TEST_CASE("point labels keep off a trend line") {
    for (const FitKind fit : {FitKind::Linear, FitKind::Polynomial}) {
        Figure figure;
        figure.size(700, 440);
        figure.axes()
            .line({0, 1, 2, 3, 4, 5}, {1.0, 2.1, 2.9, 4.2, 5.1, 5.8})
            .marker(Marker::Circle)
            .trendline(fit)
            .point_labels(true);
        const Scene scene = figure.build_scene();
        std::vector<Point> trend;
        for (const auto& placed : collect_items(scene.root))
            if (const auto* line = std::get_if<PolylineItem>(placed.item); line && !line->style.dash.lengths.empty())
                trend = line->points;
        REQUIRE(trend.size() >= 2u);
        const auto boxes = text_boxes(scene);
        for (const char* value : {"2.1", "2.9", "4.2", "5.1", "5.8"}) {
            REQUIRE(boxes.contains(value));
            CHECK(!crosses(trend, boxes.at(value)));
        }
    }
}
