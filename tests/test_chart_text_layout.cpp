// ckplots cplot — titles, labels, legends and end marks stay in the picture
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cdiagram/render.hpp>
#include <cplot/figure.hpp>
#include <cplot/structured_charts.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "cworks/microtest.hpp"
#include "chart_probe.hpp"

using namespace cplot;
using chart_test::filled;
using chart_test::items;
using chart_test::text_box;
using chart_test::text_outside;

namespace {

const std::string kLong =
    "A title that says a great deal about the measurements, where they come from, and the "
    "methods by which they were taken";
const std::string kWord(200, 'w');

using Values = std::vector<double>;

/// The plot area: the rectangle that fills the panel's background.
RectF plot_area(const Scene& scene, const Theme& theme) {
    const std::vector<RectF> found = filled(scene, theme.plot_background);
    REQUIRE(!found.empty());
    return found.front();
}

bool contains(const RectF& outer, const RectF& inner, double slack = 0.01) {
    return inner.x >= outer.x - slack && inner.y >= outer.y - slack &&
           inner.x + inner.w <= outer.x + outer.w + slack &&
           inner.y + inner.h <= outer.y + outer.h + slack;
}

bool overlap(const RectF& a, const RectF& b) {
    return std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x) > 0.5 &&
           std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y) > 0.5;
}

/// The words of all texts drawn in `font_size`, in order.
std::string joined(const Scene& scene, bool bold) {
    std::string out;
    for (const TextItem& item : items<TextItem>(scene))
        if ((item.font.weight == FontWeight::Bold) == bold) out += (out.empty() ? "" : " ") + item.text;
    return out;
}

} // namespace

TEST_CASE("long titles, subtitles and axis labels are wrapped inside the canvas") {
    for (const double width : {260.0, 420.0, 700.0}) {
        Figure figure;
        figure.size(width, 400);
        Axes& axes = figure.axes();
        axes.title(kLong).subtitle(kLong + ", and more besides");
        axes.x_label(kLong).y_label(kLong);
        axes.line({1.0, 2.0, 3.0}, {1.0, 3.0, 2.0});
        const Scene scene = figure.build_scene();
        CHECK(text_outside(scene).empty());
        // No text lies on another one.
        const std::vector<TextItem> all = items<TextItem>(scene);
        for (std::size_t i = 0; i < all.size(); ++i)
            for (std::size_t j = i + 1; j < all.size(); ++j)
                CHECK(!overlap(text_box(all[i]), text_box(all[j])));
        const RectF plot = plot_area(scene, figure.current_theme());
        CHECK(plot.w > width * 0.4);
        CHECK(plot.h > 80.0);
    }
    // With room for it, the whole title is there, in its own size.
    Figure wide;
    wide.size(700, 400).axes().title(kLong).line({1.0, 2.0}, {1.0, 2.0});
    CHECK(joined(wide.build_scene(), true) == kLong);
}

TEST_CASE("a text without a space to break at is cut and marked, not clipped") {
    Figure figure;
    figure.size(300, 300);
    figure.axes().title(kWord).x_label(kWord).y_label(kWord);
    figure.axes().line({1.0, 2.0}, {1.0, 2.0}).label(kWord);
    const Scene scene = figure.build_scene();
    CHECK(text_outside(scene).empty());
    CHECK(chart_test::all_text(scene).find("\xE2\x80\xA6") != std::string::npos); // an ellipsis
}

TEST_CASE("a short title is one line where it always was") {
    Figure figure;
    figure.size(400, 300).axes().title("Short").line({1.0, 2.0}, {1.0, 2.0});
    const Scene scene = figure.build_scene();
    const std::vector<TextItem> title = chart_test::texts(scene, "Short");
    REQUIRE(title.size() == 1u);
    const RectF plot = plot_area(scene, figure.current_theme());
    CHECK(std::abs(title[0].pos.x - (plot.x + plot.w / 2.0)) < 0.01);
    CHECK(title[0].font.size == figure.current_theme().title_font().size);
}

TEST_CASE("structured charts keep their titles and labels on the canvas") {
    std::vector<std::pair<std::string, std::function<void(Figure&)>>> charts;
    charts.push_back({"sankey", [](Figure& f) {
                          SankeyChart c;
                          c.title = kLong;
                          c.node("a", kLong).node("b", kLong).link("a", "b", 3.0);
                          f.sankey(c);
                      }});
    charts.push_back({"treemap", [](Figure& f) {
                          TreemapChart c;
                          c.title = kLong;
                          c.roots.push_back({"a", kLong, 3.0, {}, {}, 0});
                          f.treemap(c);
                      }});
    charts.push_back({"quadrant", [](Figure& f) {
                          QuadrantChart c;
                          c.title = kLong;
                          c.x_axis = {kLong, kLong};
                          c.y_axis = {kLong, kLong};
                          c.quadrants = {kLong, kLong, kLong, kLong};
                          c.point("p", kLong, 0.9, 0.5).point("q", "short", 1.0, 1.0);
                          f.quadrant(c);
                      }});
    charts.push_back({"calendar", [](Figure& f) {
                          CalendarChart c;
                          c.title = kLong;
                          c.day(20000, 1.0);
                          f.calendar(c);
                      }});
    charts.push_back({"gauge", [](Figure& f) {
                          GaugeChart c;
                          c.title = kLong;
                          c.unit = " " + kLong;
                          c.gauge(kLong, 5.0).gauge("second", 1e9);
                          c.maximum = 1e9;
                          f.gauge(c);
                      }});
    charts.push_back({"pie", [](Figure& f) {
                          f.axes().title(kLong).pie({kLong, kLong, "c"}, {3.0, 2.0, 1.0});
                          f.axes().legend(LegendPosition::Labeled);
                      }});
    charts.push_back({"radar", [](Figure& f) {
                          f.axes().title(kLong).radar({"a", "b", "c"}, {3.0, 2.0, 1.0}).label(kLong);
                      }});
    for (const auto& [name, build] : charts) {
        Figure figure;
        figure.size(480, 420);
        build(figure);
        const std::string outside = text_outside(figure.build_scene());
        if (!outside.empty()) std::fprintf(stderr, "%s: '%s'\n", name.c_str(), outside.c_str());
        CHECK(outside.empty());
    }
}

TEST_CASE("the values of bars and cells never lie on each other") {
    const auto written = [](double value) { // with two decimals
        const std::string all = std::to_string(value);
        return all.substr(0, all.find('.') + 3);
    };
    // What is seen of a text: its letters, without the leading.
    const auto ink = [](const TextItem& text) {
        const RectF box = text_box(text);
        const double height = text.font.size * 0.9;
        return RectF{box.x, box.y + (box.h - height) / 2.0, box.w, height};
    };
    const auto separate = [&](const Scene& scene, std::vector<std::string> wanted,
                              const std::vector<std::string>& names) {
        const std::vector<TextItem> all = items<TextItem>(scene);
        for (std::size_t i = 0; i < all.size(); ++i)
            for (std::size_t j = i + 1; j < all.size(); ++j) {
                // Two turned names are parallel lines.
                const bool turned = all[i].rotation != 0.0 && all[j].rotation != 0.0;
                const bool clash =
                    turned ? std::abs(all[i].pos.x - all[j].pos.x) * std::sin(35.0 * 3.14159265 / 180.0) <
                                 all[i].font.size * 0.72
                           : all[i].rotation == all[j].rotation && overlap(ink(all[i]), ink(all[j]));
                if (clash)
                    std::fprintf(stderr, "'%s' lies on '%s'\n", all[i].text.c_str(),
                                 all[j].text.c_str());
                CHECK(!clash);
                if (clash) return;
            }
        // Each value and each name of the axis is in the picture or in the
        // list of those left out.
        wanted.insert(wanted.end(), names.begin(), names.end());
        std::size_t drawn = 0;
        for (const std::string& text : wanted) drawn += !chart_test::texts(scene, text).empty();
        CHECK_EQ(drawn + scene.unplaced_labels.size(), wanted.size());
        CHECK(drawn > 0u);
    };
    for (const std::size_t count : {5u, 24u, 90u}) {
        std::vector<std::string> names, wanted;
        std::vector<double> values;
        for (std::size_t i = 0; i < count; ++i) {
            names.push_back("n" + std::to_string(i));
            values.push_back(1000.25 + static_cast<double>(i * i % 37));
            values.back() += static_cast<double>(i) * 100.0;
            wanted.push_back(written(values.back()));
        }
        for (const bool horizontal : {false, true}) {
            Figure figure;
            figure.size(560, 420);
            figure.axes().bar(names, values).horizontal(horizontal).value_labels(true);
            separate(figure.build_scene(), wanted, names);
        }
        Figure group;
        group.size(560, 420);
        std::vector<double> more = values;
        for (double& v : more) v += 0.5;
        std::vector<std::string> both = wanted;
        for (const double v : more) both.push_back(written(v));
        group.axes().bar(names, values).value_labels(true);
        group.axes().bar(names, more).value_labels(true);
        separate(group.build_scene(), both, names);
    }
    // A cell too narrow for its number even in the smallest size has none.
    for (const std::size_t side : {4u, 14u, 40u}) {
        std::vector<std::string> names;
        std::vector<double> values;
        for (std::size_t i = 0; i < side; ++i) names.push_back(std::to_string(i));
        for (std::size_t i = 0; i < side * side; ++i) values.push_back(1000.5 + static_cast<double>(i));
        Figure figure;
        figure.size(560, 420);
        figure.axes().heatmap(names, names, values, side, side).cell_labels(true);
        const Scene scene = figure.build_scene();
        std::size_t inside = 0, outside = 0;
        for (const TextItem& text : items<TextItem>(scene))
            if (text.text.find(".5") != std::string::npos && text.text.size() >= 6) ++inside;
        for (const std::string& text : scene.unplaced_labels)
            if (text.find(": ") != std::string::npos) ++outside; // "row, column: value"
        CHECK_EQ(inside + outside, side * side);
        if (side == 4) CHECK(scene.unplaced_labels.empty());
        if (side == 40) CHECK_EQ(inside, 0u);
    }
}

TEST_CASE("funnel: names and values stay on the canvas and off each other") {
    for (const std::size_t count : {3u, 12u, 60u}) {
        std::vector<std::string> stages;
        std::vector<double> values;
        for (std::size_t i = 0; i < count; ++i) {
            stages.push_back(i == 1 ? kLong : "stage " + std::to_string(i));
            values.push_back(1000.0 / static_cast<double>(i + 1));
        }
        Figure figure;
        figure.size(420, 320).axes().funnel(stages, values);
        const Scene scene = figure.build_scene();
        CHECK_EQ(text_outside(scene), "");
        const std::vector<TextItem> all = items<TextItem>(scene);
        for (std::size_t i = 0; i < all.size(); ++i)
            for (std::size_t j = i + 1; j < all.size(); ++j)
                CHECK(!overlap(text_box(all[i]), text_box(all[j])));
        for (const TextItem& text : all) CHECK(text_box(text).x >= 0.0);
        if (count < 60) CHECK(!chart_test::texts(scene, "stage 0").empty());
        if (count == 12) CHECK(!chart_test::texts(scene, "stage 11").empty());
    }
}

TEST_CASE("long category names leave room for the plot") {
    for (const bool horizontal : {false, true}) {
        Figure figure;
        figure.size(400, 300);
        if (horizontal)
            figure.axes().barh({kLong, "b"}, Values{1.0, 2.0});
        else
            figure.axes().bar({kLong, "b"}, Values{1.0, 2.0});
        const Scene scene = figure.build_scene();
        CHECK(text_outside(scene).empty());
        const RectF plot = plot_area(scene, figure.current_theme());
        CHECK(plot.w > 180.0);
        CHECK(plot.h > 120.0);
    }
}

TEST_CASE("legends are bounded in width and height wherever they stand") {
    for (const LegendPosition position :
         {LegendPosition::Auto, LegendPosition::TopRight, LegendPosition::BottomLeft,
          LegendPosition::Top, LegendPosition::Bottom, LegendPosition::Left, LegendPosition::Right}) {
        for (const int count : {2, 12, 200}) {
            Figure figure;
            figure.size(500, 320);
            for (int i = 0; i < count; ++i)
                figure.axes().line({1.0, 2.0}, {double(i), double(i + 1)})
                    .label(i == 1 ? kLong : "series " + std::to_string(i));
            figure.axes().legend(position);
            const Scene scene = figure.build_scene();
            CHECK(text_outside(scene).empty());
            const RectF plot = plot_area(scene, figure.current_theme());
            CHECK(plot.w > 150.0);
            CHECK(plot.h > 90.0);
            // What the legend cannot show it says, and the count is right.
            int shown = 0, missing = 0;
            for (const TextItem& item : items<TextItem>(scene)) {
                if (item.text.rfind("series ", 0) == 0) ++shown;
                if (item.text.rfind("+ ", 0) == 0) missing = std::stoi(item.text.substr(2));
            }
            CHECK(shown + 1 + missing == count || shown + missing == count);
            CHECK((missing == 0) == (shown + 1 == count));
        }
    }
    // Short names make narrow columns; the line on the rest is not cut short.
    Figure figure;
    figure.size(500, 320);
    for (int i = 0; i < 200; ++i)
        figure.axes().line({1.0, 2.0}, {double(i), double(i + 1)}).label("s" + std::to_string(i));
    int shown = 0, missing = 0;
    for (const TextItem& item : items<TextItem>(figure.build_scene())) {
        if (item.text.size() > 1 && item.text[0] == 's') ++shown;
        if (item.text.rfind("+ ", 0) == 0) missing = std::stoi(item.text.substr(2));
    }
    CHECK(shown > 5);
    CHECK(shown + missing == 200);
}

TEST_CASE("bars and candles at the ends of a numeric axis are drawn whole") {
    const Color fill = Color::rgb(0x123456);
    Values x, y;
    for (int i = 0; i <= 10; ++i) {
        x.push_back(i);
        y.push_back(i + 1);
    }
    using Prepare = std::function<void(Axes&)>;
    for (const Prepare& prepare : std::vector<Prepare>{
             [](Axes&) {}, [](Axes& a) { a.x_axis().range(0.0, 10.0); },
             [](Axes& a) { a.x_axis().range(10.0, 0.0); }, [](Axes& a) { a.x_axis().reverse(); }}) {
        Figure figure;
        figure.size(420, 300);
        figure.axes().xbar(x, y).color(fill);
        prepare(figure.axes());
        const Scene scene = figure.build_scene();
        const std::vector<RectF> bars = filled(scene, fill);
        REQUIRE(bars.size() == 11u);
        const RectF plot = plot_area(scene, figure.current_theme());
        for (const RectF& bar : bars) {
            CHECK(contains(plot, bar));
            CHECK(std::abs(bar.w - bars[0].w) < 0.01);
        }
        // The ticks still stand under their bars.
        const std::vector<TextItem> ten = chart_test::texts(scene, "10");
        bool under = false;
        for (const TextItem& label : ten)
            under = under || std::abs(label.pos.x - (bars[10].x + bars[10].w / 2.0)) < 0.01;
        CHECK(under);
    }
    // An axis that leaves bars out shows those inside it, and no wider frame.
    Figure cut;
    cut.size(420, 300);
    cut.axes().xbar(x, y).color(fill);
    cut.axes().x_axis().range(2.5, 7.5);
    const Scene scene = cut.build_scene();
    const RectF plot = plot_area(scene, cut.current_theme());
    int whole = 0;
    for (const RectF& bar : filled(scene, fill)) whole += contains(plot, bar);
    CHECK(whole == 5);

    Figure candles;
    candles.size(420, 300);
    const Values open{1, 2, 3}, high{3, 4, 5}, low{0, 1, 2}, close{2, 3, 4}, at{1, 2, 3};
    candles.axes().candlestick(at, open, high, low, close).up_color(fill);
    candles.axes().x_axis().range(1.0, 3.0);
    const Scene drawn = candles.build_scene();
    REQUIRE(filled(drawn, fill).size() == 3u);
    for (const RectF& body : filled(drawn, fill))
        CHECK(contains(plot_area(drawn, candles.current_theme()), body));
}

TEST_CASE("a point on the edge of the plot is drawn whole") {
    // The marks' group is cut to the plot; a symbol that reaches over its edge
    // is drawn outside that group, and one far outside is not drawn there.
    Figure figure;
    figure.size(400, 300);
    figure.axes().scatter({0.0, 5.0, 10.0, 50.0}, {0.0, 5.0, 10.0, 5.0}).hit_id(7);
    figure.axes().x_axis().range(0.0, 10.0);
    figure.axes().y_axis().range(0.0, 10.0);
    const Scene scene = figure.build_scene();
    int cut = 0, whole = 0, hits = 0;
    const std::function<void(const Group&, bool)> walk = [&](const Group& group, bool clipped) {
        for (const HitRegion& hit : group.hit_regions) hits += hit.id == 7u;
        for (const Node& node : group.children) {
            if (node.is_group())
                walk(node.group(), clipped || node.group().clip.has_value());
            else if (std::holds_alternative<CircleItem>(node.item()))
                ++(clipped ? cut : whole);
        }
    };
    walk(scene.root, false);
    CHECK(whole == 2); // the corners
    CHECK(cut == 2);   // the middle one, and the one outside, which the plot hides
    CHECK(hits == 3);
}

TEST_CASE("the numbers of a radar's rings are told apart and do not touch") {
    for (const int rings : {3, 4, 25, 1000}) {
        Figure figure;
        figure.size(420, 420);
        figure.axes().radar({"a", "b", "c", "d"}, {1000001.0, 1000000.5, 1000000.0, 1000001.0})
            .range(1000000.0, 1000001.0).rings(rings);
        std::vector<TextItem> numbers;
        for (const TextItem& item : items<TextItem>(figure.build_scene()))
            if (item.text.starts_with("100000")) numbers.push_back(item);
        CHECK(numbers.size() >= 4u);
        CHECK(numbers.size() <= 26u);
        bool ends = false;
        for (std::size_t i = 0; i < numbers.size(); ++i) {
            ends = ends || numbers[i].text == "1000001";
            for (std::size_t j = 0; j < i; ++j) {
                CHECK(numbers[i].text != numbers[j].text);
                CHECK(std::abs(numbers[i].pos.y - numbers[j].pos.y) >= numbers[i].font.size - 0.01);
            }
        }
        CHECK(ends);
    }
}

TEST_CASE("radar: the outermost ring stands at or beyond the largest value") {
    const auto outermost = [](const std::string& body) {
        const Scene scene = cdiagram::render("radar-beta\n  axis a, b, c, d\n" + body);
        double ring = -1e300;
        for (const TextItem& text : items<TextItem>(scene)) {
            double value = 0.0;
            if (std::sscanf(text.text.c_str(), "%lf", &value) == 1) ring = std::max(ring, value);
        }
        return ring;
    };
    CHECK_EQ(outermost("  curve x{85, 90, 95, 70}\n"), 100.0);
    CHECK_EQ(outermost("  curve x{85, 90, 95, 70}\n  ticks 4\n"), 100.0);
    CHECK(outermost("  curve x{85, 90, 95, 70}\n  min 60\n") >= 95.0);
    CHECK_EQ(outermost("  curve x{85, 90, 95, 70}\n  max 95\n"), 95.0); // the author's
    CHECK_EQ(outermost("  curve x{0.2, 0.31, 0.1, 0.3}\n"), 0.35);
    Figure figure;
    figure.size(420, 420);
    figure.axes().radar({"a", "b", "c"}, {85.0, 95.0, 60.0}).range(0.0, 95.0);
    bool named = false;
    for (const TextItem& text : items<TextItem>(figure.build_scene()))
        named = named || text.text == "95";
    CHECK(named);
}

TEST_CASE("the numbers of a colour bar stay in the picture, however long they are") {
    const double low = -1.13377e-7;
    const double high = 98765.4321;
    const std::vector<std::pair<std::string, std::function<void(Figure&)>>> charts{
        {"heatmap", [&](Figure& f) {
             f.axes().heatmap({"a", "b"}, {"r"}, {low, high}, 1, 2).colorbar(true);
         }},
        {"treemap", [&](Figure& f) {
             TreemapChart c;
             c.roots.push_back({"a", "a", 3.0, low, {}, 0});
             c.roots.push_back({"b", "b", 2.0, high, {}, 0});
             c.colorbar = true;
             f.treemap(c);
         }},
        {"calendar", [&](Figure& f) {
             CalendarChart c;
             c.day(20000, low).day(20001, high);
             c.colorbar = true;
             f.calendar(c);
         }},
    };
    for (const auto& [name, build] : charts) {
        Figure figure;
        figure.size(700, 400);
        build(figure);
        const Scene scene = figure.build_scene();
        CHECK_EQ(name + ": " + text_outside(scene), name + ": ");
        const std::string words = chart_test::all_text(scene);
        CHECK(words.find("98765.4") != std::string::npos);
        CHECK(words.find("1.13377") != std::string::npos);
    }
}
