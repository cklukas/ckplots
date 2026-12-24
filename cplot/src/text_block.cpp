// ckplots cplot — a label broken into lines that fit
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "text_block.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

#include <ckplots/math.hpp>

#include "scene_internal.hpp"

namespace cplot::detail {

namespace {

constexpr const char* kEllipsis = "\xE2\x80\xA6";
constexpr double kHeadingGap = 3.0;

/// A text's code points and the byte each begins at; `begin` has one entry
/// more, the end of the text.
struct Characters {
    TextVector<std::size_t> begin; // first: decoding fills it
    Codepoints code;

    explicit Characters(std::string_view text) : code(decode_utf8(text, &begin)) {}
};

/// Whether a word may be broken before `code`: not before a mark that belongs
/// to the character in front of it, and not inside a joined emoji.
bool starts_character(char32_t code, char32_t before) {
    const bool mark = (code >= 0x0300 && code <= 0x036F) || (code >= 0x0483 && code <= 0x0489) ||
                      (code >= 0x0591 && code <= 0x05BD) || (code >= 0x064B && code <= 0x065F) ||
                      (code >= 0x0E31 && code <= 0x0E3A) || (code >= 0x0E47 && code <= 0x0E4E) ||
                      (code >= 0x1AB0 && code <= 0x1AFF) || (code >= 0x20D0 && code <= 0x20FF) ||
                      (code >= 0xFE00 && code <= 0xFE0F) || (code >= 0xFE20 && code <= 0xFE2F) ||
                      (code >= 0x1F3FB && code <= 0x1F3FF) || code == 0x200D;
    return !mark && before != 0x200D;
}

/// `text` broken into lines of at most `max_width`; false when that takes more
/// than `max_lines` lines or a word alone is wider and `break_words` is off.
/// The lines found so far are left in `lines` either way.
bool break_lines(const std::string& text, const Characters& chars, const Font& font,
                 double max_width, std::size_t max_lines, bool break_words,
                 const TextMeasurer& tm, std::vector<std::string>& lines) {
    lines.clear();
    const TextVector<LineBreak> breaks = line_breaks(chars.code);
    const std::size_t end = chars.code.size();
    const auto slice = [&](std::size_t from, std::size_t to) {
        while (to > from && (chars.code[to - 1] == U' ' || chars.code[to - 1] == U'\n' ||
                             chars.code[to - 1] == U'\r' || chars.code[to - 1] == U'\t'))
            --to;
        return text.substr(chars.begin[from], chars.begin[to] - chars.begin[from]);
    };
    const auto fits = [&](std::size_t from, std::size_t to) {
        return tm.measure(slice(from, to), font).width <= max_width;
    };
    std::size_t start = 0;
    std::size_t next = 0; // the first break after `start`
    while (start < end) {
        if (lines.size() == max_lines) return false;
        while (next < breaks.size() && breaks[next].position <= start) ++next;
        std::size_t best = start;
        bool overflow = false;
        for (std::size_t i = next;; ++i) {
            const std::size_t position = i < breaks.size() ? breaks[i].position : end;
            const bool mandatory =
                i >= breaks.size() || breaks[i].kind == BreakKind::Mandatory;
            if (!fits(start, position)) {
                overflow = true;
                break;
            }
            best = position;
            if (mandatory) break;
        }
        if (overflow && best == start) { // not even one word fits
            if (!break_words) return false;
            best = start + 1;
            while (best < end) {
                std::size_t further = best + 1;
                while (further < end && !starts_character(chars.code[further], chars.code[further - 1]))
                    ++further;
                if (!fits(start, further)) break;
                best = further;
            }
            while (best < end && !starts_character(chars.code[best], chars.code[best - 1])) ++best;
        }
        lines.push_back(slice(start, best));
        start = best;
        while (start < end && chars.code[start] == U' ') ++start;
    }
    return true;
}

TextBlock block_of(std::vector<std::string> lines, Font font, const TextMeasurer& tm) {
    TextBlock block;
    for (const std::string& line : lines) {
        const TextMetrics size = tm.measure(line, font);
        block.width = std::max(block.width, size.width);
        block.line_height = std::max(block.line_height, size.height);
    }
    block.height = block.line_height * static_cast<double>(lines.size());
    block.lines = std::move(lines);
    block.font = std::move(font);
    return block;
}

} // namespace

std::string shorten_text(const std::string& text, const Font& font, double max_width,
                         const TextMeasurer& tm) {
    if (tm.measure(text, font).width <= max_width) return text;
    const Characters chars(text);
    // The longest prefix that fits with its ellipsis, by halving: the width
    // only grows with the text.
    std::size_t low = 0;
    std::size_t high = chars.code.size();
    const auto cut = [&](std::size_t count) {
        while (count > 0 && count < chars.code.size() &&
               !starts_character(chars.code[count], chars.code[count - 1]))
            --count;
        while (count > 0 && chars.code[count - 1] == U' ') --count;
        return text.substr(0, chars.begin[count]) + kEllipsis;
    };
    while (low < high) {
        const std::size_t middle = low + (high - low + 1) / 2;
        if (tm.measure(cut(middle), font).width <= max_width)
            low = middle;
        else
            high = middle - 1;
    }
    return cut(low);
}

TextBlock fit_text(const std::string& text, const Font& font, double max_width,
                   std::size_t max_lines, const TextMeasurer& tm) {
    if (text.empty() || max_lines == 0) return {};
    const bool one_line = text.find('\n') == std::string::npos;
    if (one_line && tm.measure(text, font).width <= max_width)
        return block_of({text}, font, tm);
    const Characters chars(text);
    std::vector<std::string> lines;
    Font smaller = font;
    for (const double scale : {1.0, 0.9, 0.8, 0.7}) {
        smaller.size = font.size * scale;
        if (break_lines(text, chars, smaller, max_width, max_lines, false, tm, lines))
            return block_of(std::move(lines), smaller, tm);
    }
    const bool shortened =
        !break_lines(text, chars, smaller, max_width, max_lines, true, tm, lines) && !lines.empty();
    if (shortened) {
        // What follows the last line is left out; the ellipsis says so.
        const double mark = tm.measure(kEllipsis, smaller).width;
        std::string& last = lines.back();
        if (tm.measure(last, smaller).width + mark > max_width)
            last = shorten_text(last, smaller, max_width - mark, tm);
        if (!last.ends_with(kEllipsis)) last += kEllipsis;
    }
    TextBlock block = block_of(std::move(lines), smaller, tm);
    block.shortened = shortened;
    return block;
}

void add_text_block(std::vector<SceneItem>& out, const TextBlock& block, Point anchor,
                    Color color, HAlign halign, VAlign valign, double rotation) {
    double sine = 0.0;
    double cosine = 1.0;
    if (rotation != 0.0) ckplots::math::sincos_deg(rotation, sine, cosine);
    const double count = static_cast<double>(block.lines.size());
    const double first = valign == VAlign::Bottom   ? -(count - 1.0)
                         : valign == VAlign::Middle ? -(count - 1.0) / 2.0
                                                    : 0.0;
    for (std::size_t i = 0; i < block.lines.size(); ++i) {
        // Down the block is along the rotated text's own vertical.
        const double down = (first + static_cast<double>(i)) * block.line_height;
        TextItem line;
        line.pos = down == 0.0 ? anchor : Point{anchor.x - sine * down, anchor.y + cosine * down};
        line.text = block.lines[i];
        line.font = block.font;
        line.color = color;
        line.halign = halign;
        line.valign = valign;
        line.rotation = rotation;
        out.emplace_back(std::in_place_type<TextItem>, std::move(line));
    }
}

double centered_within(double center, double width, double lo, double hi) {
    if (width >= hi - lo) return (lo + hi) / 2.0;
    return std::clamp(center, lo + width / 2.0, hi - width / 2.0);
}

double Heading::height() const {
    return title.height + (title.empty() || subtitle.empty() ? 0.0 : kHeadingGap) +
           subtitle.height;
}

Heading fit_heading(const std::string& title, const std::string& subtitle, double cell_width,
                    const Theme& theme, const TextMeasurer& tm) {
    const double room = std::max(1.0, cell_width - 2.0 * theme.padding);
    return {fit_text(title, theme.title_font(), room, kHeadingLines, tm),
            fit_text(subtitle, theme.subtitle_font(), room, kHeadingLines, tm)};
}

void add_heading(std::vector<SceneItem>& out, const Heading& heading, double center_x,
                 const RectF& cell, const Theme& theme) {
    const double lo = cell.x + theme.padding;
    const double hi = cell.x + cell.w - theme.padding;
    double y = cell.y + theme.padding;
    if (!heading.title.empty()) {
        add_text_block(out, heading.title,
                       {centered_within(center_x, heading.title.width, lo, hi), y},
                       theme.text_color, HAlign::Center, VAlign::Top);
        y += heading.title.height + kHeadingGap;
    }
    if (!heading.subtitle.empty())
        add_text_block(out, heading.subtitle,
                       {centered_within(center_x, heading.subtitle.width, lo, hi), y},
                       theme.muted_text_color, HAlign::Center, VAlign::Top);
}

} // namespace cplot::detail
