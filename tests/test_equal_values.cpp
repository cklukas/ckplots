// ckplots — scales over values that are all the same
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Equal values leave no range to divide. A scale is then opened around the
// value by its own size: one unit is nothing beside 1e17, and everything beside
// 1e-9.
#include <cmath>
#include <set>
#include <string>
#include <vector>

#include <cplot/figure.hpp>
#include <cplot/structured_charts.hpp>
#include <cplot/svg.hpp>
#include <cworks/microtest.hpp>

#include "chart_probe.hpp"
#include "scene_probe.hpp"

using namespace cplot;
using namespace chart_test;

namespace {

TableHeatmapChart table_of(const std::vector<double>& values) {
    TableHeatmapChart chart;
    chart.rows.push_back({});
    for (const double value : values) {
        chart.columns.push_back("c" + std::to_string(chart.columns.size()));
        chart.rows.back().cells.push_back(TableHeatmapCell::measured(value));
    }
    chart.show_values = false;
    return chart;
}

struct Drawn {
    Scene scene;
    std::string svg;
    std::vector<std::string> ticks; ///< of the legend
};

Drawn draw(const TableHeatmapChart& chart) {
    Figure figure;
    figure.size(700, 400).table_heatmap(chart);
    Drawn out{figure.build_scene(), figure.to_svg(), {}};
    for (const TextItem& text : items<TextItem>(out.scene))
        if (!text.text.empty() && text.text.find_first_not_of("0123456789.,e+-\u2212") == std::string::npos)
            out.ticks.push_back(text.text);
    return out;
}

} // namespace

TEST_CASE("equal values: the legend of a heat map runs around the value, however large it is") {
    const std::size_t ordinary = draw(table_of({5.0, 5.0})).svg.size();
    for (const double value : {5.0, 0.0, -3.0, 1e-9, 9007199254740993.0, 1e17, -1e25, 1e149}) {
        const Drawn drawn = draw(table_of({value, value}));
        CHECK(drawn.ticks.size() >= 2u);
        CHECK_EQ(std::set<std::string>(drawn.ticks.begin(), drawn.ticks.end()).size(),
                 drawn.ticks.size());
        CHECK(drawn.svg.size() < ordinary * 2);
        // The same colour as in the middle of a range around it.
        const double around = std::max(1.0, std::abs(value));
        const Drawn range = draw(table_of({value, value - around, value + around}));
        const auto first = [](const Drawn& picture) {
            for (const RectItem& cell : items<RectItem>(picture.scene))
                if (cell.style.fill && cell.rect.w > 20.0) return *cell.style.fill;
            return Color{};
        };
        CHECK_EQ(first(drawn).hex(), first(range).hex());
    }
}

TEST_CASE("equal values: a bound that is set stays where it is") {
    for (const double value : {2.0, 1e17}) {
        TableHeatmapChart chart = table_of({value, value});
        chart.color_scale.minimum = value;
        CHECK(draw(chart).ticks.size() >= 2u);
        chart.color_scale.minimum.reset();
        chart.color_scale.maximum = value;
        CHECK(draw(chart).ticks.size() >= 2u);
        // One beyond all values is an end of the scale too.
        chart.color_scale.maximum = value / 2.0;
        CHECK(draw(chart).ticks.size() >= 2u);
    }
}

TEST_CASE("equal values: a radar chart has room above a large minimum") {
    for (const char* value : {"3", "1e17", "9007199254740993"}) {
        const probe::Drawing picture = probe::drawn(
            std::string("radar-beta\naxis a, b, c\ncurve x{") + value + ", " + value + ", " + value +
            "}\nmin " + value + "\n");
        CHECK_EQ(picture.report(), "");
        CHECK(picture.scene.width > 0.0);
    }
}
