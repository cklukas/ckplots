// ckplots cplot — chart bounds: oversized requests fail fast, large data stays fast
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A bin width, a tick count or a level count is a small number that asks for
// any amount of work, so each has a limit and is refused past it. Large data
// is not refused; the cases at the end hold the charts to a cost in proportion
// to it (they took minutes when a step was quadratic).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <cplot/error.hpp>
#include <cplot/figure.hpp>
#include <cplot/limits.hpp>
#include <cplot/structured_charts.hpp>
#include <cplot/ticks.hpp>
#include <cworks/microtest.hpp>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"

using namespace cplot;

namespace {

constexpr double kFastSeconds = 5.0; ///< a refusal, with a margin for a busy machine
constexpr double kDrawSeconds = 30.0;

double seconds(const std::function<void()>& work) {
    const auto started = std::chrono::steady_clock::now();
    work();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
}

/// Building the figure fails with a reason that mentions `needle`, quickly.
void check_refused(const std::function<void(Figure&)>& build, const std::string& needle) {
    std::string why = "drawn";
    const double took = seconds([&] {
        try {
            Figure figure;
            build(figure);
            (void)figure.build_scene();
        } catch (const Error& error) {
            why = error.what();
        }
    });
    CHECK(why.find(needle) != std::string::npos);
    CHECK(took < kFastSeconds);
}

/// Why a diagram is not drawn; "drawn" when it is.
std::string refusal(const std::string& source) {
    try {
        (void)cdiagram::render(source);
    } catch (const cdiagram::Error& error) {
        return error.what();
    }
    return "drawn";
}

/// A tree with one node on each of `levels` levels.
std::string deep_treemap(int levels) {
    std::string source = "treemap-beta\n";
    for (int i = 1; i < levels; ++i) source += std::string(static_cast<std::size_t>(i), ' ') + "\"branch\"\n";
    return source + std::string(static_cast<std::size_t>(levels), ' ') + "\"leaf\": 1\n";
}

} // namespace

TEST_CASE("bounds: a histogram has at most 100000 bins") {
    const std::vector<double> data{0.0, 1.0, 5.0, 100.0};
    check_refused([&](Figure& f) { f.axes().histogram(data, 100000000); }, "bins");
    check_refused([&](Figure& f) { f.axes().histogram(data, 2147483647); }, "bins");
    check_refused([&](Figure& f) { f.axes().histogram(data).bin_width(1e-6); }, "bins");
    check_refused([&](Figure& f) { f.axes().histogram(data).bin_width(1e-300); }, "bins");
    Figure figure;
    figure.axes().histogram(data, static_cast<int>(kMaxHistogramBins));
    CHECK(seconds([&] { (void)figure.build_scene(); }) < kDrawSeconds);
}

TEST_CASE("bounds: a histogram of far-apart values picks a number of bins it can draw") {
    // The automatic rule divides the range by a spread of the middle half; one
    // outlier used to ask for more bins than an int holds.
    std::vector<double> data;
    for (int i = 0; i < 1000; ++i) data.push_back(i * 1e-6);
    data.push_back(1e12);
    Figure figure;
    figure.axes().histogram(data);
    CHECK(seconds([&] { (void)figure.build_scene(); }) < kDrawSeconds);
}

TEST_CASE("bounds: a contour plot has at most 1000 levels") {
    const std::vector<double> at{0.0, 1.0};
    const std::vector<double> z{0.0, 1.0, 2.0, 3.0};
    check_refused([&](Figure& f) { f.axes().contour(at, at, z, 2, 2).level_count(1000000000); },
                  "level_count");
    std::vector<double> levels;
    for (int i = 0; i < 1001; ++i) levels.push_back(i);
    check_refused([&](Figure& f) { f.axes().contour(at, at, z, 2, 2).levels(levels); }, "levels");
}

TEST_CASE("bounds: tick counts are held to what an axis can show") {
    for (const int count : {1000000000, 2147483647}) {
        Figure figure;
        figure.axes().line({0.0, 1.0}, {0.0, 1.0});
        figure.axes().x_axis().target_tick_count(count).minor_ticks(true);
        figure.axes().y_axis().target_tick_count(count).log10();
        figure.axes().y_axis().range(1e-100, 1e100);
        figure.axes().line({0.5}, {1.0});
        CHECK(seconds([&] {
                  try {
                      (void)figure.build_scene();
                  } catch (const Error&) { // the zero has no place on the log axis
                  }
              }) < kFastSeconds);
    }
}

TEST_CASE("bounds: a treemap has at most 500 levels") {
    check_refused(
        [](Figure& f) {
            TreemapNode node{"leaf", "leaf", 1.0, {}, {}, 0};
            for (int i = 0; i < 1000; ++i) {
                TreemapNode parent{"n" + std::to_string(i), "n", {}, {}, {}, 0};
                parent.children.push_back(std::move(node));
                node = std::move(parent);
            }
            TreemapChart chart;
            chart.roots.push_back(std::move(node));
            f.treemap(std::move(chart));
        },
        "levels");
}

TEST_CASE("bounds: labels are placed beside lines that run far out of the plot") {
    // The boxes a label keeps off are laid along what the plot shows of a
    // line. Along all of it, one segment here would take more than any memory.
    std::vector<double> x, y;
    for (int i = 0; i < 2000; ++i) {
        x.push_back(i / 2000.0);
        y.push_back(i % 2 == 0 ? -1e100 : 1e100);
    }
    for (const bool steps : {false, true}) {
        const double took = seconds([&] {
            Figure figure;
            figure.size(480, 360);
            Axes& axes = figure.axes();
            if (steps)
                axes.step(x, y);
            else
                axes.line(x, y);
            axes.scatter({0.25, 0.75}, {0.5, 0.5}).point_labels(std::vector<std::string>{"a", "b"});
            axes.y_axis().range(0.0, 1.0);
            CHECK(figure.to_svg().size() < 4000000u);
        });
        CHECK(took < kDrawSeconds);
    }
}

TEST_CASE("bounds: large categorical data takes time in proportion") {
    constexpr std::size_t kCount = 40000;
    std::vector<std::string> names;
    std::vector<double> values;
    for (std::size_t i = 0; i < kCount; ++i) {
        names.push_back("k" + std::to_string(i % (kCount / 4))); // each name four times
        values.push_back(i % 7 == 0 ? -1.0 : 2.0);
    }
    Figure figure;
    figure.axes().bar(names, values).stacked(true);
    figure.axes().bar(names, values).stacked(true);
    figure.axes().waterfall(names, values);
    CHECK(seconds([&] { (void)figure.build_scene(); }) < kDrawSeconds);
}

TEST_CASE("bounds: one contour line through a large grid is chained in linear time") {
    // A spiral-like ridge: the line at level zero visits most cells once.
    constexpr std::size_t kSide = 600;
    std::vector<double> at, z;
    for (std::size_t i = 0; i < kSide; ++i) at.push_back(static_cast<double>(i));
    for (std::size_t r = 0; r < kSide; ++r)
        for (std::size_t c = 0; c < kSide; ++c) {
            // Stripes joined at alternating ends make a single long line.
            const bool stripe = r % 4 < 2;
            const bool turn = (r / 4) % 2 == 0 ? c + 2 > kSide - 2 : c < 2;
            z.push_back(stripe || turn ? 1.0 : -1.0);
        }
    Figure figure;
    const std::vector<double> level{0.0};
    figure.axes().contour(at, at, z, kSide, kSide).levels(level);
    CHECK(seconds([&] { (void)figure.build_scene(); }) < kDrawSeconds);
}

TEST_CASE("bounds: wide treemaps and busy sankey nodes take time in proportion") {
    TreemapChart tiles;
    for (int i = 0; i < 20000; ++i)
        tiles.roots.push_back({"n" + std::to_string(i), "n", 1.0 + i % 5, {}, {}, 0});
    Figure treemap;
    treemap.treemap(tiles);
    CHECK(seconds([&] { (void)treemap.build_scene(); }) < kDrawSeconds);

    SankeyChart flows;
    flows.node("hub", "hub");
    for (int i = 0; i < 3000; ++i) {
        const std::string id = "n" + std::to_string(i);
        flows.node(id, id).link(id, "hub", 1.0 + i % 3);
    }
    Figure sankey;
    sankey.sankey(flows);
    CHECK(seconds([&] { (void)sankey.build_scene(); }) < kDrawSeconds);
}

TEST_CASE("bounds: a treemap has at most 64 levels") {
    // The walks over a tree are recursive: a deeper one takes the stack of a
    // thread, and no picture shows it.
    CHECK(refusal(deep_treemap(kMaxTreemapLevels)) == "drawn");
    const std::string why = refusal(deep_treemap(kMaxTreemapLevels + 1));
    CHECK(why.find("line 66") != std::string::npos);
    CHECK(why.find("more than 64 levels") != std::string::npos);
    CHECK(refusal(deep_treemap(350)) == why);

    TreemapNode tree{"n0", "leaf", 1.0, {}, {}, 0};
    for (int i = 1; i <= kMaxTreemapLevels; ++i) {
        TreemapNode branch{"n" + std::to_string(i), "branch", {}, {}, {}, 0};
        branch.children.push_back(std::move(tree));
        tree = std::move(branch);
    }
    TreemapChart chart;
    chart.roots.push_back(std::move(tree));
    check_refused([&](Figure& f) { f.treemap(chart); }, "more than 64 levels");
}

TEST_CASE("bounds: numbers and ranges that no axis can show are refused with a reason") {
    const auto refused = [](const std::string& source, const std::string& reason) {
        const std::string why = refusal(source);
        if (why.find(reason) == std::string::npos)
            std::fprintf(stderr, "%s\n  gives: %s\n", source.c_str(), why.c_str());
        CHECK(why.find(reason) != std::string::npos);
    };
    // The distance of two finite numbers need not be one.
    refused("xychart-beta\nline [1e308, -1e308]\n", "too large to draw");
    refused("xychart-beta\ny-axis -1e308 --> 1e308\nline [1, 2]\n", "too large to draw");
    refused("xychart-beta\nx-axis \"x\" 0 --> 1e-320\nline [1, 2, 3]\n", "too narrow to draw");
    refused("radar-beta\naxis a, b, c\ncurve x{1e308, 1e308, -1e308}\nmin -1e308\nmax 1e308\n",
            "too large to draw");
    refused("radar-beta\naxis a, b, c\ncurve x{1, 2, 3}\nmin -1e308\nmax 1e308\n", "too large to draw");
    refused("radar-beta\naxis a, b, c\ncurve x{0, 0, 0}\nmax 1e-320\n", "too narrow to draw");
    refused("pie\n\"a\" : 1e308\n\"b\" : 1e308\n", "too large to draw");
    refused("sankey-beta\na,b,1e-320\nb,c,1e-320\n", "too small to draw");
    refused("sankey-beta\na,b,1e308\n", "too large to draw");

    const double huge[] = {1e308, -1e308};
    const double at[] = {0.0, 1.0};
    check_refused([&](Figure& f) { f.axes().heatmap({"a", "b"}, {"r"}, huge, 1, 2).colorbar(true); },
                  "too large to draw");
    check_refused([&](Figure& f) { f.axes().scatter(at, at).color_by(huge); }, "too large to draw");
    check_refused([&](Figure& f) {
        f.axes().scatter(at, at).color_by(at).color_range(-1e308, 1e308).colorbar(true);
    }, "too large to draw");
    CHECK(detail::linear_ticks(-1e308, 1e308, 6, {}, false).ticks.empty());
}

TEST_CASE("bounds: the size a chart asks for has a limit") {
    struct Kind {
        std::string settings, width, height, body;
        double plain_width, plain_height; ///< what is used in place of a size that is refused
    };
    const std::vector<Kind> kinds{
        {"xyChart", "width", "height", "xychart-beta\nline [1, 5, 3]\n", 760.0, 460.0},
        {"radar", "width", "height", "radar-beta\naxis a, b, c\ncurve x{1, 2, 3}\n", 680.0, 560.0},
        {"sankey", "width", "height", "sankey-beta\nA,B,10\n", 800.0, 440.0},
        {"quadrantChart", "chartWidth", "chartHeight", "quadrantChart\nA: [0.3, 0.6]\n", 560.0, 500.0}};
    for (const Kind& kind : kinds) {
        const auto draw = [&](const std::string& key, const std::string& size, std::string& notes) {
            cworks::Diagnostics said;
            cdiagram::RenderOptions options;
            options.diagnostics = &said;
            Scene scene = cdiagram::render("---\nconfig:\n  " + kind.settings + ":\n    " + key + ": " +
                                               size + "\n---\n" + kind.body, options);
            for (const cworks::Diagnostic& one : said) notes += one.message + "\n";
            return scene;
        };
        for (const std::string size : {"100001", "1e300", "inf", "nan", "0", "-5"}) {
            std::string notes;
            CHECK_EQ(draw(kind.width, size, notes).width, kind.plain_width);
            CHECK(notes.find("'" + kind.width + "'") != std::string::npos);
            notes.clear();
            CHECK_EQ(draw(kind.height, size, notes).height, kind.plain_height);
            CHECK(notes.find("'" + kind.height + "'") != std::string::npos);
        }
        std::string notes;
        CHECK_EQ(draw(kind.width, "100000", notes).width, 100000.0);
        CHECK_EQ(draw(kind.height, "100000", notes).height, 100000.0);
        CHECK(notes.empty());
    }
}

TEST_CASE("bounds: long texts are measured, not suffered") {
    const std::string text(200000, 'x');
    std::string words;
    for (int i = 0; i < 40000; ++i) words += "word ";
    for (const std::string& label : {text, words}) {
        Figure figure;
        figure.axes().title(label).subtitle(label).x_label(label).y_label(label);
        figure.axes().bar({label, "b"}, {1.0, 2.0}).label(label);
        CHECK(seconds([&] { (void)figure.build_scene(); }) < kDrawSeconds);
    }
}
