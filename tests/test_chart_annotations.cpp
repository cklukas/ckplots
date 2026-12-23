// ckplots cplot — labels on marks, and annotations on a part of the data
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A label belongs to its mark: it stands beside the mark and is not crossed by
// it. An annotation belongs to a place on the axes: where an explicit range()
// leaves that place out, the annotation is left out too.
#include <cplot/color.hpp>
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
using chart_test::text_box;
using chart_test::texts;

namespace {

constexpr Color kFill{0x12, 0x34, 0x56, 1.0};
constexpr Color kMark{0xCC, 0x00, 0x66, 1.0};

using Names = std::vector<std::string>;
using Values = std::vector<double>;

Scene draw(const std::function<void(Axes&)>& build) {
    Figure figure;
    figure.size(480, 360);
    build(figure.axes());
    return figure.build_scene();
}

bool overlap(const RectF& a, const RectF& b) {
    return std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x) > 0.01 &&
           std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y) > 0.01;
}

RectF plot_area(const Scene& scene) {
    const std::vector<RectF> found = filled(scene, Theme{}.plot_background);
    REQUIRE(!found.empty());
    return found.front();
}

/// The boxes of all lines drawn in `color`.
std::vector<RectF> lines_of(const Scene& scene, Color color) {
    std::vector<RectF> out;
    for (const LineItem& line : items<LineItem>(scene))
        if (line.style.stroke && *line.style.stroke == color)
            out.push_back({std::min(line.a.x, line.b.x), std::min(line.a.y, line.b.y),
                           std::abs(line.b.x - line.a.x), std::abs(line.b.y - line.a.y)});
    return out;
}

} // namespace

TEST_CASE("the value label of a bar stands beyond the bar and its whisker") {
    for (const bool horizontal : {false, true}) {
        const Scene scene = draw([&](Axes& axes) {
            const Names names{"a", "b", "c"};
            const Values values{21.0, -13.0, 44.0};
            auto& bars = horizontal ? axes.barh(names, values) : axes.bar(names, values);
            bars.color(kFill).value_error(Values{4.0, 5.0, 6.0}).error_color(kMark).value_labels(true);
            (horizontal ? axes.x_axis() : axes.y_axis()).range(-40.0, 80.0);
        });
        const std::vector<RectF> bars = filled(scene, kFill);
        REQUIRE(bars.size() == 3u);
        const std::vector<RectF> whiskers = lines_of(scene, kMark);
        CHECK(whiskers.size() == 9u); // a stem and two caps each
        std::size_t index = 0;
        for (const char* text : {"21", "-13", "44"}) {
            const std::vector<TextItem> found = texts(scene, text);
            REQUIRE(found.size() == 1u);
            const RectF box = text_box(found.front());
            for (const RectF& bar : bars) CHECK(!overlap(box, bar));
            for (const RectF& line : whiskers)
                CHECK(!overlap(box, {line.x - 0.5, line.y - 0.5, line.w + 1.0, line.h + 1.0}));
            // Beyond the end the bar grows to, for a negative value too.
            const RectF& bar = bars[index++];
            const bool negative = text[0] == '-';
            const double label = horizontal ? box.x + box.w / 2.0 : box.y + box.h / 2.0;
            const double low = horizontal ? bar.x : bar.y;
            const double high = low + (horizontal ? bar.w : bar.h);
            CHECK(horizontal != negative ? label > high : label < low);
        }
    }
}

TEST_CASE("the parts of a stack are labelled inside, where the text fits") {
    const Scene scene = draw([](Axes& axes) {
        axes.bar(Names{"a", "b"}, Values{20.0, 31.0}).stacked(true).value_labels(true).color(kFill);
        axes.bar(Names{"a", "b"}, Values{40.0, 0.2}).stacked(true).value_labels(true).color(kMark);
    });
    const std::vector<RectF> lower = filled(scene, kFill), upper = filled(scene, kMark);
    REQUIRE(lower.size() == 2u);
    REQUIRE(upper.size() == 2u);
    const auto on = [&](const char* text, const RectF& bar) {
        const std::vector<TextItem> found = texts(scene, text);
        for (const TextItem& label : found)
            if (std::abs(label.pos.x - (bar.x + bar.w / 2.0)) < 0.01 &&
                std::abs(label.pos.y - (bar.y + bar.h / 2.0)) < 0.01)
                return true;
        return false;
    };
    CHECK(on("20", lower[0]));
    CHECK(on("31", lower[1]));
    CHECK(on("40", upper[0]));
    CHECK(!on("0.2", upper[1])); // a sliver carries no text
}

TEST_CASE("a bubble carries its label, or has it beside when it is too small") {
    const Scene scene = draw([](Axes& axes) {
        axes.bubble(Values{1.0, 5.0, 9.0}, Values{9.0, 5.0, 1.0}, Values{100.0, 40.0, 1.0})
            .color(kFill)
            .point_labels({"Ash", "a very long name", "Elm"});
    });
    const std::vector<CircleItem> bubbles = items<CircleItem>(scene);
    REQUIRE(bubbles.size() == 3u);
    const auto bubble_near = [&](double x) {
        return *std::min_element(bubbles.begin(), bubbles.end(), [&](const auto& a, const auto& b) {
            return std::abs(a.center.x - x) < std::abs(b.center.x - x);
        });
    };
    // The large one at the edge of the plot: its label is drawn after it.
    REQUIRE(texts(scene, "Ash").size() == 1u);
    const RectF ash = text_box(texts(scene, "Ash").front());
    const CircleItem large = bubble_near(ash.x + ash.w / 2.0);
    CHECK(std::abs(ash.x + ash.w / 2.0 - large.center.x) < 0.01);
    std::size_t at_bubble = 0, at_text = 0, position = 0;
    for (const PlacedItem& placed : collect_items(scene.root)) {
        ++position;
        if (const auto* disc = std::get_if<CircleItem>(placed.item))
            if (std::abs(disc->center.x - large.center.x) < 0.01) at_bubble = position;
        if (const auto* text = std::get_if<TextItem>(placed.item))
            if (text->text == "Ash") at_text = position;
    }
    CHECK(at_text > at_bubble);
    // The others are too small for their names, which touch no bubble.
    for (const char* name : {"a very long name", "Elm"}) {
        REQUIRE(texts(scene, name).size() == 1u);
        const RectF box = text_box(texts(scene, name).front());
        for (const CircleItem& bubble : bubbles)
            CHECK(!overlap(box, {bubble.center.x - bubble.radius, bubble.center.y - bubble.radius,
                                 2.0 * bubble.radius, 2.0 * bubble.radius}));
    }
}

TEST_CASE("annotations outside the shown range are left out") {
    const auto build = [](Axes& axes) {
        axes.line(Values{0.0, 100.0}, Values{0.0, 100.0}).color(kFill);
        axes.hline(50.0, "low line").hline(500.0, "high line");
        axes.vline(50.0, "near line").vline(-500.0, "far line");
        axes.text(50.0, 50.0, "in").text(50.0, 900.0, "above").text(-900.0, 50.0, "beside");
        axes.callout(60.0, 60.0, "called").callout(600.0, 60.0, "not called");
        axes.arrow(-1000.0, 40.0, 40.0, 40.0, "from afar");
        axes.arrow(40.0, 40.0, 4000.0, 40.0, "to nowhere");
        axes.span_x(80.0, 9000.0, "late").span_y(-9000.0, 10.0, "poor").span_x(300.0, 400.0, "later");
        axes.x_axis().range(0.0, 100.0);
        axes.y_axis().range(0.0, 100.0);
    };
    const Scene scene = draw(build);
    const RectF plot = plot_area(scene);
    for (const char* text : {"low line", "near line", "in", "called", "from afar", "late", "poor"})
        CHECK(texts(scene, text).size() == 1u);
    for (const char* text : {"high line", "far line", "above", "beside", "not called", "to nowhere", "later"})
        CHECK(texts(scene, text).empty());
    const auto inside = [&](const RectF& box) {
        return box.x >= plot.x - 0.01 && box.y >= plot.y - 0.01 &&
               box.x + box.w <= plot.x + plot.w + 0.01 && box.y + box.h <= plot.y + plot.h + 0.01;
    };
    const std::vector<RectF> lines = lines_of(scene, Theme{}.muted_text_color);
    CHECK(lines.size() == 4u); // two reference lines, an arrow, a callout's leader
    for (const RectF& line : lines) CHECK(inside(line));
    // Every translucent band is cut to the plot; the one outside is not drawn.
    int bands = 0;
    for (const RectItem& item : items<RectItem>(scene))
        if (item.style.fill && item.style.fill->a > 0.0 && item.style.fill->a < 0.2) {
            ++bands;
            CHECK(inside(item.rect));
        }
    CHECK(bands == 2);

    // The label of a point that is not shown is not shown either.
    const Scene labelled = draw([](Axes& axes) {
        axes.scatter({1.0, 2.0, 30.0}, {1.0, 2.0, 1.5}).point_labels({"one", "two", "thirty"});
        axes.x_axis().range(0.0, 3.0);
    });
    CHECK(texts(labelled, "one").size() == 1u);
    CHECK(texts(labelled, "two").size() == 1u);
    CHECK(texts(labelled, "thirty").empty());
}

TEST_CASE("the automatic legend of a pie stands beside it") {
    const Scene scene = draw([](Axes& axes) {
        axes.pie(Names{"first", "second", "third"}, Values{3.0, 4.0, 5.0});
    });
    const RectF plot = plot_area(scene);
    for (const char* name : {"first", "second", "third"}) {
        REQUIRE(!texts(scene, name).empty());
        CHECK(!overlap(text_box(texts(scene, name).back()), plot));
    }
}

TEST_CASE("notes at the edge of the picture stay inside it") {
    const Scene scene = draw([](Axes& axes) {
        axes.line(Values{0.0, 1.0}, Values{0.0, 1.0});
        axes.callout(1.0, 1.0, "the highest value");   // up and to the right by default
        axes.callout(0.0, 0.0, "the lowest value", -28.0, 28.0);
        axes.text(1.0, 0.5, "a remark at the right end");
        axes.arrow(0.0, 0.5, 0.4, 0.5, "an arrow that starts at the edge");
        axes.x_axis().range(0.0, 1.0);
        axes.y_axis().range(0.0, 1.0);
    });
    CHECK(chart_test::text_outside(scene).empty());
    for (const char* text : {"the highest value", "the lowest value", "a remark at the right end",
                             "an arrow that starts at the edge"})
        CHECK(texts(scene, text).size() == 1u);
    // The leader still joins the label to its point.
    const RectF plot = plot_area(scene);
    const TextItem label = texts(scene, "the highest value").front();
    CHECK(label.halign == HAlign::Right);
    CHECK(label.pos.x < plot.x + plot.w);
}

TEST_CASE("a label over the bar of another series can be read") {
    for (const Theme& theme : {Theme::print(), Theme::dark()})
        for (const Color bar : {Color::rgb(0x101820), Color::rgb(0xF2D24B), Color::rgb(0x7A7A7A)}) {
            Figure figure;
            figure.size(480, 360).theme(theme);
            Axes& axes = figure.axes();
            axes.bar(Names{"a"}, Values{100.0}).color(bar);
            axes.scatter({0.5}, {40.0}).point_labels(Names{"point"});
            axes.text(0.5, 70.0, "note");
            const Scene scene = figure.build_scene();
            for (const char* text : {"point", "note"}) {
                REQUIRE(texts(scene, text).size() == 1u);
                CHECK(contrast_ratio(texts(scene, text).front().color, bar) >= kReadableContrast);
            }
        }
}

TEST_CASE("the whisker of a bar shows over the bar") {
    Figure figure;
    figure.axes().bar(Names{"a", "b"}, Values{3.0, 4.0}).value_error(Values{1.0, 1.0});
    const Color bar = figure.current_theme().series_color(0);
    int whiskers = 0;
    for (const LineItem& line : items<LineItem>(figure.build_scene())) {
        CHECK(!(line.style.stroke && *line.style.stroke == bar));
        whiskers += line.style.stroke && *line.style.stroke == figure.current_theme().text_color;
    }
    CHECK(whiskers >= 6);
}

TEST_CASE("ticks at given places stand on the axis or not at all") {
    const Scene scene = draw([](Axes& axes) {
        axes.line(Values{0.0, 10.0}, Values{0.0, 10.0});
        axes.x_axis().range(0.0, 10.0).ticks({0.0, 5.0, 10.0, 77.0});
        axes.y_axis().range(10.0, 0.0).ticks({-33.0, 5.0});
    });
    CHECK(texts(scene, "10").size() == 1u);
    CHECK(texts(scene, "5").size() == 2u);
    CHECK(texts(scene, "77").empty());
    CHECK(texts(scene, "-33").empty());
}
