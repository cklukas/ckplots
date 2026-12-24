// ckplots cplot — legends: an entry without room is reported
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A legend takes a part of the picture and no more. Its last line says how many
// entries it leaves out; which ones they are is in Scene::unplaced_labels and
// in the description, as for every other name without room.
#include <algorithm>
#include <functional>
#include <string>
#include <vector>

#include <cplot/figure.hpp>
#include <cplot/text.hpp>
#include <cworks/microtest.hpp>

#include "chart_probe.hpp"
#include "scene_probe.hpp"

using namespace cplot;
using namespace chart_test;

namespace {

constexpr int kEntries = 60;

std::string name_of(int i) { return "entry number " + std::to_string(i); }

struct Case {
    std::string name;
    std::function<void(Figure&)> draw;
};

std::vector<Case> cases() {
    const std::vector<std::string> spokes{"a", "b", "c"};
    std::vector<std::string> names;
    std::vector<double> shares;
    for (int i = 0; i < kEntries; ++i) {
        names.push_back(name_of(i));
        shares.push_back(1.0);
    }
    return {
        {"lines", [](Figure& f) {
             for (int i = 0; i < kEntries; ++i) f.axes().line({0, 1}, {0, 1.0 + i}).label(name_of(i));
         }},
        {"radar", [=](Figure& f) {
             for (int i = 0; i < kEntries; ++i)
                 f.axes().radar(spokes, {1.0, 2.0, 3.0 + i}).label(name_of(i));
         }},
        {"polar", [](Figure& f) {
             for (int i = 0; i < kEntries; ++i)
                 f.axes()
                     .polar(std::vector<double>{0.0, 1.0, 2.0}, std::vector<double>{1.0, 2.0, 3.0 + i})
                     .label(name_of(i));
         }},
        {"pie", [=](Figure& f) { f.axes().pie(names, shares); }},
    };
}

} // namespace

TEST_CASE("legend: the entries it has no room for are reported, each once") {
    for (const LegendPosition position : {LegendPosition::Right, LegendPosition::Bottom})
        for (const Case& chart : cases()) {
            Figure figure;
            figure.size(480, 320);
            chart.draw(figure);
            figure.axes().legend(position);
            const Scene scene = figure.build_scene();
            std::string wrong;
            for (int i = 0; i < kEntries; ++i) {
                const auto reported = std::count(scene.unplaced_labels.begin(),
                                                 scene.unplaced_labels.end(), name_of(i));
                if (static_cast<long>(texts(scene, name_of(i)).size()) + reported != 1)
                    wrong += chart.name + ": " + name_of(i) + "\n";
            }
            CHECK_EQ(wrong, "");
            CHECK(!scene.unplaced_labels.empty());
            CHECK(scene.meta_description.find("No room for these labels") != std::string::npos);
        }
}

TEST_CASE("legend: one with room for all reports nothing") {
    Figure figure;
    figure.axes().line({0, 1}, {0, 1}).label("one");
    figure.axes().line({0, 1}, {1, 2}).label("two");
    figure.axes().legend(LegendPosition::Right);
    CHECK(figure.build_scene().unplaced_labels.empty());
}

TEST_CASE("legend: an entry cut short is reported in full") {
    const std::string name(300, 'w');
    for (const LegendPosition position : {LegendPosition::TopLeft, LegendPosition::Right}) {
        Figure figure;
        figure.size(300, 300).axes().line({0, 1}, {0, 1}).label(name);
        figure.axes().legend(position);
        CHECK(figure.build_scene().unplaced_labels == std::vector<std::string>{name});
    }
}

TEST_CASE("legend: inside the plot a label wraps only past half of the panel") {
    const auto lines_of = [](double width) {
        Figure figure;
        figure.size(width, 300).axes().line({0, 1}, {0, 1}).label("twelve words");
        figure.axes().legend(LegendPosition::TopLeft);
        return texts(figure.build_scene(), "twelve words").size();
    };
    const double label = default_text_measurer().measure("twelve words", Theme{}.legend_font()).width;
    constexpr double kSwatchAndPadding = 60.0;
    CHECK_EQ(lines_of(2.0 * (label + kSwatchAndPadding)), 1u);
    CHECK_EQ(lines_of(2.0 * label), 0u);
}

TEST_CASE("legend: a diagram says which curves its legend leaves out") {
    std::string source = "radar-beta\naxis a, b, c\n";
    for (int i = 0; i < 3 * kEntries; ++i)
        source += "curve c" + std::to_string(i) + "[\"" + name_of(i) + "\"]{1, 2, " +
                  std::to_string(3 + i) + "}\n";
    const probe::Drawing picture = probe::drawn(source);
    CHECK(picture.reports("no room for"));
    CHECK(picture.reports("and "));
}
