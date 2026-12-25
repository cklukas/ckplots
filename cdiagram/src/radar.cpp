// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Radar / spider chart (`radar-beta`) syntax adapter. cplot owns the
// radar model validation, shared radial layout, legends, and scene geometry.

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <cplot/ticks.hpp>
#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "frontmatter.hpp"
#include "chart_adapter.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "label.hpp"
#include "source.hpp"

namespace cdiagram::detail {

namespace {

constexpr std::string_view kType = "radar";
constexpr double kMostRings = 50.0;

[[noreturn]] void fail(const SourceLine& line, const std::string& what) {
    throw Error(cworks::validation_failed(at_line(kType, line.number, what)));
}

/// `text` cut at every `separator` outside quotes, brackets and braces, each
/// part trimmed. An empty part between two separators stays, so that a caller
/// can refuse it.
std::vector<std::string> split_top(const std::string& text, char separator) {
    std::vector<std::string> out;
    int depth = 0;
    bool quoted = false;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || (text[i] == separator && depth == 0 && !quoted)) {
            out.push_back(cworks::trim(text.substr(start, i - start)));
            start = i + 1;
            continue;
        }
        const char c = text[i];
        if (c == '"') quoted = !quoted;
        if (quoted) continue;
        if (c == '[' || c == '{') ++depth;
        if (c == ']' || c == '}') --depth;
    }
    return out;
}

struct Axis {
    std::string id;
    std::string label;
};

struct Curve {
    std::string label;
    std::vector<std::string> entries; ///< a number each, or `axis: number`
    SourceLine line;
    std::vector<double> values; ///< in the order of the axes
};

/// `id` or `id["label"]`. The label is the id where none is given.
Axis read_name(const std::string& text, const SourceLine& line, const RenderOptions& options) {
    const std::size_t open = text.find('[');
    Axis out;
    out.id = cworks::trim(text.substr(0, open));
    std::string label = out.id;
    if (open != std::string::npos) {
        if (!text.ends_with(']')) fail(line, "'" + excerpt(text) + "' is never closed with ']'");
        label = cworks::trim(text.substr(open + 1, text.size() - open - 2));
    }
    if (out.id.empty()) fail(line, "'" + excerpt(text) + "' has no name");
    out.id = unquote(out.id);
    out.label = plain_text(label, {&options, kType, line.number});
    return out;
}

struct Radar {
    std::vector<Axis> axes;
    std::vector<Curve> curves;
    double minimum = 0.0;
    std::optional<double> maximum;
    std::optional<int> rings;
    bool circles = true;
    bool legend = true;
};

/// `curve id["label"]{…}`, one or several separated by commas.
void read_curves(const SourceLine& line, Radar& radar, const RenderOptions& options) {
    for (const std::string& text : split_top(line.text.substr(5), ',')) {
        const std::size_t open = text.find('{');
        if (open == std::string::npos || !text.ends_with('}'))
            fail(line, "expected curve name{value, …}, got '" + excerpt(text) + "'");
        Curve curve;
        curve.label = read_name(cworks::trim(text.substr(0, open)), line, options).label;
        curve.entries = split_top(text.substr(open + 1, text.size() - open - 2), ',');
        curve.line = line;
        radar.curves.push_back(std::move(curve));
    }
}

/// One option: `min`, `max`, `ticks`, `graticule` or `showLegend` with its
/// value.
bool read_option(const std::string& text, const SourceLine& line, Radar& radar,
                 const RenderOptions& options, OncePerDiagram& once) {
    const std::size_t space = text.find_first_of(" \t");
    const std::string key = text.substr(0, space);
    const std::string value = space == std::string::npos ? "" : cworks::trim(text.substr(space));
    const auto refuse_value = [&](const char* expected) {
        diagnose_unsupported(options, kType, line.number, text, expected);
        return true;
    };
    if (key == "min" || key == "max" || key == "ticks" || key == "graticule" || key == "showLegend")
        once(options, kType, line.number, key);
    double number = 0.0;
    const bool numeric = parse_number(value, number) && std::isfinite(number);
    if (key == "min" || key == "max") {
        if (!numeric) return refuse_value("expects a number");
        if (key == "min")
            radar.minimum = number;
        else
            radar.maximum = number;
        return true;
    }
    if (key == "ticks") {
        if (!numeric || number != std::floor(number) || number < 1.0 || number > kMostRings)
            return refuse_value("expects a whole number from 1 to 50");
        radar.rings = static_cast<int>(number);
        return true;
    }
    if (key == "graticule") {
        if (value != "circle" && value != "polygon") return refuse_value("expects circle or polygon");
        radar.circles = value == "circle";
        return true;
    }
    if (key == "showLegend") {
        if (value != "true" && value != "false") return refuse_value("expects true or false");
        radar.legend = value == "true";
        return true;
    }
    return false;
}

/// Put each curve's values into the order of the axes.
void resolve_curves(Radar& radar) {
    std::map<std::string, std::size_t, std::less<>> axis_of;
    for (std::size_t i = 0; i < radar.axes.size(); ++i)
        if (!axis_of.emplace(radar.axes[i].id, i).second)
            throw Error(cworks::validation_failed("radar: axis '" + radar.axes[i].id +
                                                  "' is declared twice"));
    for (Curve& curve : radar.curves) {
        const bool named = curve.entries.front().find(':') != std::string::npos;
        if (!named && curve.entries.size() != radar.axes.size())
            fail(curve.line, "curve '" + curve.label + "' has " +
                                 std::to_string(curve.entries.size()) + " values but there are " +
                                 std::to_string(radar.axes.size()) + " axes");
        std::vector<bool> given(radar.axes.size(), false);
        curve.values.assign(radar.axes.size(), 0.0);
        for (std::size_t i = 0; i < curve.entries.size(); ++i) {
            const std::string& entry = curve.entries[i];
            std::size_t axis = i;
            std::string number = entry;
            if (named) {
                const std::size_t colon = entry.find(':');
                const std::string id = unquote(cworks::trim(entry.substr(0, colon)));
                const auto found = axis_of.find(id);
                if (colon == std::string::npos || found == axis_of.end())
                    fail(curve.line, "curve '" + curve.label + "': '" + excerpt(entry) +
                                         "' does not begin with the name of an axis");
                axis = found->second;
                number = cworks::trim(entry.substr(colon + 1));
            }
            if (!parse_number(number, curve.values[axis]) || !std::isfinite(curve.values[axis]))
                fail(curve.line,
                     "curve '" + curve.label + "': '" + excerpt(number) + "' is not a number");
            given[axis] = true;
        }
        for (std::size_t i = 0; i < given.size(); ++i)
            if (!given[i])
                fail(curve.line, "curve '" + curve.label + "' has no value for the axis '" +
                                     radar.axes[i].id + "'");
    }
}

Radar parse_radar(const Document& source, const RenderOptions& options) {
    static const std::vector<std::string> kKnown = {
        "title", "axis", "curve", "min", "max", "ticks", "graticule", "showLegend"};
    Radar radar;
    OncePerDiagram once;
    for_each_statement(source, options, kKnown, [&](const SourceLine& line) {
        if (starts_word(line.text, "axis")) {
            for (const std::string& item : split_top(line.text.substr(4), ','))
                radar.axes.push_back(read_name(item, line, options));
            return true;
        }
        if (starts_word(line.text, "curve")) {
            read_curves(line, radar, options);
            return true;
        }
        for (const std::string& option : split_top(line.text, ','))
            if (!read_option(option, line, radar, options, once)) return false;
        return true;
    });
    if (radar.axes.empty() || radar.curves.empty())
        throw Error(cworks::validation_failed("radar: needs axes and curves"));
    resolve_curves(radar);
    return radar;
}

} // namespace

cplot::Scene build_radar(const Document& source, const RenderOptions& options) {
    Radar radar = parse_radar(source, options);

    double maximum = radar.maximum.value_or(radar.minimum);
    if (!radar.maximum)
        for (const Curve& curve : radar.curves)
            for (const double value : curve.values) maximum = std::max(maximum, value);
    if (radar.maximum && !(maximum > radar.minimum))
        throw Error(cworks::validation_failed("radar: max must be greater than min"));
    // Mermaid ends the chart at the largest value. Its rings have no numbers;
    // these have, so the outermost one stands at the next round value, also
    // above the minimum when no value is.
    if (!radar.maximum) maximum = cplot::detail::nice_range(radar.minimum, maximum, 5).hi;

    std::vector<MarkSource> sources;
    for (const Curve& curve : radar.curves) sources.push_back({sources.size(), curve.line.number});
    const FrontMatter matter(source, options, "radar");
    const double width = matter.dimension("width", 680.0);
    const double height = matter.dimension("height", 560.0);
    std::string title = plain_text(source.title(), {&options, kType, 0});
    cplot::Scene scene = render_chart(
        options, kType, width, height,
        [title = std::move(title), radar = std::move(radar), maximum](cplot::Figure& figure) mutable {
            cplot::Axes& panel = figure.axes();
            panel.title(std::move(title));
            panel.legend(radar.legend ? cplot::LegendPosition::Right
                                      : cplot::LegendPosition::None);
            std::vector<std::string> names;
            for (const Axis& axis : radar.axes) names.push_back(axis.label);
            for (Curve& curve : radar.curves) {
                cplot::RadarSeries& series = panel.radar(names, curve.values);
                series.label(std::move(curve.label))
                    .range(radar.minimum, maximum)
                    .grid(radar.circles ? cplot::RadarGrid::Circle : cplot::RadarGrid::Polygon);
                if (radar.rings) series.rings(*radar.rings);
            }
        });
    // A radar curve draws as a polygon, which cplot emits as a path rather than
    // a leaf this map can key on; its axis labels are what remain selectable.
    report_chart_regions(options, scene, ChartMark::Rect, sources);
    return scene;
}

} // namespace cdiagram::detail
