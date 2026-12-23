// ckplots cplot — every chart, any numbers: a sound picture or a clear refusal
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Values come from measurements, files and other programs. Whatever they are,
// a chart either draws a file any viewer can read (all numbers finite and
// within reach, a bounded size) or throws cplot::Error and says why.
#include <cplot/color.hpp>
#include <cplot/error.hpp>
#include <cplot/figure.hpp>
#include <cplot/limits.hpp>
#include <cplot/structured_charts.hpp>
#include <cplot/svg.hpp>

#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <string>
#include <vector>

#include "cworks/microtest.hpp"
#include "chart_kinds.hpp"

using namespace cplot;
using namespace chart_test;

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kMax = std::numeric_limits<double>::max();
constexpr double kMin = std::numeric_limits<double>::denorm_min();

struct Data {
    std::string name;
    Values values;
};

std::vector<Data> data_sets() {
    return {{"empty", {}},
            {"one", {3.0}},
            {"zero", {0.0}},
            {"ordinary", {3.0, 1.0, 4.0, 1.5, 9.0, 2.6}},
            {"constant", {5.0, 5.0, 5.0, 5.0}},
            {"zeros", {0.0, 0.0, 0.0}},
            {"negative", {-3.0, -1.0, -4.0, -1.0, -5.0}},
            {"mixed", {-3.0, 1.0, 0.0, 5.0, -9.0}},
            {"missing", {1.0, kNaN, 3.0, kNaN, 5.0}},
            {"all missing", {kNaN, kNaN, kNaN}},
            {"infinite", {1.0, kInf, 3.0, -kInf, 5.0}},
            {"all infinite", {kInf, kInf, -kInf}},
            {"huge", {1e149, -1e149, 5e148, 0.0}},
            {"huge and small", {1e149, 1.0, 1e-149, 2.0}},
            {"beyond", {1e300, 2e300, -1e300}},
            {"largest", {kMax, -kMax, kMax}},
            {"tiny", {1e-300, 2e-300, 3e-300}},
            {"smallest", {kMin, 2.0 * kMin, 0.0}},
            {"largest above zero", {kMax, kMax, 0.5 * kMax}},
            {"smallest above zero", {kMin, 2.0 * kMin, kMin}},
            {"close", {1.0, 1.0 + 1e-15, 1.0 + 2e-15}},
            {"close and large", {1e15, 1e15 + 1.0, 1e15 + 2.0}},
            {"many decades", {1e-140, 1e-70, 1.0, 1e70, 1e140}}};
}

struct Outcome {
    bool drawn = false;
    std::string problem; ///< empty when the outcome is an acceptable one
};

Outcome try_chart(const Kind& kind, const Data& data, const std::function<void(Figure&)>& prepare) {
    Outcome out;
    try {
        Figure figure;
        figure.size(480, 360);
        kind.build(figure, data.values);
        prepare(figure);
        const Scene scene = figure.build_scene();
        const std::string svg = SvgRenderer().render(scene);
        out.drawn = true;
        if (std::string bad = lost_mark(scene); !bad.empty())
            out.problem = "a " + bad + " has no place";
        else if (bad = unreadable_number(svg); !bad.empty())
            out.problem = "the picture holds the number " + bad;
        else if (svg.size() > 2000000u)
            out.problem = "the picture has " + std::to_string(svg.size()) + " bytes";
    } catch (const Error& error) {
        if (std::string(error.what()).size() < 10u) out.problem = "an error without a reason";
    } catch (const std::exception& error) {
        out.problem = std::string("an exception of another type: ") + error.what();
    }
    return out;
}

void check_all(const char* what, const std::function<void(Figure&)>& prepare) {
    for (const Kind& kind : kinds())
        for (const Data& data : data_sets()) {
            const Outcome outcome = try_chart(kind, data, prepare);
            if (!outcome.problem.empty())
                std::fprintf(stderr, "%s, %s data%s: %s\n", kind.name.c_str(), data.name.c_str(),
                             what, outcome.problem.c_str());
            CHECK(outcome.problem.empty());
        }
}

} // namespace

TEST_CASE("any numbers give a readable picture or a clear refusal") {
    check_all("", [](Figure&) {});
}

TEST_CASE("any numbers on other scales give a readable picture or a clear refusal") {
    const auto axes_of = [](Figure& f) -> Axes* {
        return f.has_structured_chart() ? nullptr : &f.axes();
    };
    check_all(", log y", [&](Figure& f) { if (Axes* a = axes_of(f)) a->y_axis().log10(); });
    check_all(", log x", [&](Figure& f) { if (Axes* a = axes_of(f)) a->x_axis().log2(); });
    check_all(", symlog", [&](Figure& f) {
        if (Axes* a = axes_of(f)) {
            a->x_axis().symlog();
            a->y_axis().symlog();
        }
    });
    check_all(", dates", [&](Figure& f) { if (Axes* a = axes_of(f)) a->x_axis().datetime(); });
    check_all(", a narrow range", [&](Figure& f) {
        if (Axes* a = axes_of(f)) {
            a->x_axis().range(1.0, 1.0 + 1e-9);
            a->y_axis().range(1.0, 1.0 + 1e-9);
        }
    });
    check_all(", a wide range", [&](Figure& f) {
        if (Axes* a = axes_of(f)) a->y_axis().range(-1e149, 1e149);
    });
}

TEST_CASE("ordinary data is drawn by every chart") {
    for (const Kind& kind : kinds()) {
        // A share outside [0, 1] and an unordered axis are refused for a reason.
        const bool ordered = kind.name == "spectrogram at values" || kind.name == "colour grid";
        const Data data{"plain", kind.name == "quadrant" ? Values{0.1, 0.5, 0.9}
                                 : ordered               ? Values{1.0, 2.0, 4.0}
                                                         : Values{3.0, 1.0, 4.0, 1.5, 9.0, 2.6}};
        const Outcome outcome = try_chart(kind, data, [](Figure&) {});
        if (!outcome.drawn) std::fprintf(stderr, "%s is not drawn\n", kind.name.c_str());
        CHECK(outcome.drawn);
    }
}

TEST_CASE("ranges and sizes that are no numbers are refused") {
    for (const double bad : {kNaN, kInf, -kInf}) {
        Figure figure;
        figure.axes().line({0.0, 1.0}, {0.0, 1.0});
        figure.axes().y_axis().range(0.0, bad);
        CHECK_THROWS_AS(figure.to_svg(), Error);
        Figure symlog;
        symlog.axes().line({0.0, 1.0}, {0.0, 1.0});
        symlog.axes().y_axis().symlog().linthresh(bad);
        CHECK_THROWS_AS(symlog.to_svg(), Error);
    }
}

TEST_CASE("a figure has a size a picture can have") {
    for (const double bad : {kNaN, kInf, -kInf, 0.0, -1.0, 100001.0, 1e300}) {
        Figure figure;
        CHECK_THROWS_AS(figure.size(bad, 100.0), Error);
        CHECK_THROWS_AS(figure.size(100.0, bad), Error);
    }
    for (const double bad : {kNaN, kInf, 0.0}) CHECK_THROWS_AS(Figure{}.dpi(bad), Error);
    Figure largest;
    largest.size(kMaxFigureSide, 100.0).axes().line({0.0, 1.0}, {0.0, 1.0});
    CHECK(unreadable_number(largest.to_svg()).empty());
}

TEST_CASE("histogram and wind rose settings that are no numbers are refused") {
    const Values data{0.0, 1.0, 2.0};
    for (const double bad : {kNaN, kInf}) {
        Figure figure;
        HistogramSeries& bars = figure.axes().histogram(data);
        CHECK_THROWS_AS(bars.bin_width(bad), Error);
        CHECK_THROWS_AS(bars.range(0.0, bad), Error);
        CHECK_THROWS_AS(bars.range(-bad, 1.0), Error);
    }
    Figure figure;
    CHECK_THROWS_AS(figure.axes().histogram(Values{kMax, -kMax}), Error);
    CHECK_THROWS_AS(figure.axes().histogram(data).range(-kMax, kMax), Error);
    CHECK_THROWS_AS(figure.axes().wind_rose(Values{1.0, kMax}), Error);
    // The narrowest range there is: its bins have no width a double can hold.
    Figure narrow;
    const HistogramSeries& one = narrow.axes().histogram(data).range(0.0, kMin);
    double counted = 0.0;
    for (const double count : one.bin_counts()) counted += count;
    CHECK(counted == 3.0);
}

TEST_CASE("mixing colours by a share that is no number gives the first colour") {
    const Color a = Color::rgb(0x102030);
    const Color b = Color::rgb(0xF0E0D0);
    CHECK(lerp(a, b, kNaN) == a);
    CHECK(lerp(a, b, -kInf) == a);
    CHECK(lerp(a, b, kInf) == b);
}
