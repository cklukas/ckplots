// ckplots cplot — label placement and clipping regressions
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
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
            CHECK(intersection(box, {dot.center.x - radius, dot.center.y - radius,
                                     radius * 2, radius * 2}) < 0.001);
        }
    }
    // Headings are labels too: no text may cover any marker in this fixture.
    for (const auto& [name, box] : boxes) {
        (void)name;
        for (const auto& dot : dots) {
            const double radius = dot.radius + (dot.style.stroke ? dot.style.stroke_width / 2 : 0);
            CHECK(intersection(box, {dot.center.x - radius, dot.center.y - radius,
                                     radius * 2, radius * 2}) < 0.001);
        }
    }
    CHECK_EQ(SvgRenderer().render(fig.build_scene()), SvgRenderer().render(fig.build_scene()));
}

TEST_CASE("coincident and impossible quadrant labels remain intact and deterministic") {
    for (int count : {3, 200}) {
        QuadrantChart chart;
        for (int i = 0; i < count; ++i)
            chart.point(std::to_string(i), "Coincident point " + std::to_string(i), .5, .5);
        Figure fig;
        fig.size(560, 500).quadrant(chart);
        const Scene scene = fig.build_scene();
        const auto boxes = text_boxes(scene);
        CHECK_EQ(boxes.size(), static_cast<std::size_t>(count));
        for (const auto& [name, box] : boxes) {
            (void)name;
            CHECK(std::isfinite(box.x));
            CHECK(std::isfinite(box.y));
            inside(box, {0, 0, scene.width, scene.height});
        }
        if (count == 3)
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
