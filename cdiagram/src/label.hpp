// ckplots cdiagram — label text: from what the author wrote to what is drawn
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: every piece of text in a diagram goes through this module — node
// and edge labels, titles, messages, notes, section names, legend entries.
// Mermaid text is not plain text: `<br/>`, `\n` and a real line end inside
// quotes start a new line, `&amp;`, `#quot;`, `#35;` and `#9829;` are
// characters, `<b>`, `<i>` and a few more tags set the style, and a label
// written "`…`" is Markdown. A parser that prints its text as it stands shows
// all of that literally, so no parser prints text: it keeps the source text,
// and the layout does three steps with it.
//
//   1. parse_label   source text      → RichText (lines of styled runs)
//   2. Label         RichText + font  → measured and, on request, wrapped lines
//   3. Label::draw   Label + anchor   → Canvas items
//
// Usage, for a node whose text wraps at 200 px:
//
//     const LabelSite site{&options, "flowchart", node.line};
//     const Label label(parse_label(node.text, site), {font, 200.0});
//     const double box_w = label.width() + 2.0 * pad;
//     ...
//     label.draw(canvas, center, style.text, HAlign::Center, VAlign::Middle);
//
// Everything is deterministic (compiled-in metrics), linear in the length of
// the text, and safe for any UTF-8.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "canvas.hpp"
#include "cdiagram/render.hpp"

namespace cdiagram::detail {

/// Where a label stands in the source, for the diagnostics its text causes
/// (an HTML tag that is not drawn, an icon, a formula). `options` may be null:
/// then nothing is reported.
struct LabelSite {
    const RenderOptions* options = nullptr;
    std::string_view type; ///< the diagram type as messages name it
    std::size_t line = 0;  ///< 1-based source line
};

/// How the text of one kind of label is written.
struct LabelSyntax {
    /// One pair of double quotes around the whole text belongs to the
    /// notation (`A["text"]`), not to the text. Off where Mermaid shows the
    /// quotes: sequence messages, notes, timeline events.
    bool quotes = true;
    /// A text in backticks inside those quotes is a Markdown string:
    /// "`**bold** and _italic_`".
    bool markdown = true;
};

/// The syntax of free text that runs to the end of the line, where quotes and
/// backticks are ordinary characters.
constexpr LabelSyntax kFreeText{false, false};

enum class Script { None, Sub, Super };

/// The style of one run, on top of the label's own font and colour.
struct RunStyle {
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strike = false;
    bool code = false; ///< set in a fixed-width face
    Script script = Script::None;
    std::optional<Color> color{};

    friend bool operator==(const RunStyle&, const RunStyle&) = default;
};

/// A stretch of text in one style.
struct TextRun {
    std::string text;
    RunStyle style{};
};

/// The runs of one line, neighbours always in different styles. A line
/// without text has no runs.
using RichLine = std::vector<TextRun>;

/// A label's text as the reader sees it: decoded, split at its line breaks,
/// not yet measured.
struct RichText {
    std::vector<RichLine> lines{};

    /// True when no line has any text.
    bool empty() const;
    /// The characters without their styles, the lines joined with
    /// `separator`: for the document's title, a tooltip or a lookup key.
    std::string plain(std::string_view separator = " ") const;
};

/// Read a label. Line breaks are `<br>` in its spellings, a literal `\n` and
/// a line end; runs of spaces become one, and each line is trimmed. Entities
/// are written `&name;`, `&#n;`, `&#xh;`, `#name;` or `#n;`; an unknown one
/// stays as it is. The tags b, strong, i, em, u, ins, s, strike, del, sub,
/// sup, code, br, span and font set the style; any other HTML element loses
/// its tags with a warning and keeps its text; `<` before anything that is
/// not HTML — `List<String>` — is a character.
RichText parse_label(std::string_view source, const LabelSite& site, LabelSyntax syntax = {});

/// Text taken exactly as it is, split at line ends only: for numbers and
/// words the library writes itself.
RichText literal_label(std::string_view text);

/// parse_label(…).plain(): the text for a place that takes characters only
/// (a chart axis, the document's title). `separator` stands for a line break.
std::string plain_text(std::string_view source, const LabelSite& site, LabelSyntax syntax = {},
                       std::string_view separator = " ");

/// What to do with a word that is wider than the line it has to fit.
enum class LongWords {
    /// Keep it whole and let the label grow, as a Mermaid node does — up to
    /// three times the wrap width, where it is broken after all.
    Keep,
    /// Break it at the wrap width: for a column or a card of fixed width.
    Break,
};

/// How a RichText is set.
struct LabelStyle {
    Font font{};
    double wrap_width = 0.0;  ///< longest line in px; 0 = only the breaks in the text
    LongWords long_words = LongWords::Keep;
    double line_height = 0.0; ///< px from line to line; 0 = 1.35 × the font size
    double longest_word = 0.0; ///< how wide Keep lets a word be; 0 = three times wrap_width
};

/// A measured label, ready to draw.
class Label {
public:
    Label() = default;
    Label(const RichText& text, LabelStyle style);

    bool empty() const { return lines_.empty(); }
    /// Width of the widest line, and height of all of them (lines × line
    /// height). Both are 0 for an empty label.
    double width() const { return width_; }
    double height() const {
        return static_cast<double>(lines_.size()) * line_height_;
    }
    double line_height() const { return line_height_; }
    std::size_t line_count() const { return lines_.size(); }
    /// How many pieces of text it is drawn as: in every line, one for each
    /// change of the font or the colour.
    std::size_t run_count() const;
    /// The text as it is set, one string per line.
    std::vector<std::string> line_texts() const;
    /// The characters of the label with its lines joined by a space.
    std::string text() const;

    /// Draw the block so that the point of it that `halign` and `valign` name
    /// lies on `anchor`; VAlign::Baseline is the first line's baseline.
    /// `rotation` turns the whole block around the anchor, in degrees
    /// clockwise.
    void draw(Canvas& canvas, Point anchor, Color color, HAlign halign = HAlign::Center,
              VAlign valign = VAlign::Middle, double rotation = 0.0) const;
    /// The same over other geometry: a backdrop in `mask` at 75 % opacity
    /// first, one for the whole block (see Canvas::masked_text).
    void draw_masked(Canvas& canvas, Point anchor, Color color, Color mask,
                     HAlign halign = HAlign::Center, VAlign valign = VAlign::Middle) const;
    /// The rectangle the text covers when it is drawn at `anchor` unrotated.
    RectF bounds(Point anchor, HAlign halign = HAlign::Center,
                 VAlign valign = VAlign::Middle) const;

private:
    struct Line {
        RichLine runs;
        std::vector<double> widths; ///< of each run
        double width = 0.0;
    };

    double top_of(Point anchor, VAlign valign) const;

    std::vector<Line> lines_;
    Font font_{};
    double line_height_ = 0.0;
    double width_ = 0.0;
};

/// parse_label and Label in one step.
Label make_label(std::string_view source, const LabelSite& site, LabelStyle style,
                 LabelSyntax syntax = {});

} // namespace cdiagram::detail
