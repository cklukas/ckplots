// ckplots cplot — what docs/errors.md promises about data and limits
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// One test for each sentence of the page that a reader may rely on.
#include <cmath>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <cplot/error.hpp>
#include <cplot/figure.hpp>
#include <cplot/structured_charts.hpp>
#include <cworks/microtest.hpp>

#include "chart_probe.hpp"

using namespace cplot;
using namespace chart_test;

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

/// What the chart says when it is refused; "drawn" when it is not.
std::string outcome(const std::function<void(Figure&)>& make) {
    try {
        Figure figure;
        make(figure);
        (void)figure.build_scene();
    } catch (const Error& error) {
        return error.what();
    }
    return "drawn";
}

bool refused(const std::function<void(Figure&)>& make) { return outcome(make) != "drawn"; }

std::vector<double> counting(std::size_t count) {
    std::vector<double> out;
    for (std::size_t i = 0; i < count; ++i) out.push_back(static_cast<double>(i % 17));
    return out;
}

} // namespace

TEST_CASE("errors page: charts of a whole are refused without data") {
    for (const std::vector<double>& none : {std::vector<double>{kNaN, kNaN}, {kInf, -kInf}}) {
        CHECK(outcome([&](Figure& f) { f.axes().heatmap({"a", "b"}, {"r"}, none, 1, 2); })
                  .find("heatmap: none of its values is a number") != std::string::npos);
        CHECK(refused([&](Figure& f) { f.axes().pie({"a", "b"}, none); }));
        CHECK(refused([&](Figure& f) { f.axes().funnel({"a", "b"}, none); }));
        CHECK(refused([&](Figure& f) { f.axes().radar({"a", "b"}, none); }));
    }
    CHECK(refused([](Figure& f) { f.sankey(SankeyChart{}); }));
    CHECK(refused([](Figure& f) { f.treemap(TreemapChart{}); }));
    // The others are allowed to have none.
    const std::vector<double> none{kNaN, kNaN};
    CHECK_EQ(outcome([&](Figure& f) { f.axes().line(none, none); }), "drawn");
    CHECK_EQ(outcome([&](Figure& f) { f.axes().scatter(none, none); }), "drawn");
    CHECK_EQ(outcome([&](Figure& f) { f.axes().bar({"a", "b"}, none); }), "drawn");
    CHECK_EQ(outcome([&](Figure& f) { f.axes().histogram(none); }), "drawn");
}

TEST_CASE("errors page: one missing value beside others") {
    const std::vector<double> some{1.0, kNaN, 2.0};
    const std::vector<std::string> names{"a", "b", "c"};
    CHECK_EQ(outcome([&](Figure& f) { f.axes().heatmap(names, {"r"}, some, 1, 3); }), "drawn");
    CHECK(refused([&](Figure& f) { f.axes().pie(names, some); }));
    CHECK(refused([&](Figure& f) { f.axes().funnel(names, some); }));
    CHECK(refused([&](Figure& f) { f.axes().radar(names, some); }));
}

TEST_CASE("errors page: values below 1e-300 are zero on a scale of numbers, not as shares") {
    // The line of 1e-301 is flat, one of 1e-299 is not.
    const auto rise = [](double value) {
        Figure figure;
        figure.axes().line({0, 1}, {0.0, value}).color(Color::rgb(0x010203));
        for (const PolylineItem& line : items<PolylineItem>(figure.build_scene()))
            if (line.style.stroke == Color::rgb(0x010203)) return line.points.front().y - line.points.back().y;
        return -1.0;
    };
    CHECK(std::abs(rise(1e-301)) < 1e-9);
    CHECK(rise(1e-299) > 100.0);
    CHECK_EQ(outcome([](Figure& f) { f.axes().pie({"a", "b"}, {1e-301, 3e-301}); }), "drawn");
    CHECK_EQ(outcome([](Figure& f) {
        f.axes().line({0, 1}, {1e-301, 1e-302});
        f.axes().y_axis().log10();
    }), "drawn");
    CHECK(refused([](Figure& f) { f.sankey(SankeyChart{}.link("a", "b", 1e-301)); }));
}

TEST_CASE("errors page: the ends of an axis are equal, apart, or refused") {
    const auto with = [](double lo, double hi) {
        return outcome([&](Figure& f) {
            f.axes().line({0, 1}, {0, 2});
            f.axes().y_axis().range(lo, hi);
        });
    };
    CHECK_EQ(with(1.0, 1.0), "drawn");
    CHECK_EQ(with(1.0, 1.0 + 1e-9), "drawn");
    CHECK(with(1.0, 1.0 + 1e-15).find("too narrow to draw") != std::string::npos);
    // Two equal ends lie in the middle of the axis.
    Figure figure;
    figure.axes().scatter({0.0, 1.0}, {5.0, 5.0});
    figure.axes().y_axis().range(5.0, 5.0);
    const std::vector<CircleItem> points = items<CircleItem>(figure.build_scene());
    CHECK_EQ(points.size(), 2u);
    CHECK(points[0].center.y > figure.height() * 0.3);
    CHECK(points[0].center.y < figure.height() * 0.7);
}

TEST_CASE("errors page: a thinned line counts the points it draws") {
    const std::vector<double> y = counting(5000);
    std::vector<double> x;
    for (std::size_t i = 0; i < y.size(); ++i) x.push_back(static_cast<double>(i));
    const auto warnings = [&](const std::function<void(LineSeries&)>& change) {
        Figure figure;
        RenderLimits limits;
        limits.series_points = {1'000, 100'000};
        figure.limits(limits);
        change(figure.axes().line(x, y));
        return figure.build_scene().diagnostics.size();
    };
    CHECK_EQ(warnings([](LineSeries&) {}), 1u);
    CHECK_EQ(warnings([](LineSeries& s) { s.downsample(500); }), 0u);
    CHECK_EQ(warnings([](LineSeries& s) { s.downsample(2000); }), 1u);
    // Two points keep no shape, and error bars and names stay at every point.
    CHECK_EQ(warnings([](LineSeries& s) { s.downsample(2); }), 1u);
    CHECK_EQ(warnings([&](LineSeries& s) { s.downsample(500).y_error(y); }), 1u);

    // Its marks are those of the points it keeps.
    Figure figure;
    figure.axes().line(x, y).downsample(100).marker(Marker::Circle);
    CHECK_EQ(items<CircleItem>(figure.build_scene()).size(), 100u);
}

TEST_CASE("errors page: a refusal names the function that sets the limit") {
    const std::vector<double> y = counting(200);
    const std::string why = outcome([&](Figure& f) {
        RenderLimits limits;
        limits.series_points = {10, 100};
        f.limits(limits);
        f.axes().line(y, y);
    });
    CHECK(why.find("200 points") != std::string::npos);
    CHECK(why.find("hard limit 100") != std::string::npos);
    CHECK(why.find("Figure::limits()") != std::string::npos);
    CHECK(why.find("central config") == std::string::npos);
}
