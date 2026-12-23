// ckplots cplot — chart bounds: names on points take bounded time and memory
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A place for every name is searched for among many. A few hundred bytes can
// ask for a long search: names on one spot, a value far outside its axis, or a
// distance no plot has. The search counts its comparisons and stops at a fixed
// number.
#include <algorithm>
#include <cstddef>
#include <string>
#include <variant>
#include <vector>

#include <cplot/error.hpp>
#include <cplot/figure.hpp>
#include <cplot/svg.hpp>
#include <cplot/structured_charts.hpp>
#include <cworks/microtest.hpp>

#include "cdiagram/render.hpp"
#include "label_layout.hpp"
#include "work_meter.hpp"

using namespace cplot;
using ckplots_bounds::Work;
using ckplots_bounds::work_of;

namespace {

constexpr double kSeconds = 10.0;    ///< of the processor; a quick one takes 0.8
constexpr double kMegabytes = 150.0; ///< at the same time

struct Picture {
    Scene scene;
    cworks::Diagnostics notes;
    std::string svg;
};

/// Draw a diagram, and check that this takes no long time and no large memory.
Picture drawn(const std::string& source) {
    Picture out;
    const Work work = work_of([&] {
        cdiagram::RenderOptions options;
        options.diagnostics = &out.notes;
        out.scene = cdiagram::render(source, options);
        out.svg = SvgRenderer().render(out.scene);
    });
    CHECK(work.seconds < kSeconds);
    CHECK(work.megabytes < kMegabytes);
    return out;
}

std::string numbered(const char* before, int i) { return before + std::to_string(i); }

std::size_t texts_starting(const Scene& scene, const std::string& start) {
    std::size_t count = 0;
    for (const PlacedItem& item : collect_items(scene.root))
        if (const auto* text = std::get_if<TextItem>(item.item))
            count += text->text.starts_with(start) ? 1 : 0;
    return count;
}

} // namespace

TEST_CASE("bounds: a point label is looked for within the plot, whatever the distance allowed") {
    const auto chart = [](double farthest) {
        Figure figure;
        PointLabelLayout layout;
        layout.max_distance = farthest;
        figure.axes().scatter({1, 1.01, 1.02, 5}, {1, 1.01, 1.02, 5})
            .point_labels({"one", "two", "three", "four"});
        figure.axes().point_label_options(layout);
        std::string svg;
        const Work work = work_of([&] { svg = figure.to_svg(); });
        CHECK(work.seconds < kSeconds);
        CHECK(work.megabytes < kMegabytes);
        return svg;
    };
    // The plot is smaller than the first of these distances.
    CHECK(chart(1e300) == chart(5000.0));
}

TEST_CASE("bounds: a diagram names the farthest a point label may be") {
    const auto with = [](const std::string& distance) {
        return drawn("---\nconfig:\n  xyChart:\n    pointLabels:\n      maxDistance: " + distance +
                     "\n---\nxychart-beta\nline [1 \"a\", 1.01 \"b\", 3 \"c\"]\n");
    };
    CHECK(with("9000").notes.empty());
    for (const char* distance : {"1e300", "10001", "-1"}) {
        const Picture picture = with(distance);
        CHECK(picture.notes.size() == 1u);
        CHECK(!picture.notes.empty() &&
              picture.notes[0].message.find("at most 10000") != std::string::npos);
        CHECK(texts_starting(picture.scene, "a") == 1u);
    }
}

TEST_CASE("bounds: a connector of point labels is no wider than a line") {
    const Picture picture = drawn(
        "---\nconfig:\n  xyChart:\n    pointLabels:\n      leaderWidth: 1e9\n---\n"
        "xychart-beta\nline [1 \"a\", 2 \"b\"]\n");
    CHECK(picture.notes.size() == 1u);
    CHECK(!picture.notes.empty() &&
          picture.notes[0].message.find("pointLabels.leaderWidth") != std::string::npos);
}

TEST_CASE("bounds: a value far outside its axis costs no more than one inside") {
    for (const char* value : {"1e9", "-1e9", "1e150"}) {
        const Picture picture =
            drawn(std::string("xychart-beta\ny-axis 0 --> 1\nline [1 \"a\", ") + value +
                  ", 0.5 \"b\"]\n");
        // The names at the points that are seen have their usual places.
        CHECK(texts_starting(picture.scene, "a") == 1u);
        CHECK(texts_starting(picture.scene, "b") == 1u);
    }
}

TEST_CASE("bounds: the search for places ends after a fixed amount of work") {
    // Every label asks for a place in the same corner of the plot.
    const ApproxTextMeasurer measurer;
    const auto placed = [&](int count, bool required) {
        std::vector<detail::PointLabelRequest> requests;
        detail::LabelSurroundings scene;
        scene.plot = {0.0, 0.0, 700.0, 400.0};
        for (int i = 0; i < count; ++i) {
            detail::PointLabelRequest request;
            request.text = numbered("name ", i);
            request.anchor = {300.0 + 7.0 * (i % 9), 200.0 + 5.0 * (i % 5)};
            request.clearance = 4.0;
            request.required = required;
            requests.push_back(request);
        }
        for (int i = 0; i < 40; ++i)
            scene.lines.push_back({{10.0 * i, 0.0}, {700.0 - 10.0 * i, 400.0}, 1.0});
        return detail::place_point_labels(requests, scene, Font{}, colors::black, {}, colors::black,
                                          measurer);
    };
    for (const bool required : {false, true})
        for (const int count : {5, 27, 200, 3000}) {
            detail::PlacedPointLabels found;
            const Work work = work_of([&] { found = placed(count, required); });
            CHECK(found.work <= detail::kMostLabelWork);
            CHECK(work.seconds < kSeconds);
            CHECK(work.megabytes < kMegabytes);
            CHECK(found.labels.size() + found.on_marks.size() + found.unplaced.size() ==
                  static_cast<std::size_t>(count));
        }
}

TEST_CASE("bounds: thousands of names take part evenly, and the others are reported") {
    std::string line = "xychart-beta\nline [";
    for (int i = 0; i < 4000; ++i)
        line += (i > 0 ? ", " : "") + std::to_string(i * 37 % 100) + " \"" + numbered("n", i) + "\"";
    const Picture picture = drawn(line + "]\n");
    const std::size_t shown = texts_starting(picture.scene, "n");
    CHECK(shown + picture.scene.unplaced_labels.size() == 4000u);
    CHECK(picture.notes.size() == 1u);

    std::string points = "quadrantChart\n";
    for (int i = 0; i < 3000; ++i)
        points += numbered("p", i) + ": [" + std::to_string((i * 377 % 1000) / 1000.0) + ", " +
                  std::to_string((i * 613 % 997) / 1000.0) + "]\n";
    const Picture quadrant = drawn(points);
    CHECK(texts_starting(quadrant.scene, "p") + quadrant.scene.unplaced_labels.size() == 3000u);

    // Where there is room for some, they come from the whole row of points.
    Figure figure;
    std::vector<double> at, level;
    std::vector<std::string> names;
    for (int i = 0; i < 5000; ++i) {
        at.push_back(i);
        level.push_back(i % 2);
        names.push_back(numbered("n", i));
    }
    figure.size(4000, 400).axes().scatter(at, level).point_labels(names);
    const Scene row = figure.build_scene();
    double first = 4000.0, last = 0.0;
    for (const PlacedItem& item : collect_items(row.root))
        if (const auto* text = std::get_if<TextItem>(item.item); text && text->text.starts_with("n")) {
            first = std::min(first, text->pos.x);
            last = std::max(last, text->pos.x);
        }
    CHECK(first < 600.0);
    CHECK(last > 3400.0);
}

TEST_CASE("bounds: names in a crowd take no longer than the same work elsewhere") {
    // To compare two names with connectors takes many times as long as to see
    // that two names are far apart. The work counts what each takes, so that 25
    // points in one corner are not slower than thousands that use the work up.
    const auto quadrant = [](int count, double middle_x, double middle_y, double spread, int radius,
                             const std::string& settings, const auto& name) {
        std::string out = "---\nconfig:\n  quadrantChart: {" + settings + "}\n---\nquadrantChart\n";
        for (int i = 0; i < count; ++i)
            out += name(i) + ": [" +
                   std::to_string(middle_x + spread * ((i * 377 % 1000) / 1000.0 - 0.5)) + ", " +
                   std::to_string(middle_y + spread * ((i * 613 % 997) / 997.0 - 0.5)) +
                   "] radius: " + std::to_string(radius) + "\n";
        return out;
    };
    const std::string spread_out = quadrant(3000, 0.5, 0.5, 1.0, 5, "chartWidth: 560",
                                            [](int i) { return numbered("p", i); });
    std::vector<std::string> crowds;
    for (const int every : {2, 3})
        crowds.push_back(quadrant(25, 0.9, 0.05, 0.01, 10, "chartWidth: 300, chartHeight: 1000",
                                  [every](int i) {
                                      const int more = i % every == every - 1 ? 19 + i % 9 : 0;
                                      return std::string(static_cast<std::size_t>(1 + more), 'W') +
                                             std::to_string(i);
                                  }));
    // The best of some tries: a processor has faster and slower cores.
    const auto least = [](const std::string& source) {
        double out = kSeconds;
        for (int turn = 0; turn < 3; ++turn)
            out = std::min(out, work_of([&] { (void)cdiagram::render(source, {}); }).seconds);
        return out;
    };
    const double usual = least(spread_out);
    for (const std::string& crowd : crowds) CHECK(least(crowd) < 3.0 * usual);
}
