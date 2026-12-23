// ckplots cplot — axes: distinct labels, true places, and dates of any age
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cplot/draw.hpp>
#include <cplot/error.hpp>
#include <cplot/figure.hpp>
#include <cplot/ticks.hpp>

#include <cmath>
#include <limits>
#include <set>
#include <string>
#include <vector>

#include "cworks/microtest.hpp"
#include "chart_probe.hpp"

using namespace cplot;
using namespace cplot::detail;
using chart_test::items;

namespace {

TickSet ticks_for(double lo, double hi) {
    const NiceRange range = nice_range(lo, hi, 6);
    return linear_ticks(range.lo, range.hi, 6, {}, false);
}

bool labels_distinct(const TickSet& set) {
    std::set<std::string> seen;
    for (const Tick& tick : set.ticks) seen.insert(tick.label);
    return seen.size() == set.ticks.size();
}

std::string labels(const TickSet& set) {
    std::string out;
    for (const Tick& tick : set.ticks) out += (out.empty() ? "" : " ") + tick.label;
    return out;
}

std::string refusal(Figure& figure) {
    try {
        (void)figure.to_svg();
    } catch (const Error& error) {
        return error.what();
    }
    return "drawn";
}

/// The longest polyline of the scene: the data line of a one-line chart.
std::vector<Point> data_line(const Scene& scene) {
    std::vector<Point> best;
    for (const PolylineItem& line : items<PolylineItem>(scene))
        if (line.points.size() > best.size()) best = line.points;
    return best;
}

} // namespace

TEST_CASE("tick labels are distinct and exact for any size and spread of the data") {
    for (const auto& [lo, hi] : std::vector<std::pair<double, double>>{
             {0.0, 1.0},
             {1e-13, 3e-13},
             {1e-20, 3e-20},
             {1000001.0, 1000003.0},
             {1e9 + 1.0, 1e9 + 3.0},
             {1e12 + 1.0, 1e12 + 3.0},
             {1000.00001, 1000.00003},
             {-1e-300, 1e-300},
             {-1e300, 1e300},
             {0.0, 3e6},
             {123456.0, 123456.5},
             {-5.0, -4.999}}) {
        const TickSet set = ticks_for(lo, hi);
        CHECK(set.ticks.size() >= 3u);
        CHECK(set.ticks.size() <= 14u);
        CHECK(labels_distinct(set));
        // A label is the tick's place: read back, it is the same position to
        // within a small part of the step.
        const double step = set.ticks[1].value - set.ticks[0].value;
        for (const Tick& tick : set.ticks)
            CHECK(std::abs(std::stod(tick.label) - tick.value) <= step * 1e-3);
    }
    CHECK(labels(ticks_for(1000001.0, 1000003.0)) ==
          "1000001 1000001.5 1000002 1000002.5 1000003");
    CHECK(labels(ticks_for(1e-13, 3e-13)) == "1e-13 1.5e-13 2e-13 2.5e-13 3e-13");
    CHECK(labels(ticks_for(0.0, 2e6)) == "0 500000 1e+06 1.5e+06 2e+06");
}

TEST_CASE("very small and very close data is drawn over the height of the plot") {
    for (const std::vector<double>& y :
         {std::vector<double>{1e-13, 2e-13, 3e-13}, std::vector<double>{1e12 + 1, 1e12 + 2, 1e12 + 3},
          std::vector<double>{1e-300, 2e-300, 3e-300}}) {
        Figure figure;
        figure.size(400, 300);
        figure.axes().line(std::vector<double>{1.0, 2.0, 3.0}, y);
        const std::vector<Point> line = data_line(figure.build_scene());
        REQUIRE(line.size() == 3u);
        CHECK(line[0].y - line[2].y > 150.0);
        CHECK(std::abs(line[0].y - 2.0 * line[1].y + line[2].y) < 0.5);
    }
}

TEST_CASE("constant data stands in the middle of a real range") {
    for (const double value : {0.0, 5.0, 1e-13, -1e-13, 1e9, 1e15, 1e100}) {
        Figure figure;
        figure.size(400, 300);
        figure.axes().line({1.0, 2.0, 3.0}, {value, value, value});
        const Scene scene = figure.build_scene();
        const std::vector<Point> line = data_line(scene);
        REQUIRE(line.size() == 3u);
        CHECK(line[0].y > 60.0);
        CHECK(line[0].y < 240.0);
        const NiceRange range = nice_range(value, value, 6);
        CHECK(range.lo < value);
        CHECK(range.hi > value);
        CHECK(labels_distinct(linear_ticks(range.lo, range.hi, 6, {}, false)));
    }
}

TEST_CASE("every logarithmic axis refuses values it has no place for") {
    using Choose = Axis& (Axis::*)();
    for (const Choose scale : {static_cast<Choose>(&Axis::log10), static_cast<Choose>(&Axis::log2),
                               static_cast<Choose>(&Axis::ln)}) {
        for (const double bad : {0.0, -5.0, -1e-300}) {
            Figure figure;
            figure.axes().line({1.0, 2.0, 3.0}, {bad, 10.0, 100.0});
            (figure.axes().y_axis().*scale)();
            const std::string why = refusal(figure);
            CHECK(why.find("log axis requires positive values") != std::string::npos);
        }
        // An explicit range does not hide the fact, and has to be positive.
        Figure ranged;
        ranged.axes().scatter({1.0, 2.0}, {-1.0, 10.0});
        (ranged.axes().y_axis().*scale)().range(1.0, 100.0);
        CHECK(refusal(ranged).find("log axis requires positive values") != std::string::npos);
        Figure from_zero;
        from_zero.axes().line({1.0, 2.0}, {1.0, 10.0});
        (from_zero.axes().y_axis().*scale)().range(0.0, 100.0);
        CHECK(refusal(from_zero).find("range must be positive") != std::string::npos);
        // Along x too.
        Figure along;
        along.axes().line({0.0, 1.0, 2.0}, {1.0, 2.0, 3.0});
        (along.axes().x_axis().*scale)();
        CHECK(refusal(along).find("log axis requires positive values") != std::string::npos);
        // Positive data is drawn on all three.
        Figure fine;
        fine.axes().line({1.0, 2.0, 3.0}, {1e-5, 1.0, 1e5});
        (fine.axes().y_axis().*scale)();
        CHECK(refusal(fine) == "drawn");
    }
    // Drawing into a caller's scale follows the same rule.
    Scale x = Scale::linear(0.0, 3.0);
    Scale y = Scale::log2(1.0, 16.0);
    x.set_pixel_range(0.0, 100.0);
    y.set_pixel_range(100.0, 0.0);
    const LineSeries line(std::vector<double>{1.0, 2.0}, std::vector<double>{0.0, 4.0});
    CHECK_THROWS_AS(draw_series(line, x, y, RectF{0.0, 0.0, 100.0, 100.0}, Theme::print()), Error);
}

TEST_CASE("the ends of bars, areas and whiskers need no place on a logarithmic axis") {
    Figure figure;
    figure.size(400, 300);
    auto& bars = figure.axes().bar({"a", "b", "c"}, {1.0, 30.0, 2000.0});
    bars.value_error(std::vector<double>{2.0, 5.0, 100.0}); // the first reaches below zero
    figure.axes().y_axis().log10();
    const Scene scene = figure.build_scene();
    const std::vector<RectF> drawn = chart_test::filled(scene, figure.current_theme().series_color(0));
    REQUIRE(drawn.size() == 3u);
    // The smallest bar has a height, and equal ratios are equal heights.
    CHECK(drawn[0].h > 10.0);
    CHECK(drawn[1].h > drawn[0].h);
    CHECK(drawn[2].h > drawn[1].h);

    for (const auto& build : std::vector<void (*)(Axes&)>{
             [](Axes& axes) {
                 axes.area(std::vector<double>{1.0, 2.0}, std::vector<double>{3.0, 30.0});
             },
             [](Axes& axes) {
                 axes.histogram(std::vector<double>{1.0, 1.1, 1.2, 5.0, 9.0}, 8);
             },
             [](Axes& axes) {
                 axes.lollipop({"a", "b"}, {3.0, 30.0});
             },
             [](Axes& axes) {
                 axes.xbar({1.0, 2.0}, {3.0, 30.0});
             },
             [](Axes& axes) {
                 axes.bar({"a", "b"}, {3.0, 30.0}).stacked(true);
                 axes.bar({"b", "a"}, {5.0, 50.0}).stacked(true);
             }}) {
        Figure chart;
        build(chart.axes());
        chart.axes().y_axis().log10();
        CHECK(refusal(chart) == "drawn");
    }
}

TEST_CASE("logarithmic ticks: decades, base two, and ranges inside one decade") {
    CHECK(labels(log_ticks(1.0, 1000.0, {}, false)) == "1 10 100 1000");
    CHECK(labels(log_ticks(0.0625, 4.0, {}, false, 2.0)) == "0.0625 0.125 0.25 0.5 1 2 4");
    const TickSet inside = log_ticks(20.0, 40.0, {}, false);
    CHECK(inside.ticks.size() >= 3u);
    CHECK(labels_distinct(inside));
    const TickSet wide = log_ticks(1e-300, 1e300, {}, false);
    CHECK(wide.ticks.size() <= 40u);
    CHECK(labels_distinct(wide));
}

TEST_CASE("date axes show any year of the calendar, before 1970 too") {
    CHECK(format_datetime(0.0, "%Y-%m-%d %H:%M:%S") == "1970-01-01 00:00:00");
    CHECK(format_datetime(-1.0, "%Y-%m-%d %H:%M:%S") == "1969-12-31 23:59:59");
    CHECK(format_datetime(-86400.0 * 365.0 * 70.0 - 86400.0 * 17.0, "%Y-%m-%d") == "1900-01-01");
    CHECK(format_datetime(-2208988800.0, "%a %d %b %Y") == "Mon 01 Jan 1900");
    CHECK(format_datetime(951782400.0, "%Y-%m-%d %j") == "2000-02-29 060");
    CHECK(format_datetime(-11676096000.0, "%Y-%m-%d") == "1600-01-01");
    CHECK(format_datetime(4102444800.0, "%F") == "2100-01-01");
    CHECK(format_datetime(-62135596800.0, "%Y-%m-%d") == "0001-01-01");
    CHECK_THROWS_AS(format_datetime(0.0, "%Q"), Error);

    const TickSet years = datetime_ticks(-2208988800.0, 0.0, 6, {});
    CHECK(years.ticks.size() >= 4u);
    CHECK(labels(years).find("1920") != std::string::npos);
    const TickSet months = datetime_ticks(-315619200.0, -300000000.0, 6, {});
    CHECK(labels(months) == "1960-01 1960-02 1960-03 1960-04 1960-05 1960-06");
}

TEST_CASE("date axes refuse what is not a date, within bounds") {
    // Milliseconds in place of seconds is the usual slip, and the largest
    // timestamps used to overflow an integer.
    for (const double huge : {1e13, 1e19, 1e300, -1e18}) {
        Figure figure;
        figure.axes().line({0.0, huge}, {1.0, 2.0});
        figure.axes().x_axis().datetime();
        const std::string why = refusal(figure);
        CHECK(why.find(huge == 1e300 ? "too large to draw" : "-9999 to 9999") != std::string::npos);
    }
    for (const double span : {1e-3, 1.0, 60.0, 3600.0, 86400.0, 1e7, 1e9, 2e11}) {
        const TickSet set = datetime_ticks(1.7e9, 1.7e9 + span, 6, {});
        CHECK(set.ticks.size() >= 1u);
        CHECK(set.ticks.size() <= 40u);
    }
}

TEST_CASE("ticks stay bounded whatever count is asked for") {
    CHECK(linear_ticks(0.0, 1.0, 1000000000, {}, true).ticks.size() <= 1001u);
    CHECK(linear_ticks(0.0, 1.0, -5, {}, false).ticks.size() >= 1u);
    CHECK(linear_ticks(1e16, 1e16 + 4.0, 6, {}, true).ticks.size() <= 1001u);
    CHECK(datetime_ticks(0.0, 1e9, 1000000000, {}).ticks.size() <= 1001u);
    Figure figure;
    figure.axes().line({0.0, 1.0}, {0.0, 1.0});
    figure.axes().y_axis().target_tick_count(1000000000);
    CHECK(figure.to_svg().size() < 400000u);
}

TEST_CASE("symlog axes keep their margin on the axis, not in the data") {
    // Two percent of a million is far below the linear part around zero: the
    // axis used to begin several powers of ten below the data.
    Figure figure;
    figure.size(400, 300);
    figure.axes().line({1.0, 2.0, 3.0}, {0.0, 1000.0, 1e6});
    figure.axes().y_axis().symlog();
    const Scene scene = figure.build_scene();
    CHECK(!chart_test::shows(scene, "-100"));
    CHECK(!chart_test::shows(scene, "-10000"));
    CHECK(chart_test::shows(scene, "0"));
    CHECK(chart_test::shows(scene, "1e+06"));
}
