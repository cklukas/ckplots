// ckplots cdiagram — quadrant-chart syntax adapter
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <cplot/structured_charts.hpp>
#include <cworks/app_error.hpp>
#include <cworks/format.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "frontmatter.hpp"
#include "chart_adapter.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "label.hpp"
#include "styleprops.hpp"
#include "source.hpp"

namespace cdiagram::detail {
namespace {

/// The endpoints of an axis: `lower --> upper`, either of them quoted or not.
void parse_endpoints(const std::string& text, cplot::AxisEndpoints& endpoints,
                     const LabelSite& site) {
    const std::size_t from = text.starts_with('"') ? text.find('"', 1) : 0;
    const std::size_t arrow = text.find("-->", from == std::string::npos ? 0 : from);
    endpoints.lower = plain_text(cworks::trim(text.substr(0, arrow)), site);
    endpoints.upper = arrow == std::string::npos
                          ? std::string{}
                          : plain_text(cworks::trim(text.substr(arrow + 3)), site);
}

/// The largest radius of a point: half of the plot.
constexpr double kLargestRadius = 250.0;

struct PointProps {
    std::optional<double> radius;
    std::optional<cplot::Color> color;
    std::optional<cplot::Color> stroke_color;
    std::optional<double> stroke_width;
    void merge(const PointProps& o) {
        if (o.radius) radius = o.radius;
        if (o.color) color = o.color;
        if (o.stroke_color) stroke_color = o.stroke_color;
        if (o.stroke_width) stroke_width = o.stroke_width;
    }
};

PointProps parse_point_props(std::string_view text, const RenderOptions& options,
                             std::size_t line) {
    PointProps p;
    for (const std::string& entry : split_style_entries(text)) {
        const std::size_t colon = entry.find(':');
        if (colon == std::string::npos) {
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line("quadrantChart", line,
                             "point style entry '" + entry + "' is not 'key:value' (ignored)"));
            continue;
        }
        const std::string key = cworks::trim(entry.substr(0, colon));
        const std::string val = cworks::trim(entry.substr(colon + 1));
        if (key == "radius") {
            double r = 0.0;
            if (parse_number(val, r) && r > 0.0 && r <= kLargestRadius) p.radius = r;
            else
                diagnose(options, cworks::Diagnostic::Severity::Warning,
                         at_line("quadrantChart", line,
                                 "invalid radius '" + excerpt(val) + "': it lies between 0 and " +
                                     cworks::format_double_plain(kLargestRadius) + " px (ignored)"));
        } else if (key == "color" || key == "stroke-color") {
            const std::optional<cplot::Color> c = cplot::parse_css_color(val);
            if (!c) {
                diagnose(options, cworks::Diagnostic::Severity::Warning,
                         at_line("quadrantChart", line,
                                 "unrecognized colour '" + val + "' (ignored)"));
                continue;
            }
            if (key == "color") p.color = c;
            else p.stroke_color = c;
        } else if (key == "stroke-width") {
            std::string num = val;
            if (num.size() >= 2 && num.substr(num.size() - 2) == "px") num.resize(num.size() - 2);
            double w = 0.0;
            if (parse_number(cworks::trim(num), w) && w >= 0.0 && w <= kWidestStroke) p.stroke_width = w;
            else
                diagnose(options, cworks::Diagnostic::Severity::Warning,
                         at_line("quadrantChart", line,
                                 "invalid stroke-width '" + excerpt(val) +
                                     "': it lies between 0 and " +
                                     cworks::format_double_plain(kWidestStroke) + " px (ignored)"));
        } else {
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line("quadrantChart", line,
                             "unsupported point style '" + key + "' (ignored)"));
        }
    }
    return p;
}

/// `Name[:::class …]: [x, y] [key: value, …]`.
struct PointStatement {
    std::string name; ///< source text
    std::vector<std::string> classes;
    double x = 0.0;
    double y = 0.0;
    std::string style; ///< what follows the coordinates
};

/// Read a point, or nothing when the statement is none: a point is a name, a
/// colon and a `[`. From there on it is one, and what is wrong with it is an
/// error, because a chart that leaves out a point says something else.
std::optional<PointStatement> read_point(const SourceLine& line) {
    const std::string& text = line.text;
    std::size_t name_end = 0;
    if (text.starts_with('"')) {
        const std::size_t close = text.find('"', 1);
        if (close == std::string::npos) return std::nullopt;
        name_end = close + 1;
    }
    const std::size_t open = text.find('[', name_end);
    const std::size_t colon = open == std::string::npos ? open : text.rfind(':', open);
    if (colon == std::string::npos || colon < name_end || colon == 0 ||
        !cworks::trim(text.substr(colon + 1, open - colon - 1)).empty())
        return std::nullopt;

    const auto fail = [&](const std::string& what) {
        throw Error(cworks::validation_failed(at_line("quadrantChart", line.number, what)));
    };
    PointStatement point;
    std::string head = text.substr(0, colon);
    const std::size_t mark = head.find(":::", name_end);
    if (mark != std::string::npos) {
        std::string rest = head.substr(mark + 3);
        for (std::size_t next = 0; next != std::string::npos;) {
            next = rest.find(":::");
            if (std::string name = cworks::trim(rest.substr(0, next)); !name.empty())
                point.classes.push_back(std::move(name));
            if (next != std::string::npos) rest = rest.substr(next + 3);
        }
        head = head.substr(0, mark);
    }
    point.name = cworks::trim(head);
    if (point.name.empty()) fail("a point needs a name before the ':'");
    const std::size_t close = text.find(']', open);
    if (close == std::string::npos) fail("the coordinates are never closed with ']'");
    const std::string pair = text.substr(open + 1, close - open - 1);
    const std::size_t comma = pair.find(',');
    if (comma == std::string::npos || !parse_number(cworks::trim(pair.substr(0, comma)), point.x) ||
        !parse_number(cworks::trim(pair.substr(comma + 1)), point.y))
        fail("expected [x, y], two numbers from 0 to 1, got '[" + excerpt(pair) + "]'");
    if (!(point.x >= 0.0 && point.x <= 1.0 && point.y >= 0.0 && point.y <= 1.0))
        fail("'" + point.name + "' lies outside the chart: x and y are from 0 to 1");
    point.style = cworks::trim(text.substr(close + 1));
    return point;
}

} // namespace

cplot::Scene build_quadrant(const Document& source, const RenderOptions& options) {
    static const std::vector<std::string> known = {
        "title",      "x-axis",     "y-axis",     "quadrant-1",
        "quadrant-2", "quadrant-3", "quadrant-4", "classDef"};
    cplot::QuadrantChart chart;
    chart.title = plain_text(source.title(), {&options, "quadrantChart", 0});
    std::map<std::string, PointProps> point_classes;  // classDef definitions
    struct PendingStyle {
        std::size_t point;
        std::vector<std::string> classes;
        PointProps inline_props;
        std::size_t line;
    };
    std::vector<PendingStyle> pending;  // resolved after all classDefs are read
    const std::pair<std::string_view, std::string*> texts[] = {
        {"quadrant-1", &chart.quadrants.top_right},
        {"quadrant-2", &chart.quadrants.top_left},
        {"quadrant-3", &chart.quadrants.bottom_left},
        {"quadrant-4", &chart.quadrants.bottom_right}};
    OncePerDiagram once;
    for_each_statement(source, options, known, [&](const SourceLine& statement) {
        const std::string& line = statement.text;
        const LabelSite site{&options, "quadrantChart", statement.number};
        if (starts_word(line, "x-axis")) {
            once(options, "quadrantChart", statement.number, "x-axis");
            parse_endpoints(cworks::trim(line.substr(6)), chart.x_axis, site);
            return true;
        }
        if (starts_word(line, "y-axis")) {
            once(options, "quadrantChart", statement.number, "y-axis");
            parse_endpoints(cworks::trim(line.substr(6)), chart.y_axis, site);
            return true;
        }
        for (const auto& [keyword, text] : texts)
            if (starts_word(line, keyword)) {
                once(options, "quadrantChart", statement.number, keyword);
                *text = plain_text(cworks::trim(line.substr(keyword.size())), site);
                return true;
            }
        if (starts_word(line, "classDef")) {
            const std::string rest = cworks::trim(line.substr(8));
            const std::size_t space = rest.find_first_of(" \t");
            if (space == std::string::npos) return false;
            const PointProps props = parse_point_props(cworks::trim(rest.substr(space + 1)),
                                                       options, statement.number);
            for (const std::string& name : split_commas(rest.substr(0, space)))
                point_classes[name].merge(props);
            return true;
        }
        std::optional<PointStatement> point = read_point(statement);
        if (!point) return false;
        std::string name = plain_text(point->name, site);
        if (name.empty()) name = point->name;
        pending.push_back({chart.points.size(), std::move(point->classes),
                           point->style.empty()
                               ? PointProps{}
                               : parse_point_props(point->style, options, statement.number),
                           statement.number});
        chart.point("point:" + std::to_string(chart.points.size()), name, point->x, point->y);
        return true;
    });

    // A point's classes apply in the order they are named, then its own
    // properties on top.
    for (const PendingStyle& style : pending) {
        PointProps resolved;
        for (const std::string& cls : style.classes) {
            const auto it = point_classes.find(cls);
            if (it != point_classes.end())
                resolved.merge(it->second);
            else
                diagnose_unsupported(options, "quadrantChart", style.line, ":::" + cls,
                                     "no classDef defines this class");
        }
        resolved.merge(style.inline_props);
        cplot::QuadrantPoint& point = chart.points[style.point];
        point.color = resolved.color;
        point.radius = resolved.radius;
        point.stroke_color = resolved.stroke_color;
        point.stroke_width = resolved.stroke_width;
    }

    const FrontMatter matter(source, options, "quadrantChart");
    const double width = matter.dimension("chartWidth", 560.0);
    const double height = matter.dimension("chartHeight", 500.0);
    std::vector<MarkSource> sources;
    for (const PendingStyle& style : pending) sources.push_back({style.point, style.line});
    cplot::Scene scene = render_chart(options, "quadrantChart", width, height,
                        [chart = std::move(chart)](cplot::Figure& figure) mutable {
                            figure.quadrant(std::move(chart));
                        });
    // A plotted point is a marker; the square around it is its hit area.
    report_chart_regions(options, scene, ChartMark::Circle, sources);
    return scene;
}

} // namespace cdiagram::detail
