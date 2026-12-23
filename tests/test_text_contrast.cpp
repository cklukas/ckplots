// ckplots cplot — text on coloured areas can be read, in every theme
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The check looks at finished pictures (contrast_probe.hpp): every text whose
// middle lies on a filled mark has to stand out from what is painted there by
// the WCAG ratio of 4.5 : 1.
#include <cplot/color.hpp>
#include <cplot/colormap.hpp>
#include <cplot/figure.hpp>
#include <cplot/registry.hpp>
#include <cplot/structured_charts.hpp>

#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "cworks/microtest.hpp"
#include "contrast_probe.hpp"

using namespace cplot;

namespace {

struct Finding {
    std::size_t on_marks = 0; ///< texts that stand on a coloured area
    double worst = 21.0;
    std::string text; ///< the one with the worst contrast
};

Finding inspect(const Scene& scene, const Theme& theme) {
    Finding out;
    for (const chart_test::ReadText& read :
         chart_test::read_texts(scene, colors::white,
                                {theme.background, theme.plot_background, theme.page_background})) {
        if (!read.on_marks) continue;
        ++out.on_marks;
        if (read.ratio < out.worst) {
            out.worst = read.ratio;
            out.text = read.text;
        }
    }
    return out;
}

using Build = std::function<void(Figure&)>;
struct Chart {
    std::string name;
    std::size_t labels; ///< at least so many texts stand on its marks
    Build build;
};

std::vector<double> ramp(std::size_t n) {
    std::vector<double> out;
    for (std::size_t i = 0; i < n; ++i) out.push_back(static_cast<double>(i + 1));
    return out;
}

std::vector<std::string> names(std::size_t n) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < n; ++i) out.push_back("n" + std::to_string(i));
    return out;
}

std::vector<Chart> charts() {
    std::vector<Chart> out;
    out.push_back({"pie", 10, [](Figure& f) {
                       f.axes().pie(names(12), std::vector<double>(12, 1.0))
                           .slice_labels(PieLabelMode::Percent);
                   }});
    out.push_back({"funnel", 8, [](Figure& f) {
                       std::vector<double> values(10, 50.0);
                       f.axes().funnel(names(10), values);
                   }});
    for (const Colormap map : colormaps()) {
        // (15 of 16: the light end of the greys is the white of the paper.)
        out.push_back({"heatmap " + colormap_name(map), 15, [map](Figure& f) {
                           f.axes().heatmap(names(4), names(4), ramp(16), 4, 4)
                               .colormap(map).cell_labels(true);
                       }});
        out.push_back({"treemap " + colormap_name(map), 10, [map](Figure& f) {
                           TreemapChart chart;
                           chart.color_scale.colormap = map;
                           for (int i = 0; i < 12; ++i)
                               chart.roots.push_back({"n" + std::to_string(i), "n" + std::to_string(i),
                                                      5.0, double(i), {}, 0});
                           f.treemap(chart);
                       }});
        out.push_back({"table heatmap " + colormap_name(map), 11, [map](Figure& f) {
                           TableHeatmapChart chart;
                           chart.color_scale.colormap = map;
                           chart.columns = names(12);
                           chart.rows.push_back({});
                           chart.rows.back().label = "row";
                           for (int i = 0; i < 12; ++i)
                               chart.rows.back().cells.push_back(TableHeatmapCell::measured(i));
                           f.table_heatmap(chart);
                       }});
    }
    out.push_back({"treemap by branch", 8, [](Figure& f) {
                       TreemapChart chart;
                       for (int i = 0; i < 10; ++i)
                           chart.roots.push_back({"n" + std::to_string(i), "n" + std::to_string(i),
                                                  5.0, {}, {}, 0});
                       f.treemap(chart);
                   }});
    out.push_back({"gauge", 3, [](Figure& f) {
                       GaugeChart chart;
                       const Theme& theme = f.current_theme();
                       chart.gauge("load", 40.0).bands = {{0, 40, theme.series_color(1), "low"},
                                                          {40, 70, theme.series_color(2), "mid"},
                                                          {70, 100, theme.series_color(3), "high"}};
                       f.gauge(chart);
                   }});
    out.push_back({"bars full to the top", 1, [](Figure& f) {
                       f.axes().bar({"a", "b"}, {9.9, 10.0}).value_labels(true);
                       f.axes().y_axis().range(0.0, 10.0);
                   }});
    out.push_back({"range bars", 1, [](Figure& f) {
                       f.axes().range_bar({"a", "b"}, std::vector<double>{0.0, 1.0},
                                          std::vector<double>{9.0, 10.0})
                           .bar_labels({"first", "second"});
                   }});
    return out;
}

} // namespace

TEST_CASE("labels on coloured areas reach 4.5 : 1 in every theme and colour map") {
    for (const std::string& name : theme_names()) {
        for (const Chart& chart : charts()) {
            Figure figure;
            figure.size(900, 600).theme(theme_by_name(name));
            chart.build(figure);
            const Finding found = inspect(figure.build_scene(), figure.current_theme());
            if (found.worst < kReadableContrast || found.on_marks < chart.labels)
                std::fprintf(stderr, "%s, %s: %zu labels on marks, worst %.2f : 1 for '%s'\n",
                             name.c_str(), chart.name.c_str(), found.on_marks, found.worst,
                             found.text.c_str());
            CHECK(found.on_marks >= chart.labels);
            CHECK(found.worst >= kReadableContrast);
        }
    }
}

TEST_CASE("contrast follows the WCAG definition") {
    CHECK(relative_luminance(colors::white) == 1.0);
    CHECK(relative_luminance(colors::black) == 0.0);
    CHECK(contrast_ratio(colors::black, colors::white) == 21.0);
    CHECK(contrast_ratio(colors::white, colors::black) == 21.0);
    CHECK(contrast_ratio(colors::white, colors::white) == 1.0);
    // The well-known limit: #767676 is the lightest grey readable on white.
    CHECK(contrast_ratio(Color::rgb(0x767676), colors::white) >= kReadableContrast);
    CHECK(contrast_ratio(Color::rgb(0x777777), colors::white) < kReadableContrast);
}

TEST_CASE("one of black and white is readable on any colour") {
    double worst = 21.0;
    for (int r = 0; r <= 255; r += 15)
        for (int g = 0; g <= 255; g += 15)
            for (int b = 0; b <= 255; b += 15) {
                const Color fill{static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g),
                                 static_cast<std::uint8_t>(b), 1.0};
                for (const Theme& theme : {Theme::print(), Theme::dark()})
                    worst = std::min(worst, contrast_ratio(theme.text_on(fill), fill));
            }
    CHECK(worst >= kReadableContrast);
}

TEST_CASE("a translucent fill is judged by what shows through it") {
    // A faint blue on a dark page is dark, though the blue itself is bright.
    const Theme dark = Theme::dark();
    const Color faint = Color::rgb(0x99CCFF, 0.15);
    CHECK(relative_luminance(dark.text_on(faint)) > 0.5);
    CHECK(relative_luminance(dark.text_on(Color::rgb(0x99CCFF))) < 0.5);
    CHECK(composite(Color::rgb(0xFFFFFF, 0.5), colors::black) == (Color{128, 128, 128, 1.0}));
}
