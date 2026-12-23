// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Pie chart syntax adapter: `pie [showData] [title …]` followed by
// `"Label" : value` lines. cplot owns validation and all chart geometry.

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include <cworks/app_error.hpp>
#include <cworks/format.hpp>

#include "builders.hpp"
#include "chart_adapter.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "source.hpp"

namespace cdiagram::detail {

namespace {

struct Slice {
    std::string label;
    double value;
    std::size_t source_ordinal;
};

struct PieModel {
    std::string title;
    bool show_data = false;
    std::vector<Slice> slices;
    double hole = 0.0; ///< radius of the hole as a share of the pie's
    cplot::LegendPosition legend = cplot::LegendPosition::Right;
};

/// The quoted text that `line` begins with, its quotes included; empty when
/// it begins with none or never closes it. Both kinds of quotes are Mermaid's.
std::string_view leading_quoted(std::string_view line) {
    if (line.empty() || (line.front() != '"' && line.front() != '\'')) return {};
    const std::size_t close = line.find(line.front(), 1);
    return close == std::string_view::npos ? std::string_view{} : line.substr(0, close + 1);
}

/// `"Label" : value`. A malformed data line is an error, never skipped: a pie
/// without one of its slices shows wrong shares for all the others.
Slice read_slice(const SourceLine& line, const RenderOptions& options) {
    const auto fail = [&](const std::string& what) {
        throw Error(cworks::validation_failed(at_line("pie", line.number, what)));
    };
    const std::string_view quoted = leading_quoted(line.text);
    if (quoted.empty()) fail("unterminated label — missing closing quote");
    std::string tail = cworks::trim(line.text.substr(quoted.size()));
    if (tail.empty() || tail[0] != ':') fail("expected ':' after the label");
    tail = cworks::trim(tail.substr(1));
    double value = 0.0;
    if (!parse_number(tail, value)) fail("'" + tail + "' is not a number");
    if (value < 0.0)
        fail("the slice " + excerpt(std::string(quoted)) + " must not be negative, and is " + tail);
    // The label's own quotes are gone here, so none are left to interpret.
    return {plain_text(quoted.substr(1, quoted.size() - 2), {&options, "pie", line.number},
                       {false, false}),
            value, 0};
}

cplot::LegendPosition legend_position(const FrontMatter& matter, const RenderOptions& options) {
    const std::optional<std::string> written = matter.text("legendPosition");
    if (!written) return cplot::LegendPosition::Right;
    if (*written == "top") return cplot::LegendPosition::Top;
    if (*written == "bottom") return cplot::LegendPosition::Bottom;
    if (*written == "left") return cplot::LegendPosition::Left;
    if (*written == "right") return cplot::LegendPosition::Right;
    diagnose_unsupported(options, "pie", 1, "legendPosition: " + *written,
                         "expects top, bottom, left or right");
    return cplot::LegendPosition::Right;
}

PieModel parse_pie(const Document& source, const RenderOptions& options) {
    static const std::vector<std::string> kKnown = {"title", "showData", "accTitle", "accDescr"};
    PieModel model;
    // The header is "pie", then perhaps "showData". A "title …" there or on a
    // line of its own has become the document's title.
    const SourceLine& header = significant_lines(source).front();
    const std::string rest = cworks::trim(header.text.substr(3));
    if (rest == "showData")
        model.show_data = true;
    else if (!rest.empty())
        diagnose_unrecognized(options, "pie", header.number, rest, kKnown);
    model.title = plain_text(source.title(), {&options, "pie", 0});
    std::set<std::string> labels;

    for_each_statement(source, options, kKnown, [&](const SourceLine& line) {
        if (line.text == "showData") {
            model.show_data = true;
            return true;
        }
        if (line.text.front() != '"' && line.text.front() != '\'') return false;
        Slice slice = read_slice(line, options);
        slice.source_ordinal = model.slices.size();
        if (!labels.insert(slice.label).second)
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line("pie", line.number,
                             "the label '" + excerpt(slice.label) +
                                 "' is used twice (both slices are drawn; Mermaid keeps the first)"));
        model.slices.push_back(std::move(slice));
        return true;
    });
    if (model.slices.empty()) throw Error(cworks::validation_failed("pie: no data slices"));

    const FrontMatter matter(source, options, "pie");
    if (const std::optional<double> hole = matter.number("donutHole")) {
        if (*hole >= 0.0 && *hole <= 0.9)
            model.hole = *hole;
        else
            diagnose_unsupported(options, "pie", 1, "donutHole", "expects a number from 0 to 0.9");
    }
    model.legend = legend_position(matter, options);
    return model;
}

} // namespace

cplot::Scene build_pie(const Document& source, const RenderOptions& options) {
    PieModel model = parse_pie(source, options);

    // Clockwise in the order they are written, as Mermaid draws them. A slice
    // of zero stays in the legend but draws no sector.
    std::vector<std::size_t> source_order;
    for (const Slice& slice : model.slices)
        if (slice.value > 0.0) source_order.push_back(slice.source_ordinal);
    cplot::Scene scene = render_chart(
        options, "pie", 680.0, 440.0,
        [model = std::move(model)](cplot::Figure& figure) mutable {
            std::vector<std::string> labels;
            std::vector<double> values;
            for (const Slice& slice : model.slices) {
                std::string label = slice.label;
                if (model.show_data) label += " [" + cworks::format_double_plain(slice.value) + "]";
                labels.push_back(std::move(label));
                values.push_back(slice.value);
            }
            cplot::Axes& panel = figure.axes();
            panel.title(std::move(model.title));
            panel.legend(model.legend);
            panel.pie(std::move(labels), values)
                .slice_labels(cplot::PieLabelMode::Percent)
                .inner_radius(model.hole);
        });
    // A wedge is not a rectangle, so each slice reports the outline it was
    // drawn with; see cdiagram::HitRegion::shape.
    report_chart_regions(options, scene, ChartMark::Sector, source_order);
    return scene;
}

} // namespace cdiagram::detail
