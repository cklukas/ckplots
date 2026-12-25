// ckplots cdiagram — treemap syntax adapter
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// `treemap`: a tree written by indentation, `"Branch"` and `"Leaf": value`.
// cplot owns the layout; a node without a value is as large as what it holds.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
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
#include "chart_adapter.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "source.hpp"
#include "style.hpp"
#include "styleprops.hpp"

namespace cdiagram::detail {
namespace {

constexpr const char* kType = "treemap";

/// How many times `nodeWidth` and `nodeHeight` go into the sides of a treemap:
/// Mermaid gives it ten times the size they state.
constexpr double kNodesPerSide = 10.0;

struct ParsedNode {
    std::string label;
    std::optional<double> value;
    int parent = -1;
    std::vector<int> children;
    std::size_t line = 0;
};

/// How values are written: a subset of D3's format specifiers, which is what
/// Mermaid takes — `$`, `,`, a precision, and `f`, `%` or nothing.
struct ValueFormat {
    bool dollar = false;
    bool grouped = false;
    bool percent = false;
    std::optional<int> decimals;
};

std::optional<ValueFormat> parse_value_format(const std::string& text) {
    ValueFormat out;
    std::size_t i = 0;
    if (i < text.size() && text[i] == '$') {
        out.dollar = true;
        ++i;
    }
    // "0,0" is the other spelling of grouping that Mermaid knows.
    if (text.compare(i, 3, "0,0") == 0) {
        out.grouped = true;
        i += 3;
    } else if (i < text.size() && text[i] == ',') {
        out.grouped = true;
        ++i;
    }
    if (i + 1 < text.size() && text[i] == '.' && text[i + 1] >= '0' && text[i + 1] <= '9') {
        out.decimals = text[i + 1] - '0';
        i += 2;
    }
    if (i < text.size() && (text[i] == 'f' || text[i] == '%')) {
        out.percent = text[i] == '%';
        if (!out.decimals) out.decimals = 6;
        ++i;
    }
    if (i != text.size()) return std::nullopt;
    return out;
}

std::string format_value(double value, const ValueFormat& format) {
    std::string text;
    if (format.decimals) {
        const double shown = format.percent ? value * 100.0 : value;
        text = cworks::format_double_fixed(shown, *format.decimals);
        // Exactly that many digits, as the specifier says.
        const std::size_t dot = text.find('.');
        std::size_t digits = dot == std::string::npos ? 0 : text.size() - dot - 1;
        if (*format.decimals > 0 && dot == std::string::npos) text.push_back('.');
        for (; digits < static_cast<std::size_t>(*format.decimals); ++digits) text.push_back('0');
    } else {
        text = cworks::format_double_plain(value);
    }
    if (format.grouped && text.find('e') == std::string::npos) {
        std::size_t end = std::min(text.find('.'), text.size());
        for (std::size_t i = end; i > 3 && text[i - 4] >= '0' && text[i - 4] <= '9'; i -= 3)
            text.insert(i - 3, ",");
    }
    return (format.dollar ? "$" : "") + text + (format.percent ? "%" : "");
}

/// `"name"[:::class][: value][:::class]`, the value after a colon or a comma.
struct Statement {
    std::string label; ///< without its quotes
    std::optional<double> value;
    std::string classes; ///< `:::a:::b`
};

std::optional<Statement> read_node(const SourceLine& line) {
    const std::string& text = line.text;
    if (text.empty() || (text.front() != '"' && text.front() != '\'')) return std::nullopt;
    const std::size_t close = text.find(text.front(), 1);
    if (close == std::string::npos) return std::nullopt;
    Statement out;
    out.label = text.substr(1, close - 1);
    std::string rest = cworks::trim(text.substr(close + 1));
    const auto take_classes = [&] {
        if (!rest.starts_with(":::")) return;
        const std::size_t end = std::min(rest.find_first_of(" \t,", 3), rest.size());
        // `"A":::hot: 5` — the class ends at the colon of the value.
        const std::size_t colon = rest.find_first_not_of(':', 3);
        const std::size_t stop = colon == std::string::npos ? end : std::min(end, rest.find(':', colon));
        out.classes += rest.substr(0, stop);
        rest = cworks::trim(rest.substr(stop == std::string::npos ? rest.size() : stop));
    };
    take_classes();
    if (rest.empty()) return out;
    if (rest.front() != ':' && rest.front() != ',') return std::nullopt;
    rest = cworks::trim(rest.substr(1));
    const std::size_t mark = rest.find(":::");
    double value = 0.0;
    std::string number = cworks::trim(rest.substr(0, mark));
    // Digits may be grouped, as Mermaid allows.
    std::erase(number, ',');
    std::erase(number, '_');
    if (!parse_number(number, value) || !std::isfinite(value) || value < 0.0)
        throw Error(cworks::validation_failed(
            at_line(kType, line.number,
                    "'" + out.label + "' needs a size of 0 or more, not '" + excerpt(rest) + "'")));
    out.value = value;
    rest = mark == std::string::npos ? std::string() : rest.substr(mark);
    take_classes();
    if (!rest.empty()) return std::nullopt;
    return out;
}

} // namespace

cplot::Scene build_treemap(const Document& source, const RenderOptions& options) {
    static const std::vector<std::string> known = {"classDef", "class", "title"};
    const FrontMatter matter(source, options, kType);
    std::vector<ParsedNode> parsed;
    StyleSheet styles;
    std::vector<std::pair<std::size_t, int>> stack;
    for_each_statement(source, options, known, [&](const SourceLine& line) {
        if (parse_style_statement(line.text, styles, options, kType, line.number)) return true;
        std::optional<Statement> statement = read_node(line);
        if (!statement) return false;
        const int index = static_cast<int>(parsed.size());
        assign_annotations(std::to_string(index) + statement->classes, styles, line.number);
        ParsedNode node;
        node.label = plain_text(statement->label, {&options, kType, line.number}, {false, false});
        node.value = statement->value;
        node.line = line.number;
        while (!stack.empty() && stack.back().first >= line.indent) stack.pop_back();
        if (stack.size() >= static_cast<std::size_t>(cplot::kMaxTreemapLevels))
            throw Error(cworks::validation_failed(
                at_line(kType, line.number, "the tree has more than " +
                                                std::to_string(cplot::kMaxTreemapLevels) +
                                                " levels")));
        node.parent = stack.empty() ? -1 : stack.back().second;
        if (node.parent >= 0)
            parsed[static_cast<std::size_t>(node.parent)].children.push_back(index);
        parsed.push_back(std::move(node));
        stack.push_back({line.indent, index});
        return true;
    });
    if (parsed.empty()) throw Error(cworks::validation_failed("treemap: no nodes"));
    styles.report_undefined(options, kType);

    ValueFormat format{false, true, false, std::nullopt};
    if (const std::optional<std::string> written = matter.text("valueFormat")) {
        if (const std::optional<ValueFormat> read = parse_value_format(*written))
            format = *read;
        else
            diagnose_unsupported(options, kType, 1, "valueFormat: " + *written,
                                 "expects a form like $,.2f or .1%");
    }
    const bool show_values = matter.boolean("showValues").value_or(true);

    // From the last node to the first, so that a branch finds its children
    // done: their sizes added up and their nodes ready to be moved in.
    std::vector<cplot::TreemapNode> nodes(parsed.size());
    std::vector<double> sizes(parsed.size(), 0.0);
    cplot::TreemapChart chart;
    bool outlined = false;
    for (std::size_t i = parsed.size(); i-- > 0;) {
        const ParsedNode& from = parsed[i];
        cplot::TreemapNode& node = nodes[i];
        node.id = "node:" + std::to_string(i);
        node.hit_id = static_cast<std::uint64_t>(i) + 1;
        node.label = from.label;
        node.value = from.value;
        for (const int child : from.children) {
            const double size = sizes[static_cast<std::size_t>(child)];
            if (size == 0.0) continue;
            sizes[i] += size;
            node.children.push_back(std::move(nodes[static_cast<std::size_t>(child)]));
        }
        if (from.value) sizes[i] = *from.value;
        if (sizes[i] == 0.0)
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(kType, from.line,
                             "'" + from.label + "' has no size and is not drawn"));
        if (show_values) node.caption = format_value(sizes[i], format);
        const StyleProps props = styles.resolve(std::to_string(i));
        node.fill = props.fill;
        node.text_color = props.text;
        outlined = outlined || props.stroke || props.stroke_width || props.dash;
    }
    if (outlined)
        diagnose_unsupported(options, kType, 1, "stroke", "tiles have no outline of their own");
    for (std::size_t i = 0; i < parsed.size(); ++i)
        if (parsed[i].parent < 0 && sizes[i] > 0.0) chart.roots.push_back(std::move(nodes[i]));
    if (chart.roots.empty())
        throw Error(cworks::validation_failed("treemap: none of the nodes has a size"));
    chart.title = plain_text(source.title(), {&options, kType, 0});

    chart.gap = matter.length("padding").value_or(chart.gap);
    chart.border_width = matter.length("borderWidth").value_or(chart.border_width);
    const auto font_size = [&](std::string_view key) {
        const std::optional<double> size = matter.number(key);
        if (!size || (*size >= 4.0 && *size <= 72.0)) return size;
        diagnose_unsupported(options, kType, 1, key, "it has to lie between 4 and 72 px");
        return std::optional<double>();
    };
    chart.label_size = font_size("labelFontSize");
    chart.caption_size = font_size("valueFontSize");

    // `diagramPadding` lies around the tiles and `nodeWidth` and `nodeHeight`
    // are about them; `width` and `height` are those of the whole picture.
    const double usual_margin = std::max(12.0, chart_theme_for(options).padding);
    const double margin = matter.length("diagramPadding").value_or(usual_margin);
    chart.margin = margin;
    const auto side = [&](std::string_view whole_key, std::string_view node_key, double usual) {
        double tiles = usual - 2.0 * usual_margin;
        if (const std::optional<double> node = matter.length(node_key)) {
            if (*node * kNodesPerSide >= 60.0)
                tiles = *node * kNodesPerSide;
            else
                diagnose_unsupported(options, kType, 1, node_key,
                                     "is too small for a treemap and was ignored");
        }
        return matter.dimension(whole_key, std::min(tiles + 2.0 * margin, kLargestCanvas));
    };
    const double width = side("width", "nodeWidth", 660.0);
    const double height = side("height", "nodeHeight", 440.0);

    cplot::Scene scene = render_chart(options, kType, width, height,
                        [chart = std::move(chart)](cplot::Figure& figure) mutable {
                            figure.treemap(std::move(chart));
                        });
    // The layout sorts children by weight and paints leaves and branch
    // boundaries on separate layers. Their explicit identities, not that
    // paint order, associate the completed rectangles with source objects.
    if (options.regions != nullptr) {
        for (const cplot::HitRegion& hit : cplot::collect_hit_regions(scene)) {
            DrawnRegion region;
            region.key = "#" + std::to_string(hit.id - 1);
            region.bounds = hit.bbox;
            region.line = parsed[hit.id - 1].line;
            options.regions->push_back(std::move(region));
        }
    }
    return scene;
}

} // namespace cdiagram::detail
