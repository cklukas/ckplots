// ckplots tests — one short recipe for every kind of chart, over any values
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Shared by the test that feeds every chart unusual numbers and by the fuzzer
// that feeds it random ones.
#pragma once

#include <cplot/error.hpp>
#include <cplot/figure.hpp>
#include <cplot/structured_charts.hpp>

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace chart_test {

using namespace cplot;
using Values = std::vector<double>;
using Names = std::vector<std::string>;

inline Values counting(std::size_t n) {
    Values out;
    for (std::size_t i = 0; i < n; ++i) out.push_back(static_cast<double>(i + 1));
    return out;
}

inline Names named(std::size_t n) {
    Names out;
    for (std::size_t i = 0; i < n; ++i) out.push_back("k" + std::to_string(i));
    return out;
}

using Build = std::function<void(Figure&, const Values&)>;
struct Kind {
    std::string name;
    Build build;
};

inline std::vector<Kind> kinds() {
    std::vector<Kind> out;
    const auto add = [&](const char* name, Build build) { out.push_back({name, std::move(build)}); };
    add("line", [](Figure& f, const Values& v) {
        f.axes().line(counting(v.size()), v).marker(Marker::Circle).point_labels(true);
    });
    add("line along y", [](Figure& f, const Values& v) { f.axes().line(v, counting(v.size())); });
    add("line trend", [](Figure& f, const Values& v) {
        f.axes().line(counting(v.size()), v).trendline(FitKind::Linear);
    });
    add("line of names", [](Figure& f, const Values& v) { f.axes().line(named(v.size()), v); });
    add("scatter", [](Figure& f, const Values& v) {
        f.axes().scatter(v, v).marker(Marker::Cross).trendline(FitKind::Polynomial);
    });
    add("scatter errors", [](Figure& f, const Values& v) {
        f.axes().scatter(counting(v.size()), v).y_error(ErrorData::std_dev(1.0));
    });
    add("bubble", [](Figure& f, const Values& v) { f.axes().bubble(counting(v.size()), v, v); });
    add("bar", [](Figure& f, const Values& v) {
        f.axes().bar(named(v.size()), v).value_labels(true).value_error(ErrorData::percentage(10.0));
    });
    add("barh", [](Figure& f, const Values& v) { f.axes().barh(named(v.size()), v).value_labels(true); });
    add("bar stacked", [](Figure& f, const Values& v) {
        f.axes().bar(named(v.size()), v).stacked(true);
        f.axes().bar(named(v.size()), v).stacked(true);
    });
    add("bar shares", [](Figure& f, const Values& v) {
        f.axes().bar(named(v.size()), v).percent_stacked(true);
        f.axes().bar(named(v.size()), v).percent_stacked(true);
    });
    add("range bar", [](Figure& f, const Values& v) {
        f.axes().range_bar(named(v.size()), Values(v.size(), 0.0), v).bar_labels(named(v.size()));
    });
    add("xbar", [](Figure& f, const Values& v) { f.axes().xbar(counting(v.size()), v); });
    add("xbar at values", [](Figure& f, const Values& v) { f.axes().xbar(v, counting(v.size())); });
    add("gantt", [](Figure& f, const Values& v) {
        f.axes().gantt(named(v.size()), Values(v.size(), 0.0), v);
    });
    add("lollipop", [](Figure& f, const Values& v) { f.axes().lollipop(named(v.size()), v); });
    add("dumbbell", [](Figure& f, const Values& v) {
        f.axes().dumbbell(named(v.size()), v, counting(v.size()));
    });
    add("pyramid", [](Figure& f, const Values& v) {
        f.axes().population_pyramid(named(v.size()), v, v).value_labels(true);
    });
    add("funnel", [](Figure& f, const Values& v) { f.axes().funnel(named(v.size()), v); });
    add("area", [](Figure& f, const Values& v) { f.axes().area(counting(v.size()), v); });
    add("area stacked", [](Figure& f, const Values& v) {
        f.axes().area(counting(v.size()), v).stacked(true);
        f.axes().area(counting(v.size()), v).stacked(true);
    });
    add("histogram", [](Figure& f, const Values& v) { f.axes().histogram(v); });
    add("histogram of 7", [](Figure& f, const Values& v) { f.axes().histogram(v, 7); });
    add("step", [](Figure& f, const Values& v) { f.axes().step(counting(v.size()), v); });
    add("boxplot", [](Figure& f, const Values& v) { f.axes().boxplot({"a"}, {v}); });
    add("density", [](Figure& f, const Values& v) { f.axes().density(v); });
    add("violin", [](Figure& f, const Values& v) { f.axes().violin({"a"}, {v}); });
    add("ecdf", [](Figure& f, const Values& v) { f.axes().ecdf(v); });
    add("strip", [](Figure& f, const Values& v) { f.axes().strip(Names(v.size(), "a"), v); });
    add("polar", [](Figure& f, const Values& v) { f.axes().polar(v, v); });
    add("contour", [](Figure& f, const Values& v) {
        Values grid;
        for (std::size_t i = 0; i < 3 * v.size(); ++i) grid.push_back(v[(i * 7) % v.size()]);
        f.axes().contour(counting(v.size()), counting(3), grid, 3, v.size());
    });
    add("spectrogram", [](Figure& f, const Values& v) {
        f.axes().spectrogram(counting(v.size()), Values{1.0}, v, 1, v.size()).colorbar(true);
    });
    add("spectrogram at values", [](Figure& f, const Values& v) {
        f.axes().spectrogram(v, Values{1.0}, v, 1, v.size());
    });
    add("colour grid", [](Figure& f, const Values& v) {
        f.axes().color_grid(v, Values{1.0}, std::vector<Color>(v.size(), colors::black), 1, v.size());
    });
    add("quiver", [](Figure& f, const Values& v) {
        f.axes().quiver(counting(v.size()), counting(v.size()), v, v);
    });
    add("quiver at values", [](Figure& f, const Values& v) {
        f.axes().quiver(v, v, counting(v.size()), v);
    });
    add("hexbin", [](Figure& f, const Values& v) { f.axes().hexbin(v, v, 8); });
    add("qqplot", [](Figure& f, const Values& v) { f.axes().qqplot(v); });
    add("wind rose", [](Figure& f, const Values& v) { f.axes().wind_rose(v, Values(v.size(), 1.0)); });
    add("wind rose weights", [](Figure& f, const Values& v) {
        f.axes().wind_rose(counting(v.size()), v);
    });
    add("heatmap", [](Figure& f, const Values& v) {
        f.axes().heatmap(named(v.size()), {"r"}, v, 1, v.size()).cell_labels(true).colorbar(true);
    });
    add("pie", [](Figure& f, const Values& v) {
        f.axes().pie(named(v.size()), v).slice_labels(PieLabelMode::Percent);
    });
    add("ohlc", [](Figure& f, const Values& v) {
        f.axes().candlestick(counting(v.size()), v, v, v, v);
    });
    add("radar", [](Figure& f, const Values& v) { f.axes().radar(named(v.size()), v); });
    add("waterfall", [](Figure& f, const Values& v) {
        f.axes().waterfall(named(v.size()), v).value_labels(true);
    });
    add("pareto", [](Figure& f, const Values& v) { f.axes().pareto(named(v.size()), v); });
    add("control chart", [](Figure& f, const Values& v) {
        f.axes().control_chart(counting(v.size()), v);
    });
    add("annotations", [](Figure& f, const Values& v) {
        f.axes().line({0.0, 1.0}, {0.0, 1.0});
        for (const double at : v) {
            f.axes().hline(at, "h").vline(at, "v").text(at, at, "t").callout(at, at, "c");
            f.axes().arrow(0.0, 0.0, at, at, "a").span_x(0.0, at, "s").hit_point(at, at, 1);
        }
    });
    add("sankey", [](Figure& f, const Values& v) {
        SankeyChart c;
        c.node("s", "source");
        for (std::size_t i = 0; i < v.size(); ++i)
            c.node(named(v.size())[i], "sink").link("s", named(v.size())[i], v[i]);
        f.sankey(c);
    });
    add("treemap", [](Figure& f, const Values& v) {
        TreemapChart c;
        c.colorbar = true;
        for (std::size_t i = 0; i < v.size(); ++i)
            c.roots.push_back({named(v.size())[i], "leaf", v[i], v[i], {}, 0});
        f.treemap(c);
    });
    add("quadrant", [](Figure& f, const Values& v) {
        QuadrantChart c;
        for (std::size_t i = 0; i < v.size(); ++i) c.point(named(v.size())[i], "p", v[i], 0.5);
        f.quadrant(c);
    });
    add("calendar", [](Figure& f, const Values& v) {
        CalendarChart c;
        c.colorbar = true;
        for (std::size_t i = 0; i < v.size(); ++i) c.day(20000 + static_cast<std::int64_t>(i), v[i]);
        f.calendar(c);
    });
    add("gauge", [](Figure& f, const Values& v) {
        GaugeChart c;
        for (const double x : v) c.gauge("g", x);
        f.gauge(c);
    });
    add("table heatmap", [](Figure& f, const Values& v) {
        TableHeatmapChart c;
        c.columns = named(v.size());
        c.rows.push_back({});
        for (const double x : v) c.rows.back().cells.push_back(TableHeatmapCell::measured(x));
        f.size(3000, 3000);
        f.table_heatmap(c);
    });
    return out;
}

/// The kind of the first mark whose place or size is no finite number; empty
/// when there is none. An SVG file does not show it: the writer puts 0 there,
/// and the mark in the corner of the picture.
inline std::string lost_mark(const Scene& scene) {
    const auto sound = [](std::initializer_list<double> numbers) {
        for (const double v : numbers)
            if (!std::isfinite(v)) return false;
        return true;
    };
    const auto at = [&](const Point& p) { return sound({p.x, p.y}); };
    const auto box = [&](const RectF& r) { return sound({r.x, r.y, r.w, r.h}); };
    for (const PlacedItem& placed : collect_items(scene.root)) {
        const std::string bad = std::visit([&](const auto& mark) -> std::string {
            using T = std::decay_t<decltype(mark)>;
            if constexpr (std::is_same_v<T, LineItem>) {
                return at(mark.a) && at(mark.b) ? "" : "line";
            } else if constexpr (std::is_same_v<T, PolylineItem> || std::is_same_v<T, PolygonItem>) {
                for (const Point& p : mark.points)
                    if (!at(p)) return "outline";
                return "";
            } else if constexpr (std::is_same_v<T, RectItem>) {
                return box(mark.rect) ? "" : "box";
            } else if constexpr (std::is_same_v<T, CircleItem>) {
                return at(mark.center) && sound({mark.radius}) ? "" : "circle";
            } else if constexpr (std::is_same_v<T, PathItem>) {
                for (const SubPath& run : mark.subpaths) {
                    if (!at(run.start)) return "path";
                    for (const PathSegment& step : run.segments)
                        if (!at(step.to) || !at(step.c1) || !at(step.c2)) return "path";
                }
                return "";
            } else if constexpr (std::is_same_v<T, TextItem>) {
                return at(mark.pos) && sound({mark.font.size}) ? "" : "text '" + mark.text + "'";
            } else if constexpr (std::is_same_v<T, SectorItem>) {
                return at(mark.center) && sound({mark.radius_inner, mark.radius_outer,
                                                 mark.start_angle, mark.end_angle})
                           ? "" : "sector";
            } else {
                return box(mark.dest) ? "" : "image";
            }
        }, *placed.item);
        if (!bad.empty()) return bad;
    }
    for (const HitRegion& region : collect_hit_regions(scene))
        if (!box(region.bbox)) return "hit region";
    return {};
}

/// The first number of the drawing that is not finite or not within reach,
/// as text; empty when there is none.
inline std::string unreadable_number(const std::string& svg) {
    // Text content may hold anything ("inf" is a value too), so only markup
    // is looked at.
    std::string number, markup;
    bool in_tag = false, in_value = false, is_name = false;
    for (const char c : svg) {
        if (!in_tag) {
            in_tag = c == '<';
            continue;
        }
        markup += c;
        if (c == '"') {
            in_value = !in_value;
            // Names of elements hold a checksum, which is no coordinate.
            const std::string attribute = markup.substr(markup.find_last_of(' ') + 1);
            if (in_value) is_name = attribute == "id=\"" || attribute.starts_with("aria-");
        }
        if (c == '>' && !in_value) in_tag = false;
        const bool part = in_value && !is_name && (std::isdigit(static_cast<unsigned char>(c)) || c == '.');
        if (part) {
            number += c;
            continue;
        }
        if (number.size() > 1 && std::strtod(number.c_str(), nullptr) > 4e6) return number;
        number.clear();
    }
    for (const char* bad : {"nan", "\"inf", "-inf", " inf", ",inf"})
        if (markup.find(bad) != std::string::npos) return bad;
    return {};
}

} // namespace chart_test
