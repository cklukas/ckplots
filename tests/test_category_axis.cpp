// ckplots cplot — category axes: a value belongs to its category's name
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Two series of one chart need not list their categories in the same order, or
// list the same ones. The axis holds one band per category, and every series
// finds its bands by name. A name that one series repeats is another band.
#include <cplot/draw.hpp>
#include <cplot/error.hpp>
#include <cplot/figure.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "cworks/microtest.hpp"
#include "chart_probe.hpp"

using namespace cplot;
using chart_test::filled;
using chart_test::items;
using chart_test::texts;

namespace {

using Names = std::vector<std::string>;
using Values = std::vector<double>;

constexpr Color kFirst{0x11, 0x22, 0x33, 1.0};
constexpr Color kSecond{0xAA, 0x55, 0x00, 1.0};
constexpr Color kThird{0x00, 0x99, 0x66, 1.0};

Scene draw(const std::function<void(Axes&)>& build) {
    Figure figure;
    figure.size(600, 400);
    build(figure.axes());
    return figure.build_scene();
}

/// Where the tick label of category `name` stands (its `nth` band).
double tick_x(const Scene& scene, const std::string& name, std::size_t nth = 0) {
    std::vector<TextItem> found = texts(scene, name);
    REQUIRE(found.size() > nth);
    std::sort(found.begin(), found.end(),
              [](const TextItem& a, const TextItem& b) { return a.pos.x < b.pos.x; });
    return found[nth].pos.x;
}

double tick_y(const Scene& scene, const std::string& name) {
    const std::vector<TextItem> found = texts(scene, name);
    REQUIRE(!found.empty());
    return found.front().pos.y;
}

/// The one rectangle of `color` whose middle is nearest to `x`.
RectF bar_at(const Scene& scene, Color color, double x) {
    const std::vector<RectF> bars = filled(scene, color);
    REQUIRE(!bars.empty());
    return *std::min_element(bars.begin(), bars.end(), [x](const RectF& a, const RectF& b) {
        return std::abs(a.x + a.w / 2.0 - x) < std::abs(b.x + b.w / 2.0 - x);
    });
}

bool near(double a, double b, double within = 0.01) { return std::abs(a - b) <= within; }

} // namespace

TEST_CASE("a second series in another order puts each value at its category") {
    const Scene scene = draw([](Axes& axes) {
        axes.bar(Names{"a", "b", "c"}, Values{1, 2, 3}).color(kFirst);
        axes.bar(Names{"c", "b", "a"}, Values{30, 20, 10}).color(kSecond);
    });
    // Bars of 10, 20 and 30 over a, b and c: the heights are in proportion.
    const RectF a = bar_at(scene, kSecond, tick_x(scene, "a"));
    const RectF b = bar_at(scene, kSecond, tick_x(scene, "b"));
    const RectF c = bar_at(scene, kSecond, tick_x(scene, "c"));
    CHECK(a.x < b.x);
    CHECK(b.x < c.x);
    CHECK(near(b.h, 2.0 * a.h));
    CHECK(near(c.h, 3.0 * a.h));
    // The two groups stand side by side in every band.
    CHECK(near(bar_at(scene, kFirst, tick_x(scene, "a")).x + a.w, a.x));
}

TEST_CASE("names the first series does not have are added in order") {
    const Scene scene = draw([](Axes& axes) {
        axes.bar(Names{"a", "b"}, Values{1, 2}).color(kFirst);
        axes.bar(Names{"d", "b", "c"}, Values{4, 2, 3}).color(kSecond);
    });
    CHECK(tick_x(scene, "a") < tick_x(scene, "b"));
    CHECK(tick_x(scene, "b") < tick_x(scene, "d"));
    CHECK(tick_x(scene, "d") < tick_x(scene, "c"));
    CHECK(filled(scene, kFirst).size() == 2u);
    REQUIRE(filled(scene, kSecond).size() == 3u);
    const double unit = bar_at(scene, kFirst, tick_x(scene, "a")).h;
    CHECK(near(bar_at(scene, kSecond, tick_x(scene, "d")).h, 4.0 * unit));
    CHECK(near(bar_at(scene, kSecond, tick_x(scene, "c")).h, 3.0 * unit));
}

TEST_CASE("a name repeated within one series is a band of its own") {
    const Scene scene = draw([](Axes& axes) {
        axes.bar(Names{"Mon", "Tue", "Mon", "Tue"}, Values{1, 2, 3, 4}).color(kFirst);
        axes.line(Names{"Mon", "Tue", "Mon", "Tue"}, Values{1, 2, 3, 4}).color(kSecond);
        axes.bar(Names{"Tue", "Mon"}, Values{2, 1}).color(kThird);
    });
    const std::vector<RectF> bars = filled(scene, kFirst);
    REQUIRE(bars.size() == 4u);
    CHECK(texts(scene, "Mon").size() == 2u);
    CHECK(texts(scene, "Tue").size() == 2u);
    for (std::size_t i = 1; i < 4; ++i) {
        CHECK(bars[i].x > bars[i - 1].x + bars[i - 1].w);
        CHECK(near(bars[i].h, bars[0].h * static_cast<double>(i + 1)));
    }
    // A series that names a repeated category once means its first band.
    CHECK(near(bar_at(scene, kThird, tick_x(scene, "Mon", 0)).h, bars[0].h));
    CHECK(near(bar_at(scene, kThird, tick_x(scene, "Tue", 0)).h, bars[1].h));
    // The line runs through the four bands in turn.
    for (const PolylineItem& line : items<PolylineItem>(scene))
        if (line.points.size() == 4u)
            for (std::size_t i = 1; i < 4; ++i) CHECK(line.points[i].x > line.points[i - 1].x);
}

TEST_CASE("stacked bars add up by category") {
    const Scene scene = draw([](Axes& axes) {
        axes.bar(Names{"a", "b", "c"}, Values{1, 2, 3}).color(kFirst).stacked(true);
        axes.bar(Names{"c", "b", "a"}, Values{30, 20, 10}).color(kSecond).stacked(true);
        axes.bar(Names{"b", "d"}, Values{-5, 7}).color(kThird).stacked(true);
    });
    for (const char* name : {"a", "b", "c"}) {
        const RectF lower = bar_at(scene, kFirst, tick_x(scene, name));
        const RectF upper = bar_at(scene, kSecond, tick_x(scene, name));
        CHECK(near(upper.y + upper.h, lower.y));       // stands on the lower one
        CHECK(near(upper.h, 10.0 * lower.h, 0.05));    // and is ten times as high
        CHECK(near(upper.x, lower.x));
    }
    // Negative values stack downwards from zero, and d stands on it.
    const RectF zero = bar_at(scene, kFirst, tick_x(scene, "a"));
    CHECK(near(bar_at(scene, kThird, tick_x(scene, "b")).y, zero.y + zero.h));
    const RectF d = bar_at(scene, kThird, tick_x(scene, "d"));
    CHECK(near(d.y + d.h, zero.y + zero.h));
}

TEST_CASE("shares of a hundred percent are taken within the category") {
    const Scene scene = draw([](Axes& axes) {
        axes.barh(Names{"a", "b"}, Values{1, 3}).color(kFirst).percent_stacked(true);
        axes.barh(Names{"b", "a"}, Values{1, 3}).color(kSecond).percent_stacked(true);
    });
    const std::vector<RectF> first = filled(scene, kFirst), second = filled(scene, kSecond);
    REQUIRE(first.size() == 2u);
    REQUIRE(second.size() == 2u);
    const double full = first[0].w + second[1].w;
    CHECK(near(first[0].w, full * 0.25)); // a: 1 of 4
    CHECK(near(first[1].w, full * 0.75)); // b: 3 of 4
    CHECK(near(second[0].w, full * 0.25));
    CHECK(near(second[0].y, first[1].y));
    CHECK(near(first[0].y + first[0].h / 2.0, tick_y(scene, "a"), 1.0));
}

TEST_CASE("error bars, value labels, point labels and hits follow the category") {
    Figure figure;
    figure.size(600, 400);
    Axes& axes = figure.axes();
    axes.bar(Names{"a", "b", "c"}, Values{1, 2, 3}).color(kFirst);
    axes.bar(Names{"c", "b", "a"}, Values{30, 20, 10})
        .color(kSecond)
        .value_error(Values{3, 2, 1})
        .value_labels(true)
        .hit_id(42);
    axes.line(Names{"c", "a"}, Values{15, 25}).color(kThird).marker(Marker::Circle).point_labels(true);
    const Scene scene = figure.build_scene();
    // (The value axis may have a tick "10" or "30" too, far to the left.)
    const auto beside = [&](const std::string& label, const std::string& name) {
        for (const TextItem& found : texts(scene, label))
            if (std::abs(found.pos.x - tick_x(scene, name)) < 60.0) return true;
        return false;
    };
    CHECK(beside("30", "c"));
    CHECK(beside("20", "b"));
    CHECK(beside("10", "a"));
    CHECK(!texts(scene, "15").empty());
    // One hit region per bar, on the bar.
    std::vector<RectF> hits;
    for (const HitRegion& hit : collect_hit_regions(scene))
        if (hit.id == 42u) hits.push_back(hit.bbox);
    REQUIRE(hits.size() == 3u);
    for (const RectF& bar : filled(scene, kSecond)) {
        bool found = false;
        for (const RectF& hit : hits) found = found || (near(hit.x, bar.x) && near(hit.h, bar.h));
        CHECK(found);
    }
    // The whisker of a (1 of 10) is centred on a's bar.
    const RectF a = bar_at(scene, kSecond, tick_x(scene, "a"));
    int stems = 0;
    for (const LineItem& line : items<LineItem>(scene))
        if (near(line.a.x, a.x + a.w / 2.0) && near(line.b.x, line.a.x) &&
            near(std::abs(line.a.y - line.b.y), a.h * 0.2, 0.1))
            ++stems;
    CHECK(stems == 1);
}

TEST_CASE("every kind of categorical series finds its bands by name") {
    const Names order{"a", "b", "c"};
    // Each draws something at c, and nothing at a.
    const auto marks_near = [](const Scene& scene, const std::string& name, bool rows) {
        const double band = rows ? tick_y(scene, name) : tick_x(scene, name);
        const auto off = [&](Point p) { return std::abs((rows ? p.y : p.x) - band); };
        int count = 0;
        for (const CircleItem& dot : items<CircleItem>(scene)) count += off(dot.center) < 50.0;
        for (const RectF& box : filled(scene, kSecond))
            count += off({box.x + box.w / 2.0, box.y + box.h / 2.0}) < 50.0;
        for (const PolygonItem& shape : items<PolygonItem>(scene))
            for (const Point& p : shape.points) count += off(p) < 5.0;
        for (const LineItem& line : items<LineItem>(scene))
            count += line.style.stroke && *line.style.stroke == kSecond &&
                     off({(line.a.x + line.b.x) / 2.0, (line.a.y + line.b.y) / 2.0}) < 50.0;
        return count;
    };
    const std::vector<std::pair<const char*, std::function<void(Axes&)>>> kinds{
        {"lollipop", [](Axes& x) { x.lollipop({"c"}, {2.0}).color(kSecond); }},
        {"dumbbell",
         [](Axes& x) { x.dumbbell({"c"}, Values{1.0}, Values{2.0}).color(kSecond); }},
        {"range bar",
         [](Axes& x) { x.range_bar({"c"}, Values{1.0}, Values{2.0}).color(kSecond); }},
        {"box", [](Axes& x) { x.boxplot({"c"}, {Values{1.0, 2.0, 3.0}}).color(kSecond); }},
        {"violin",
         [](Axes& x) { x.violin({"c"}, {Values{1.0, 2.0, 3.0}}).color(kSecond); }},
        {"strip", [](Axes& x) { x.strip({"c", "c"}, {1.0, 2.0}).color(kSecond); }},
    };
    for (const auto& [kind, build] : kinds) {
        // The first series runs the same way as the one looked at.
        Axes probe;
        build(probe);
        const bool rows = probe.series_list().front()->wants_category_y();
        const Scene scene = draw([&](Axes& axes) {
            auto& bars = rows ? axes.barh(order, Values{1, 1, 1}) : axes.bar(order, Values{1, 1, 1});
            bars.color(kFirst);
            build(axes);
        });
        CHECK(marks_near(scene, "c", rows) > 0);
        CHECK(marks_near(scene, "a", rows) == 0);
        CHECK(texts(scene, "c").size() == 1u);
    }
    // A heat map's rows and columns are categories as well.
    Figure heat;
    heat.size(400, 300);
    heat.axes().x_axis().categories({"y", "x"});
    heat.axes().heatmap({"x", "y"}, {"r"}, {1.0, 2.0}, 1, 2).cell_labels(true);
    const Scene cells = heat.build_scene();
    CHECK(near(texts(cells, "1").front().pos.x, tick_x(cells, "x"), 1.0));
    CHECK(near(texts(cells, "2").front().pos.x, tick_x(cells, "y"), 1.0));
}

TEST_CASE("the axis can fix the order of its categories") {
    const Scene scene = draw([](Axes& axes) {
        axes.x_axis().categories({"c", "b", "a", "unused"});
        axes.bar(Names{"a", "b", "c", "extra"}, Values{1, 2, 3, 4}).color(kFirst);
    });
    CHECK(tick_x(scene, "c") < tick_x(scene, "b"));
    CHECK(tick_x(scene, "b") < tick_x(scene, "a"));
    CHECK(tick_x(scene, "a") < tick_x(scene, "unused"));
    CHECK(tick_x(scene, "unused") < tick_x(scene, "extra"));
    CHECK(near(bar_at(scene, kFirst, tick_x(scene, "c")).h,
               3.0 * bar_at(scene, kFirst, tick_x(scene, "a")).h));

    Figure numeric;
    numeric.axes().line({1.0, 2.0}, {1.0, 2.0});
    numeric.axes().x_axis().categories({"a"});
    CHECK_THROWS_AS(numeric.to_svg(), Error);
}

TEST_CASE("panels that share an axis share its categories by name") {
    Figure figure;
    figure.size(600, 600).subplots(2, 1);
    figure.x_extent(ExtentPolicy::Union);
    figure.axes(0, 0).bar(Names{"a", "b"}, Values{1, 2}).color(kFirst);
    figure.axes(1, 0).bar(Names{"c", "b", "a"}, Values{3, 2, 1}).color(kSecond);
    const Scene scene = figure.build_scene();
    const std::vector<RectF> top = filled(scene, kFirst), bottom = filled(scene, kSecond);
    REQUIRE(top.size() == 2u);
    REQUIRE(bottom.size() == 3u);
    CHECK(near(top[0].x, bottom[2].x));
    CHECK(near(top[1].x, bottom[1].x));
    CHECK(bottom[0].x > bottom[1].x);
}

TEST_CASE("drawing into a category scale of the caller goes by name too") {
    Scale x = Scale::category({"a", "b", "c"});
    Scale y = Scale::linear(0.0, 10.0);
    x.set_pixel_range(0.0, 300.0);
    y.set_pixel_range(100.0, 0.0);
    const RectF plot{0.0, 0.0, 300.0, 100.0};
    const BarSeries bars(Names{"c", "a"}, Values{10.0, 5.0});
    const Group group = draw_series(bars, x, y, plot, Theme::print());
    std::vector<RectF> drawn;
    for (const PlacedItem& placed : collect_items(group))
        if (const auto* rect = std::get_if<RectItem>(placed.item)) drawn.push_back(rect->rect);
    REQUIRE(drawn.size() == 2u);
    CHECK(near(drawn[0].x + drawn[0].w / 2.0, 250.0));
    CHECK(near(drawn[0].h, 100.0));
    CHECK(near(drawn[1].x + drawn[1].w / 2.0, 50.0));
    const BarSeries stranger(Names{"z"}, Values{1.0});
    CHECK_THROWS_AS(draw_series(stranger, x, y, plot, Theme::print()), Error);
    CHECK_THROWS_AS(draw_series(bars, y, y, plot, Theme::print()), Error);
}

TEST_CASE("radar series may list the spokes in any order") {
    Figure figure;
    figure.size(400, 400);
    figure.axes().radar({"a", "b", "c", "d"}, {1.0, 2.0, 3.0, 4.0}).color(kFirst);
    figure.axes().radar({"d", "c", "b", "a"}, {4.0, 3.0, 2.0, 1.0}).color(kSecond);
    std::vector<std::vector<Point>> outlines;
    for (const PolygonItem& shape : items<PolygonItem>(figure.build_scene()))
        if (shape.style.stroke && (*shape.style.stroke == kFirst || *shape.style.stroke == kSecond))
            outlines.push_back(shape.points);
    REQUIRE(outlines.size() == 2u);
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(near(outlines[0][i].x, outlines[1][i].x));
        CHECK(near(outlines[0][i].y, outlines[1][i].y));
    }
    Figure other;
    other.axes().radar({"a", "b", "c"}, {1.0, 2.0, 3.0});
    other.axes().radar({"a", "b", "z"}, {1.0, 2.0, 3.0});
    CHECK_THROWS_AS(other.to_svg(), Error);
}

TEST_CASE("a pareto chart's line passes over its bars") {
    Figure figure;
    figure.size(600, 400);
    figure.axes().pareto({"x", "y", "z"}, {5.0, 20.0, 10.0});
    const Scene scene = figure.build_scene();
    CHECK(tick_x(scene, "y") < tick_x(scene, "z"));
    CHECK(tick_x(scene, "z") < tick_x(scene, "x"));
    std::vector<double> dots;
    for (const CircleItem& dot : items<CircleItem>(scene)) dots.push_back(dot.center.x);
    REQUIRE(dots.size() >= 3u);
    CHECK(near(dots[0], tick_x(scene, "y"), 0.5));
    CHECK(near(dots[2], tick_x(scene, "x"), 0.5));
}
