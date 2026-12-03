// ckplots cplot — Charting Engine
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The size an SVG document asks to be shown at (scene.hpp): what a producer
// needs to place a picture that is itself an SVG document, which the SVG
// backend carries as it is.
#include <cctype>
#include <optional>
#include <string>
#include <string_view>

#include <cworks/format.hpp>

#include "cplot/scene.hpp"

namespace cplot {

namespace {

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

/// The value of attribute `name` in the start tag `tag` (the text between
/// `<svg` and its `>`), as written; nullopt when the tag does not have it.
std::optional<std::string_view> attribute(std::string_view tag, std::string_view name) {
    std::size_t at = 0;
    while (at < tag.size()) {
        while (at < tag.size() && (is_space(tag[at]) || tag[at] == '/')) ++at;
        const std::size_t start = at;
        while (at < tag.size() && !is_space(tag[at]) && tag[at] != '=' && tag[at] != '/') ++at;
        const std::string_view key = tag.substr(start, at - start);
        while (at < tag.size() && is_space(tag[at])) ++at;
        if (at >= tag.size() || tag[at] != '=') {
            if (at == start) ++at;
            continue;
        }
        ++at;
        while (at < tag.size() && is_space(tag[at])) ++at;
        std::string_view value;
        if (at < tag.size() && (tag[at] == '"' || tag[at] == '\'')) {
            const char quote = tag[at];
            const std::size_t close = tag.find(quote, at + 1);
            if (close == std::string_view::npos) return std::nullopt;
            value = tag.substr(at + 1, close - at - 1);
            at = close + 1;
        } else {
            const std::size_t begin = at;
            while (at < tag.size() && !is_space(tag[at])) ++at;
            value = tag.substr(begin, at - begin);
        }
        if (key == name) return value;
    }
    return std::nullopt;
}

std::string_view trim(std::string_view text) {
    while (!text.empty() && is_space(text.front())) text.remove_prefix(1);
    while (!text.empty() && is_space(text.back())) text.remove_suffix(1);
    return text;
}

/// A length in an absolute unit, as CSS pixels: nullopt for a relative
/// one (%, em, ex …), a negative one or one that is not a number.
std::optional<double> absolute_length(std::string_view text) {
    text = trim(text);
    std::size_t split = 0;
    while (split < text.size() &&
           (std::isdigit(static_cast<unsigned char>(text[split])) || text[split] == '.' ||
            text[split] == '+' || text[split] == '-' ||
            ((text[split] == 'e' || text[split] == 'E') && split + 1 < text.size() &&
             (std::isdigit(static_cast<unsigned char>(text[split + 1])) ||
              text[split + 1] == '-' || text[split + 1] == '+'))))
        ++split;
    double value = 0.0;
    if (!cworks::parse_double(text.substr(0, split), value) || !(value > 0.0))
        return std::nullopt;
    const std::string unit = lower(trim(text.substr(split)));
    if (unit.empty() || unit == "px") return value;
    if (unit == "pt") return value * 96.0 / 72.0;
    if (unit == "pc") return value * 16.0;
    if (unit == "in") return value * 96.0;
    if (unit == "cm") return value * 96.0 / 2.54;
    if (unit == "mm") return value * 96.0 / 25.4;
    if (unit == "q") return value * 96.0 / 101.6;
    return std::nullopt;
}

/// The width and height of a `viewBox`, when it has a positive extent.
std::optional<SvgDocumentSize> view_box(std::string_view text) {
    double numbers[4] = {};
    std::size_t count = 0;
    std::size_t at = 0;
    while (count < 4 && at < text.size()) {
        while (at < text.size() && (is_space(text[at]) || text[at] == ',')) ++at;
        if (at >= text.size()) break;
        const std::size_t start = at;
        while (at < text.size() && !is_space(text[at]) && text[at] != ',') ++at;
        if (!cworks::parse_double(text.substr(start, at - start), numbers[count]))
            return std::nullopt;
        ++count;
    }
    if (count != 4 || !(numbers[2] > 0.0) || !(numbers[3] > 0.0)) return std::nullopt;
    return SvgDocumentSize{numbers[2], numbers[3]};
}

} // namespace

std::optional<SvgDocumentSize> svg_document_size(std::string_view document) {
    // The root element: past the prolog — a declaration, processing
    // instructions, comments and a document type.
    std::size_t at = 0;
    for (;;) {
        at = document.find('<', at);
        if (at == std::string_view::npos) return std::nullopt;
        const std::string_view rest = document.substr(at);
        if (rest.starts_with("<!--")) {
            const std::size_t end = document.find("-->", at);
            if (end == std::string_view::npos) return std::nullopt;
            at = end + 3;
        } else if (rest.starts_with("<?") || rest.starts_with("<!")) {
            // A document type's internal subset holds `>` of its own.
            const std::size_t bracket = document.find('[', at);
            const std::size_t close = document.find('>', at);
            if (close == std::string_view::npos) return std::nullopt;
            if (rest.starts_with("<!DOCTYPE") && bracket != std::string_view::npos &&
                bracket < close) {
                const std::size_t subset = document.find("]", bracket);
                if (subset == std::string_view::npos) return std::nullopt;
                at = document.find('>', subset);
                if (at == std::string_view::npos) return std::nullopt;
                ++at;
            } else {
                at = close + 1;
            }
        } else {
            break;
        }
    }
    std::string_view tag = document.substr(at + 1);
    const std::size_t name_end = tag.find_first_of(" \t\r\n/>");
    if (name_end == std::string_view::npos) return std::nullopt;
    std::string_view name = tag.substr(0, name_end);
    if (const std::size_t colon = name.find(':'); colon != std::string_view::npos)
        name = name.substr(colon + 1);
    if (name != "svg") return std::nullopt;
    const std::size_t tag_end = tag.find('>');
    if (tag_end == std::string_view::npos) return std::nullopt;
    tag = tag.substr(name_end, tag_end - name_end);

    const auto length = [&](std::string_view key) -> std::optional<double> {
        const std::optional<std::string_view> value = attribute(tag, key);
        return value ? absolute_length(*value) : std::nullopt;
    };
    std::optional<double> width = length("width");
    std::optional<double> height = length("height");
    const std::optional<std::string_view> box_text = attribute(tag, "viewBox");
    const std::optional<SvgDocumentSize> box = box_text ? view_box(*box_text) : std::nullopt;
    if (width && height) return SvgDocumentSize{*width, *height};
    if (box) {
        // One side given keeps the other in the view box's proportion.
        if (width) return SvgDocumentSize{*width, *width * box->height / box->width};
        if (height) return SvgDocumentSize{*height * box->width / box->height, *height};
        return box;
    }
    return SvgDocumentSize{width.value_or(300.0), height.value_or(150.0)};
}

} // namespace cplot
