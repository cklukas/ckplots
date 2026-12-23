// ckplots cplot — text on coloured areas can be read, in every theme
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The check looks at finished pictures: for every text whose middle lies on a
// filled mark, the colours painted at that place are mixed as a viewer would
// mix them, and the text has to stand out from the result by the WCAG ratio of
// 4.5 : 1.
#include <cplot/color.hpp>
#include <cplot/colormap.hpp>
#include <cplot/figure.hpp>
#include <cplot/registry.hpp>
#include <cplot/structured_charts.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "cworks/microtest.hpp"
#include "chart_probe.hpp"

using namespace cplot;

namespace {

bool inside_polygon(const std::vector<Point>& shape, Point p) {
    bool in = false;
    for (std::size_t i = 0, j = shape.size() - 1; i < shape.size(); j = i++)
        if ((shape[i].y > p.y) != (shape[j].y > p.y) &&
            p.x < (shape[j].x - shape[i].x) * (p.y - shape[i].y) / (shape[j].y - shape[i].y) +
                      shape[i].x)
            in = !in;
    return in;
}

/// The fill `item` paints at `p`, if any.
std::optional<Color> paint_at(const SceneItem& item, Point p) {
    if (const auto* rect = std::get_if<RectItem>(&item)) {
        const RectF& r = rect->rect;
        if (rect->style.fill && p.x >= r.x && p.x <= r.x + r.w && p.y >= r.y && p.y <= r.y + r.h)
            return rect->style.fill;
    } else if (const auto* circle = std::get_if<CircleItem>(&item)) {
        if (circle->style.fill &&
            std::hypot(p.x - circle->center.x, p.y - circle->center.y) <= circle->radius)
            return circle->style.fill;
    } else if (const auto* polygon = std::get_if<PolygonItem>(&item)) {
        if (polygon->style.fill && inside_polygon(polygon->points, p)) return polygon->style.fill;
    } else if (const auto* sector = std::get_if<SectorItem>(&item)) {
        const double dx = p.x - sector->center.x, dy = p.y - sector->center.y;
        const double r = std::hypot(dx, dy);
        double angle = std::atan2(dx, -dy) * 180.0 / 3.14159265358979323846;
        while (angle < sector->start_angle) angle += 360.0;
        if (sector->style.fill && r >= sector->radius_inner && r <= sector->radius_outer &&
            angle <= sector->end_angle)
            return sector->style.fill;
    }
    return std::nullopt;
}

struct Finding {
    std::size_t on_marks = 0; ///< texts that stand on a coloured area
    double worst = 21.0;
    std::string text; ///< the one with the worst contrast
};

Finding inspect(const Scene& scene, const Theme& theme) {
    Finding out;
    const std::vector<PlacedItem> drawn = collect_items(scene.root);
    const Color page = composite(scene.background, colors::white);
    for (std::size_t t = 0; t < drawn.size(); ++t) {
        const auto* label = std::get_if<TextItem>(drawn[t].item);
        if (label == nullptr || label->text.empty()) continue;
        const RectF box = chart_test::text_box(*label);
        const Point middle{box.x + box.w / 2.0, box.y + box.h / 2.0};
        Color behind = page;
        bool coloured = false;
        for (std::size_t i = 0; i < t; ++i) {
            const std::optional<Color> paint = paint_at(*drawn[i].item, middle);
            if (!paint || paint->a <= 0.0) continue;
            behind = composite(*paint, behind);
            coloured = !(*paint == theme.background || *paint == theme.plot_background ||
                         *paint == theme.page_background);
        }
        if (!coloured) continue;
        ++out.on_marks;
        const double ratio = contrast_ratio(composite(label->color, behind), behind);
        if (ratio < out.worst) {
            out.worst = ratio;
            out.text = label->text;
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
