// ckplots — treemaps: what a tile has no room to say is said elsewhere
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The tiles of a treemap get small quickly. A text is set smaller to fit, and
// one that still does not is reported and shown under the pointer, so that no
// name is lost without a word.
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include <cplot/error.hpp>
#include <cplot/figure.hpp>
#include <cplot/structured_charts.hpp>
#include <cplot/svg.hpp>
#include <cworks/microtest.hpp>

#include "chart_probe.hpp"
#include "scene_probe.hpp"

using namespace cplot;
using namespace chart_test;

namespace {

TreemapNode leaf(const std::string& label, double value, const std::string& caption = {}) {
    TreemapNode node;
    node.id = label;
    node.label = label;
    node.value = value;
    node.caption = caption;
    return node;
}

TreemapChart crowded(int count) {
    TreemapChart chart;
    for (int i = 0; i < count; ++i)
        chart.roots.push_back(leaf("tile number " + std::to_string(i), 1.0 + i * i, std::to_string(i)));
    return chart;
}

Scene scene_of(const TreemapChart& chart, double width = 480.0, double height = 360.0) {
    Figure figure;
    figure.size(width, height).treemap(chart);
    return figure.build_scene();
}

std::size_t count_of(const std::vector<std::string>& all, const std::string& one) {
    return static_cast<std::size_t>(std::count(all.begin(), all.end(), one));
}

/// The size a text of the scene is set in; 0 when the scene does not show it.
double size_of(const Scene& scene, const std::string& text) {
    const std::vector<TextItem> found = texts(scene, text);
    return found.empty() ? 0.0 : found.front().font.size;
}

} // namespace

TEST_CASE("treemap: every name is drawn or among those without room") {
    for (const int count : {1, 12, 60, 400}) {
        const TreemapChart chart = crowded(count);
        const Scene scene = scene_of(chart);
        const std::vector<TooltipRegion> tooltips = collect_tooltips(scene);
        for (const TreemapNode& node : chart.roots) {
            const std::string whole = node.label + ": " + node.caption;
            CHECK_EQ(texts(scene, node.label).size() + count_of(scene.unplaced_labels, whole), 1u);
        }
        if (count == 1) CHECK(scene.unplaced_labels.empty());
        if (count >= 60) CHECK(!scene.unplaced_labels.empty());
        CHECK_EQ(scene.meta_description.find("No room") == std::string::npos,
                 scene.unplaced_labels.empty());
        // A tile without a word of its own says it to the pointer.
        for (const RectItem& tile : items<RectItem>(scene)) {
            bool said = false;
            for (const TextItem& text : items<TextItem>(scene))
                said = said || (std::abs(text.pos.x - tile.rect.x - tile.rect.w / 2.0) < 1e-9 &&
                                text.pos.y > tile.rect.y && text.pos.y < tile.rect.y + tile.rect.h);
            const bool hinted = std::any_of(
                tooltips.begin(), tooltips.end(), [&](const TooltipRegion& tooltip) {
                    return tooltip.bbox.x == tile.rect.x && tooltip.bbox.y == tile.rect.y;
                });
            CHECK(said || hinted);
        }
    }
}

TEST_CASE("treemap: the name of a group, and all of a tile too small to draw, are reported") {
    TreemapChart chart;
    TreemapNode narrow;
    narrow.id = "narrow";
    narrow.label = "a group with a name far longer than its width";
    narrow.children = {leaf("x", 1.0), leaf("y", 1.0)};
    TreemapNode dust;
    dust.id = "dust";
    dust.label = "dust";
    dust.children = {leaf("speck", 1e-9), leaf("mote", 1e-9)};
    chart.roots = {leaf("most of it", 30.0), narrow, dust};
    const Scene scene = scene_of(chart);
    CHECK(shows(scene, "most of it"));
    CHECK_EQ(count_of(scene.unplaced_labels, narrow.label), 1u);
    for (const char* name : {"dust", "speck", "mote"}) CHECK_EQ(count_of(scene.unplaced_labels, name), 1u);

    const probe::Drawing picture = probe::drawn(
        "treemap-beta\n\"Large\": 100000\n\"A small one with a long name\": 40\n");
    CHECK(picture.reports("no room for 1 label"));
    CHECK(picture.reports("A small one with a long name: 40"));
}

TEST_CASE("treemap: the pointer reads what a tile leaves out, also in the file") {
    TreemapChart chart;
    chart.roots = {leaf("all of it", 5000.0, "5 & 0"), leaf("a <long> name for a sliver", 60.0, "60")};
    Figure figure;
    figure.size(480, 360).treemap(chart);
    const std::vector<TooltipRegion> tooltips = collect_tooltips(figure.build_scene());
    CHECK_EQ(tooltips.size(), 1u);
    const std::string svg = figure.to_svg();
    CHECK(svg.find("pointer-events=\"all\"><title>a &lt;long&gt; name for a sliver: 60</title></rect>") !=
          std::string::npos);
    CHECK(svg.find("<title>all of it") == std::string::npos);
    CHECK(svg.find("<a ") == std::string::npos);

    // They move with the group they belong to.
    Scene scene;
    Group inner;
    inner.tooltips.push_back({{1.0, 2.0, 10.0, 5.0}, "here"});
    inner.transform = Transform::translate(100.0, 50.0);
    scene.root.add(std::move(inner));
    const std::vector<TooltipRegion> placed = collect_tooltips(scene);
    CHECK_EQ(placed.size(), 1u);
    CHECK_EQ(placed.front().bbox.x, 101.0);
    CHECK_EQ(placed.front().bbox.y, 52.0);
}

TEST_CASE("treemap: a name is as large as its tile allows, whatever the size asked for") {
    const TextMeasurer& measurer = default_text_measurer();
    const auto sized = [&](double asked, const std::string& name, double width, double height) {
        TreemapChart chart;
        chart.margin = 0.0;
        chart.label_size = asked;
        chart.roots = {leaf(name, 1.0)};
        return size_of(scene_of(chart, width, height), name);
    };
    for (const double asked : {14.0, 40.0, 41.5, 1000.0, 1e6})
        for (const double width : {60.0, 90.0, 200.0, 640.0})
            for (const double height : {45.0, 100.0, 400.0}) {
                const std::string name = "Containers";
                const double size = sized(asked, name, width, height);
                const auto fits = [&](double s) {
                    return measurer.measure(name, Font{}.with_size(s)).width <= width - 14.0 &&
                           (height - 4.0) >= s * 1.8;
                };
                CHECK(size <= asked);
                CHECK(size == 0.0 ? !fits(8.0) : fits(size));
                // It goes down in whole points: one more would be too large.
                if (size > 0.0 && size < asked) CHECK(!fits(size + 1.0));
            }
    // A low tile and a low group shrink their texts too.
    TreemapChart low;
    TreemapNode group;
    group.id = group.label = "group";
    group.children = {leaf("one", 1.0), leaf("two", 1.0)};
    low.margin = 0.0;
    low.roots = {group};
    const Scene scene = scene_of(low, 400.0, 44.0);
    CHECK(size_of(scene, "group") >= 8.0);
    CHECK(size_of(scene, "group") < 14.0);
}

TEST_CASE("treemap: gaps, margin, borders and sizes can be set") {
    TreemapChart chart;
    chart.roots = {leaf("left", 1.0, "1"), leaf("right", 1.0, "1")};
    chart.gap = 20.0;
    chart.margin = 30.0;
    chart.border_width = 3.0;
    chart.label_size = 20.0;
    chart.caption_size = 10.0;
    const Scene scene = scene_of(chart, 500.0, 300.0);
    const std::vector<RectItem> tiles = items<RectItem>(scene);
    CHECK_EQ(tiles.size(), 2u);
    CHECK_EQ(tiles[0].rect.x, 40.0);
    CHECK_EQ(tiles[0].rect.y, 40.0);
    CHECK_EQ(tiles[1].rect.x - (tiles[0].rect.x + tiles[0].rect.w), 20.0);
    CHECK_EQ(tiles[0].style.stroke_width, 3.0);
    CHECK_EQ(size_of(scene, "left"), 20.0);
    CHECK_EQ(size_of(scene, "1"), 10.0);

    const auto refused = [](const auto& change) {
        TreemapChart wrong;
        wrong.roots = {leaf("a", 1.0)};
        change(wrong);
        try {
            (void)scene_of(wrong);
        } catch (const Error& error) {
            return std::string(error.what());
        }
        return std::string();
    };
    const double nan = std::nan("");
    CHECK(refused([](TreemapChart& c) { c.gap = -1.0; }).find("gap") != std::string::npos);
    CHECK(refused([&](TreemapChart& c) { c.gap = nan; }).find("gap") != std::string::npos);
    CHECK(refused([](TreemapChart& c) { c.margin = -1.0; }).find("margin") != std::string::npos);
    CHECK(refused([&](TreemapChart& c) { c.border_width = nan; }).find("border") != std::string::npos);
    CHECK(refused([](TreemapChart& c) { c.label_size = 0.0; }).find("labels") != std::string::npos);
    CHECK(refused([](TreemapChart& c) { c.caption_size = 0.0; }).find("captions") != std::string::npos);
}

TEST_CASE("treemap: the settings of Mermaid for its size, its gaps and its texts") {
    const auto with = [](const std::string& settings) {
        return probe::drawn("---\nconfig:\n  treemap: {" + settings +
                            "}\n---\ntreemap-beta\n\"A\": 5\n\"B\": 5\n");
    };
    const probe::Drawing plain = with("showValues: true");
    CHECK_EQ(plain.scene.width, 660.0);
    CHECK_EQ(plain.scene.height, 440.0);

    const probe::Drawing sized = with("width: 900, height: 300");
    CHECK_EQ(sized.report(), "");
    CHECK_EQ(sized.scene.width, 900.0);
    CHECK_EQ(sized.scene.height, 300.0);

    // Ten nodes fit into each side, and the padding lies around them.
    const probe::Drawing nodes = with("nodeWidth: 100, nodeHeight: 40, diagramPadding: 8");
    CHECK_EQ(nodes.report(), "");
    CHECK_EQ(nodes.scene.width, 1016.0);
    CHECK_EQ(nodes.scene.height, 416.0);
    const auto tile = [](const probe::Drawing& picture, std::size_t i) {
        return items<RectItem>(picture.scene).at(i);
    };
    const probe::Drawing roomy = with("diagramPadding: 50");
    CHECK_EQ(tile(roomy, 0).rect.w, tile(plain, 0).rect.w);
    CHECK_EQ(tile(roomy, 0).rect.x - 2.0, 50.0);

    const probe::Drawing apart = with("padding: 16, borderWidth: 2");
    CHECK_EQ(tile(apart, 1).rect.x - tile(apart, 0).rect.x - tile(apart, 0).rect.w, 16.0);
    CHECK_EQ(tile(apart, 0).style.stroke_width, 2.0);

    const probe::Drawing texts = with("labelFontSize: 30, valueFontSize: 24");
    CHECK_EQ(texts.word("A")->font.size, 30.0);
    CHECK_EQ(texts.word("5")->font.size, 24.0);

    CHECK_EQ(with("useMaxWidth: false").report(), "");
    for (const char* wrong : {"nodeWidth: 2", "nodeHeight: -1", "labelFontSize: 0", "valueFontSize: 500",
                              "padding: -4", "diagramPadding: 1e300", "borderWidth: -1", "width: 5"}) {
        const std::string key = std::string(wrong).substr(0, std::string(wrong).find(':'));
        const probe::Drawing picture = with(wrong);
        CHECK(picture.reports(key));
        CHECK_EQ(picture.scene.width, 660.0);
    }
}
