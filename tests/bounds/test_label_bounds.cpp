// ckplots cplot — chart bounds: names on points take bounded time and memory
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A place for every name is searched for among many. A few hundred bytes can
// ask for a long search: names on one spot, a value far outside its axis, or a
// distance no plot has. The search counts its comparisons and stops at a fixed
// number; the memory it takes is measured here by counting what is allocated.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <new>
#include <string>
#include <vector>

#include <cplot/error.hpp>
#include <cplot/figure.hpp>
#include <cplot/svg.hpp>
#include <cplot/structured_charts.hpp>
#include <cworks/microtest.hpp>

#include "cdiagram/render.hpp"
#include "label_layout.hpp"

using namespace cplot;

// Every allocation of this program carries its size in front of it.
namespace {

std::atomic<std::size_t> in_use{0};
std::atomic<std::size_t> most_in_use{0};
constexpr std::size_t kHeader = __STDCPP_DEFAULT_NEW_ALIGNMENT__;
static_assert(kHeader >= sizeof(std::size_t));

void* counted(std::size_t size) noexcept {
    auto* block = static_cast<std::byte*>(std::malloc(size + kHeader));
    if (block == nullptr) return nullptr;
    ::new (static_cast<void*>(block)) std::size_t(size);
    const std::size_t now = in_use += size;
    std::size_t most = most_in_use;
    while (now > most && !most_in_use.compare_exchange_weak(most, now)) {}
    return block + kHeader;
}

void release(void* at) noexcept {
    if (at == nullptr) return;
    std::byte* block = static_cast<std::byte*>(at) - kHeader;
    in_use -= *reinterpret_cast<std::size_t*>(block);
    std::free(block);
}

} // namespace

void* operator new(std::size_t size) {
    if (void* at = counted(size)) return at;
    throw std::bad_alloc();
}
void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return counted(size); }
void operator delete(void* at) noexcept { release(at); }
void operator delete(void* at, std::size_t) noexcept { release(at); }
void operator delete(void* at, const std::nothrow_t&) noexcept { release(at); }

namespace {

constexpr double kFastSeconds = 5.0; ///< with a margin for a busy machine
constexpr std::size_t kMostMemory = 150'000'000;

struct Use {
    double seconds = 0.0;
    std::size_t bytes = 0; ///< at the same time, above what was there before
};

Use use_of(const std::function<void()>& work) {
    const std::size_t before = in_use;
    most_in_use = before;
    const auto started = std::chrono::steady_clock::now();
    work();
    return {std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(),
            most_in_use - before};
}

struct Picture {
    Scene scene;
    cworks::Diagnostics notes;
    std::string svg;
};

/// Draw a diagram, and check that this takes no long time and no large memory.
Picture drawn(const std::string& source) {
    Picture out;
    const Use use = use_of([&] {
        cdiagram::RenderOptions options;
        options.diagnostics = &out.notes;
        out.scene = cdiagram::render(source, options);
        out.svg = SvgRenderer().render(out.scene);
    });
    CHECK(use.seconds < kFastSeconds);
    CHECK(use.bytes < kMostMemory);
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
        const Use use = use_of([&] { svg = figure.to_svg(); });
        CHECK(use.seconds < kFastSeconds);
        CHECK(use.bytes < kMostMemory);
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
            const Use use = use_of([&] { found = placed(count, required); });
            CHECK(found.work <= detail::kMostLabelWork);
            CHECK(use.seconds < kFastSeconds);
            CHECK(use.bytes < kMostMemory);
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
