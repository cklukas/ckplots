// ckplots cplot — a label broken into lines that fit (internal)
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Titles, subtitles, axis labels and legend entries are whatever the author
// wrote, and the canvas is as wide as it is. Every place that reserves room
// for such a text and every place that draws it goes through fit_text(), so
// the room and the text always agree.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "cplot/scene.hpp"
#include "cplot/text.hpp"

namespace cplot::detail {

struct TextBlock {
    std::vector<std::string> lines; ///< empty for an empty text
    Font font;                      ///< the given font, smaller when it had to shrink
    double line_height = 0.0;
    double width = 0.0;  ///< of the widest line
    double height = 0.0; ///< of all lines together
    bool shortened = false; ///< whether it ends in an ellipsis for want of room

    bool empty() const { return lines.empty(); }
};

/// How many lines a heading or label may take before it is made smaller.
inline constexpr std::size_t kHeadingLines = 3;
inline constexpr std::size_t kAxisLabelLines = 2;
inline constexpr std::size_t kLegendLines = 2;

/// `text` in at most `max_lines` lines no wider than `max_width`.
///
/// A text that fits stays one line in the given font. Otherwise it is broken
/// between words; when that takes too many lines the font shrinks, to 70 % at
/// the least; then words are broken too, and what is still too long ends in
/// an ellipsis. A newline in the text always ends a line.
TextBlock fit_text(const std::string& text, const Font& font, double max_width,
                   std::size_t max_lines, const TextMeasurer& tm);

/// `text` cut to `max_width` and marked with an ellipsis when it is longer.
std::string shorten_text(const std::string& text, const Font& font, double max_width,
                         const TextMeasurer& tm);

/// Draw the block's lines. `anchor`, `halign` and `valign` place the block as
/// they would place a single TextItem; `rotation` turns it about the anchor.
void add_text_block(std::vector<SceneItem>& out, const TextBlock& block, Point anchor,
                    Color color, HAlign halign, VAlign valign, double rotation = 0.0);

/// The position nearest to `center` at which something `width` wide stays
/// inside [lo, hi]; the middle of the range when it is wider than that.
double centered_within(double center, double width, double lo, double hi);

/// A chart's title and, 3 px below it, its subtitle, at the top of `cell`.
struct Heading {
    TextBlock title;
    TextBlock subtitle;

    bool empty() const { return title.empty() && subtitle.empty(); }
    /// The height of both, without any gap to what follows.
    double height() const;
};

Heading fit_heading(const std::string& title, const std::string& subtitle, double cell_width,
                    const Theme& theme, const TextMeasurer& tm);

/// Draw the heading centred on `center_x`, moved only as far as the edges of
/// `cell` ask for.
void add_heading(std::vector<SceneItem>& out, const Heading& heading, double center_x,
                 const RectF& cell, const Theme& theme);

} // namespace cplot::detail
