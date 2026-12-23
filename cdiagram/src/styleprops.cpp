// ckplots cdiagram — shared Mermaid style-directive vocabulary
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "styleprops.hpp"

#include <cctype>
#include <string_view>
#include <utility>
#include <vector>

#include <cworks/format.hpp>
#include <cworks/text.hpp>

#include "diagnostics.hpp"
#include "source.hpp"

namespace cdiagram::detail {

using cplot::Color;

std::vector<std::string> split_style_entries(std::string_view text) {
    // rgb()/rgba() values and quoted strings contain commas of their own:
    // an entry ends at a comma outside parentheses and quotes that no
    // backslash marks as part of the value.
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t depth = 0;
        bool quoted = false;
        std::size_t end = start;
        std::string written;
        while (end < text.size() && (text[end] != ',' || depth > 0 || quoted)) {
            if (text[end] == '"') quoted = !quoted;
            else if (text[end] == '(') ++depth;
            else if (text[end] == ')' && depth > 0) --depth;
            else if (text[end] == '\\' && end + 1 < text.size() && text[end + 1] == ',') ++end;
            written.push_back(text[end++]);
        }
        const std::string entry = cworks::trim(written);
        if (!entry.empty()) out.push_back(entry);
        if (end >= text.size()) break;
        start = end + 1;
    }
    return out;
}

namespace {

/// The numbers of a dash pattern, which every line that has the style writes
/// out: nobody can follow a longer one.
constexpr std::size_t kLongestDash = 16;

/// A CSS length in pixels: `14px`, `10.5pt`, `1.2em` (of a 16 px font) or a
/// bare number.
bool parse_length(std::string value, double& px) {
    double unit = 1.0;
    for (const auto& [suffix, factor] : {std::pair<std::string_view, double>{"px", 1.0}, {"pt", 4.0 / 3.0},
                                         {"rem", 16.0}, {"em", 16.0}}) {
        if (value.size() <= suffix.size() ||
            value.compare(value.size() - suffix.size(), suffix.size(), suffix) != 0)
            continue;
        value.resize(value.size() - suffix.size());
        unit = factor;
        break;
    }
    if (!parse_number(cworks::trim(value), px)) return false;
    px *= unit;
    return true;
}

/// Read `key` if it is about the font. A value that cannot be read leaves
/// `valid` false.
bool parse_font_property(const std::string& key, const std::string& value, StyleProps& p, bool& valid) {
    valid = true;
    if (key == "font-size") {
        double px = 0.0;
        // Bounded: beyond this a typing error, not a font.
        valid = parse_length(value, px) && px >= 1.0 && px <= 200.0;
        if (valid) p.font_size = px;
    } else if (key == "font-weight") {
        double weight = 0.0;
        if (parse_number(value, weight)) p.bold = weight >= 600.0;
        else if (value == "bold" || value == "bolder") p.bold = true;
        else if (value == "normal" || value == "lighter") p.bold = false;
        else valid = false;
    } else if (key == "font-style") {
        if (value == "italic" || value == "oblique") p.italic = true;
        else if (value == "normal") p.italic = false;
        else valid = false;
    } else {
        return false;
    }
    return true;
}

} // namespace

StyleProps parse_style_props(std::string_view text, const RenderOptions& options,
                             std::string_view what, std::size_t line, StyleVocabulary vocabulary) {
    StyleProps p;
    for (const std::string& entry : split_style_entries(text)) {
        const std::size_t colon = entry.find(':');
        if (colon == std::string::npos) {
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(what, line,
                             "style entry '" + entry + "' is not 'key:value' (ignored)"));
            continue;
        }
        const std::string key = cworks::trim(entry.substr(0, colon));
        const std::string val = cworks::trim(entry.substr(colon + 1));
        if (key == "fill" || key == "stroke" || key == "color") {
            const std::optional<Color> c =
                val == "none" || val == "transparent"
                    ? std::optional<Color>(cplot::colors::transparent)
                    : cplot::parse_css_color(val);
            if (!c) {
                diagnose(options, cworks::Diagnostic::Severity::Warning,
                         at_line(what, line, "unrecognized colour '" + val + "' (ignored)"));
                continue;
            }
            if (key == "fill") p.fill = c;
            else if (key == "stroke") p.stroke = c;
            else p.text = c;
        } else if (key == "stroke-width") {
            std::string num = val;
            if (num.size() >= 2 && num.substr(num.size() - 2) == "px") num.resize(num.size() - 2);
            double w = 0.0;
            if (parse_number(cworks::trim(num), w) && w >= 0.0 && w <= kWidestStroke) p.stroke_width = w;
            else
                diagnose(options, cworks::Diagnostic::Severity::Warning,
                         at_line(what, line, "invalid stroke-width '" + excerpt(val) +
                                                 "': it lies between 0 and " +
                                                 cworks::format_double_plain(kWidestStroke) + " px (ignored)"));
        } else if (key == "stroke-dasharray") {
            // SVG accepts commas, whitespace, or both as separators;
            // DashPattern::parse owns that grammar.
            cplot::DashPattern dash = cplot::DashPattern::parse(val);
            if (dash.lengths.size() <= kLongestDash) p.dash = std::move(dash);
            else
                diagnose(options, cworks::Diagnostic::Severity::Warning,
                         at_line(what, line, "a stroke-dasharray of " +
                                                 std::to_string(dash.lengths.size()) +
                                                 " numbers, where " + std::to_string(kLongestDash) +
                                                 " are the most (ignored)"));
        } else if (bool valid = true; vocabulary == StyleVocabulary::WithFont &&
                                      parse_font_property(key, val, p, valid)) {
            if (!valid)
                diagnose(options, cworks::Diagnostic::Severity::Warning,
                         at_line(what, line, "invalid " + key + " '" + val + "' (ignored)"));
        } else {
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(what, line, "unsupported style property '" + key + "' (ignored)"));
        }
    }
    return p;
}

/// Split a comma-separated identifier list ("A,B,C"), trimming each.
std::vector<std::string> split_commas(std::string_view text) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t comma = text.find(',', start);
        const std::size_t len = comma == std::string_view::npos ? text.size() - start : comma - start;
        const std::string one = cworks::trim(std::string(text.substr(start, len)));
        if (!one.empty()) out.push_back(one);
        if (comma == std::string_view::npos) break;
        start = comma + 1;
    }
    return out;
}

void StyleSheet::define(const std::string& name, const StyleProps& props) {
    defs_[name].merge(props);
    merged_lists_.clear();
    merged_.clear();
}

void StyleSheet::assign(const std::string& element, StyleClassesPtr classes) {
    std::vector<StyleClassesPtr>& given = classes_[element];
    // An element that a statement names twice has its classes once.
    if (!given.empty() && given.back() == classes) return;
    // The first element of a statement brings its classes along.
    if (classes != last_)
        for (const std::string& name : classes->names) class_lines_.emplace(name, classes->line);
    last_ = classes;
    merged_.clear();
    given.push_back(std::move(classes));
}

void StyleSheet::assign(const std::string& element, std::string cls, std::size_t line) {
    assign(element, std::make_shared<const StyleClasses>(StyleClasses{{std::move(cls)}, line}));
}

void StyleSheet::report_undefined(const RenderOptions& options, std::string_view what) const {
    for (const auto& [name, line] : class_lines_)
        if (defs_.count(name) == 0)
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(what, line, "no classDef defines the class '" + name + "' (ignored)"));
}

void StyleSheet::style(const std::string& element, const StyleProps& props) {
    direct_[element].merge(props);
}

const StyleProps& StyleSheet::of_classes(const std::string& element,
                                         const std::vector<StyleClassesPtr>& given) const {
    // The last one wins, property by property, so it makes no difference
    // whether the classes are laid over each other one by one or by lists.
    const auto [found, fresh] = merged_.try_emplace(element);
    if (!fresh) return found->second;
    for (const StyleClassesPtr& classes : given) {
        const auto [list, unread] = merged_lists_.try_emplace(classes.get());
        if (unread)
            for (const std::string& name : classes->names)
                if (const auto def = defs_.find(name); def != defs_.end()) list->second.merge(def->second);
        found->second.merge(list->second);
    }
    return found->second;
}

StyleProps StyleSheet::resolve(const std::string& element, bool with_default) const {
    StyleProps resolved;
    if (const auto def = defs_.find("default"); with_default && def != defs_.end())
        resolved.merge(def->second);
    if (const auto assigned = classes_.find(element); assigned != classes_.end())
        resolved.merge(of_classes(element, assigned->second));
    if (const auto direct = direct_.find(element); direct != direct_.end())
        resolved.merge(direct->second);
    return resolved;
}

std::size_t end_of_names(std::string_view text) {
    std::size_t gap = std::string_view::npos;
    bool after_comma = true;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == ',') {
            after_comma = true;
            gap = std::string_view::npos;
        } else if (c == ' ' || c == '\t') {
            if (!after_comma && gap == std::string_view::npos) gap = i;
        } else if (gap != std::string_view::npos) {
            return gap;
        } else {
            after_comma = false;
        }
    }
    return std::string_view::npos;
}

bool parse_style_statement(const std::string& statement, StyleSheet& sheet,
                           const RenderOptions& options, std::string_view what,
                           std::size_t number, const char* assign_keyword,
                           StyleVocabulary vocabulary) {
    // A `;` may close the statement in every type, also in those where it does
    // not separate two of them.
    std::string line = statement;
    while (!line.empty() && (line.back() == ';' || line.back() == ' ')) line.pop_back();
    const std::string keyword = line.substr(0, line.find_first_of(" \t"));
    // `line.substr(keyword.size())` is always safe: a bare keyword line has
    // pos == size(). It must still be CONSUMED (diagnosed), never fall
    // through to a builder's node grammar.
    if (keyword == "classDef") {
        const std::string rest = cworks::trim(line.substr(keyword.size()));
        const std::size_t sp = end_of_names(rest);
        if (sp == std::string::npos) {
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(what, number, "classDef needs a name and properties (ignored)"));
            return true;
        }
        const StyleProps props =
            parse_style_props(cworks::trim(rest.substr(sp + 1)), options, what, number, vocabulary);
        for (const std::string& name : split_commas(rest.substr(0, sp)))
            sheet.define(name, props);
        return true;
    }
    if (keyword == assign_keyword) {
        const std::string rest = cworks::trim(line.substr(keyword.size()));
        const std::size_t sp = rest.find_last_of(" \t");
        if (sp == std::string::npos) {
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(what, number,
                             std::string(assign_keyword) +
                                 " needs element ids and a class name (ignored)"));
            return true;
        }
        const auto classes = std::make_shared<const StyleClasses>(
            StyleClasses{split_commas(rest.substr(sp + 1)), number});
        for (const std::string& id :
             split_commas(unquote(cworks::trim(rest.substr(0, sp)))))
            sheet.assign(id, classes);
        return true;
    }
    if (keyword == "style") {
        const std::string rest = cworks::trim(line.substr(keyword.size()));
        const std::size_t sp = end_of_names(rest);
        if (sp == std::string::npos) {
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(what, number, "style needs an element id and properties (ignored)"));
            return true;
        }
        const StyleProps props =
            parse_style_props(cworks::trim(rest.substr(sp + 1)), options, what, number, vocabulary);
        for (const std::string& id : split_commas(rest.substr(0, sp))) sheet.style(id, props);
        return true;
    }
    return false;
}

namespace {

bool is_blank(char c) { return c == ' ' || c == '\t'; }

} // namespace

void assign_annotations(std::string_view token, StyleSheet& sheet, std::size_t line) {
    while (!token.empty() && is_blank(token.front())) token.remove_prefix(1);
    std::string element;
    std::size_t at = 0;
    for (std::size_t mark; (mark = token.find(":::", at)) != std::string_view::npos;) {
        // Text between two annotations is taken for a part of the name.
        element += token.substr(at, mark - at);
        while (!element.empty() && is_blank(element.back())) element.pop_back();
        at = mark + 3;
        std::size_t end = at;
        while (end < token.size() && (std::isalnum(static_cast<unsigned char>(token[end])) ||
                                      token[end] == '_' || token[end] == '-'))
            ++end;
        if (end > at) sheet.assign(element, std::string(token.substr(at, end - at)), line);
        at = end;
    }
}

} // namespace cdiagram::detail
