// ckplots cdiagram — Sankey syntax adapter
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// This file owns only the Mermaid-compatible text boundary. The typed model,
// validation, layout, and scene construction are cplot responsibilities.

#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <cplot/color.hpp>
#include <cplot/structured_charts.hpp>
#include <cworks/app_error.hpp>
#include <cworks/format.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "chart_adapter.hpp"
#include "frontmatter.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "label.hpp"
#include "source.hpp"

namespace cdiagram::detail {
namespace {

/// The fields of a CSV line. A field in double quotes may hold commas and,
/// written twice, a quote.
std::vector<std::string> csv_row(const std::string& line) {
    std::vector<std::string> out;
    std::string current;
    bool quoted = false;
    bool was_quoted = false; // the spaces around a quoted field are not part of it
    const auto finish = [&] {
        out.push_back(cworks::trim(current));
        current.clear();
        was_quoted = false;
    };
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quoted) {
            if (c != '"')
                current.push_back(c);
            else if (i + 1 < line.size() && line[i + 1] == '"')
                current.push_back(line[++i]);
            else
                quoted = false;
        } else if (c == '"' && !was_quoted && cworks::trim(current).empty()) {
            current.clear();
            quoted = was_quoted = true;
        } else if (c == ',') {
            finish();
        } else if (!was_quoted || (c != ' ' && c != '\t')) {
            current.push_back(c);
        }
    }
    finish();
    return out;
}

// config.sankey.nodeAlignment picks the d3-sankey alignment family;
// justify (the Mermaid default) applies when the key is absent or invalid.
cplot::SankeyAlignment sankey_alignment(const FrontMatter& matter,
                                        const RenderOptions& options) {
    const std::optional<std::string> value = matter.text("nodeAlignment");
    if (!value) return cplot::SankeyAlignment::Justify;
    if (*value == "justify") return cplot::SankeyAlignment::Justify;
    if (*value == "left") return cplot::SankeyAlignment::Left;
    if (*value == "right") return cplot::SankeyAlignment::Right;
    if (*value == "center") return cplot::SankeyAlignment::Center;
    static const std::vector<std::string> known = {"justify", "left", "right", "center"};
    diagnose_unrecognized(options, "sankey", 1, *value, known);
    return cplot::SankeyAlignment::Justify;
}

/// config.sankey.linkColor: whose colour a ribbon wears, or the one colour of
/// all of them.
void read_link_color(const FrontMatter& matter, const RenderOptions& options,
                     cplot::SankeyChart& chart) {
    const std::optional<std::string> value = matter.text("linkColor");
    if (!value) return;
    if (*value == "source")
        chart.link_color = cplot::SankeyLinkColor::Source;
    else if (*value == "target")
        chart.link_color = cplot::SankeyLinkColor::Target;
    else if (*value == "gradient")
        chart.link_color = cplot::SankeyLinkColor::Gradient;
    else if (const std::optional<cplot::Color> color = cplot::parse_css_color(*value))
        chart.ribbon_color = *color;
    else
        diagnose_unsupported(options, "sankey", 1, "linkColor: " + *value,
                             "expects source, target, gradient or a colour");
}

} // namespace

cplot::Scene build_sankey(const Document& source, const RenderOptions& options) {
    static const std::vector<std::string> known = {"source,target,value"};
    const FrontMatter matter(source, options, "sankey");
    cplot::SankeyChart chart;
    chart.title = plain_text(source.title(), {&options, "sankey", 0});
    chart.alignment = sankey_alignment(matter, options);
    read_link_color(matter, options, chart);
    // What flows into and out of each node, by its name.
    struct Flow {
        double in = 0.0;
        double out = 0.0;
        std::size_t node = 0;
    };
    std::map<std::string, Flow, std::less<>> flows;
    std::vector<std::size_t> row_lines;
    for_each_statement(source, options, known, [&](const SourceLine& line) {
        const std::vector<std::string> row = csv_row(line.text);
        double value = 0.0;
        if (row.size() != 3 || row[0].empty() || row[1].empty() || !parse_number(row[2], value))
            return false;
        if (!(value >= 0.0) || !std::isfinite(value))
            throw Error(cworks::validation_failed(
                at_line("sankey", line.number,
                        "the flow from '" + excerpt(row[0]) + "' to '" + excerpt(row[1]) +
                            "' must be a number of 0 or more, not '" + excerpt(row[2]) + "'")));
        row_lines.push_back(line.number);
        if (value == 0.0) {
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line("sankey", line.number,
                             "a flow of 0 has no width and is not drawn"));
            return true;
        }
        for (const std::string& name : {row[0], row[1]}) {
            if (flows.count(name) != 0) continue;
            flows[name].node = chart.nodes.size();
            // The CSV quotes are gone: what is left is the text itself.
            chart.node(name, plain_text(name, {&options, "sankey", line.number}, {false, false}));
        }
        flows[row[0]].out += value;
        flows[row[1]].in += value;
        chart.link(row[0], row[1], value);
        chart.links.back().hit_id = static_cast<std::uint64_t>(row_lines.size());
        return true;
    });
    if (chart.links.empty()) throw Error(cworks::validation_failed("sankey: no links"));

    // Mermaid shows each node's total by default; prefix/suffix wrap the
    // number (rounded to two decimals, as Mermaid rounds it). The value
    // rides on the label so the shared label layout handles it.
    if (matter.boolean("showValues").value_or(true)) {
        const std::string prefix = matter.text("prefix").value_or("");
        const std::string suffix = matter.text("suffix").value_or("");
        for (cplot::SankeyNode& node : chart.nodes) {
            const Flow& flow = flows[node.id];
            const double total = std::round(std::max(flow.in, flow.out) * 100.0) / 100.0;
            node.label += " " + prefix + cworks::format_double_fixed(total, 2) + suffix;
        }
    }
    if (const cworks::YamlNode* colors = matter.map("nodeColors"))
        for (const auto& entry : colors->map) {
            const auto found = flows.find(entry.first);
            const std::optional<cplot::Color> color = cplot::parse_css_color(entry.second.scalar);
            if (found == flows.end())
                diagnose_unsupported(options, "sankey", 1, "nodeColors: " + entry.first,
                                     "no node has this name");
            else if (!color)
                diagnose_unsupported(options, "sankey", 1, "nodeColors: " + entry.first,
                                     "'" + entry.second.scalar + "' is no colour");
            else
                chart.nodes[found->second.node].color = *color;
        }

    const double width = matter.dimension("width", 800.0);
    const double height = matter.dimension("height", 440.0);
    cplot::Scene scene = render_chart(options, "sankey", width, height,
                        [chart = std::move(chart)](cplot::Figure& figure) mutable {
                            figure.sankey(std::move(chart));
                        });
    // The chart owns layout and input-flow identity, including parallel
    // source rows merged into a single painted ribbon.
    if (options.regions != nullptr) {
        for (const auto& hit : cplot::collect_hit_regions(scene)) {
            DrawnRegion region;
            region.key = "#" + std::to_string(hit.id - 1);
            region.bounds = hit.bbox;
            region.shape = hit.shape;
            region.line = row_lines[hit.id - 1];
            options.regions->push_back(std::move(region));
        }
    }
    return scene;
}

} // namespace cdiagram::detail
