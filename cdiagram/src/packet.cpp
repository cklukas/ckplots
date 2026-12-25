// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Packet diagram (`packet`): named bit fields laid out in rows of 32 bits,
// a field that crosses the end of a row going on in the next. Pure geometry,
// deterministic.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <cworks/app_error.hpp>
#include <cworks/format.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

constexpr const char* kType = "packet";
constexpr int kLastBit = 65535;
constexpr double kLabelPad = 12.0;
/// Bytes of a field's name. A longer text describes the field.
constexpr std::size_t kLongestName = 200;

struct Field {
    int start = 0;
    int end = 0;
    RichText label;
    std::size_t line = 0;
};

/// The bits a field takes in one row.
struct Piece {
    std::size_t field = 0;
    int row = 0;
    int first = 0; ///< columns of the row
    int last = 0;
    int bits() const { return last - first + 1; }
};

/// `0-15`, `106` or `+16`; the last one begins where the field before ended.
std::optional<std::pair<std::int64_t, std::int64_t>> read_range(const std::string& text,
                                                                 std::int64_t next) {
    std::int64_t first = 0, last = 0;
    if (text.starts_with('+')) {
        std::int64_t count = 0;
        if (!cworks::parse_int(cworks::trim(text.substr(1)), count) || count < 1) return std::nullopt;
        if (count > kLastBit + 1) count = kLastBit + 2;
        return std::pair{next, next + count - 1};
    }
    const std::size_t dash = text.find('-');
    if (!cworks::parse_int(cworks::trim(text.substr(0, dash)), first)) return std::nullopt;
    last = first;
    if (dash != std::string::npos && !cworks::parse_int(cworks::trim(text.substr(dash + 1)), last))
        return std::nullopt;
    // A range is written upwards: 7-0 names no bits.
    if (first < 0 || last < first) return std::nullopt;
    return std::pair{first, last};
}

std::vector<Field> parse_packet(const Document& source, const RenderOptions& options) {
    static const std::vector<std::string> kKnown = {"title"};
    std::vector<Field> fields;
    std::vector<bool> taken;
    std::int64_t next = 0;
    for_each_statement(source, options, kKnown, [&](const SourceLine& line) {
        const std::size_t colon = line.text.find(':');
        if (colon == std::string::npos) return false;
        const std::string bits = cworks::trim(line.text.substr(0, colon));
        const auto range = read_range(bits, next);
        if (!range) {
            if (bits.empty() || bits.find_first_not_of("0123456789+- \t") != std::string::npos)
                return false;
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(kType, line.number,
                             "'" + excerpt(bits) + "' names no bits: write the first and the last "
                                 "one, or + and their number (ignored)"));
            return true;
        }
        const auto [first, last] = *range;
        if (last > kLastBit)
            throw Error(cworks::validation_failed(
                at_line(kType, line.number, "bit positions must not exceed 65535")));
        const auto from = static_cast<std::size_t>(first), to = static_cast<std::size_t>(last);
        const std::int64_t follows = next;
        if (taken.size() <= to) taken.resize(to + 1, false);
        for (std::size_t bit = from; bit <= to; ++bit)
            if (taken[bit]) {
                diagnose(options, cworks::Diagnostic::Severity::Warning,
                         at_line(kType, line.number,
                                 "'" + excerpt(line.text) + "' uses bit " + std::to_string(bit) +
                                     ", which a field above already has (ignored)"));
                return true;
            }
        if (first != follows)
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(kType, line.number,
                             "'" + excerpt(line.text) + "' begins at bit " + std::to_string(first) +
                                 (fields.empty() ? ", not at bit 0"
                                                 : ", not at bit " + std::to_string(follows) +
                                                       ", behind the field above") +
                                 " (drawn as written; Mermaid refuses it)"));
        std::fill(taken.begin() + first, taken.begin() + last + 1, true);
        next = last + 1;
        fields.push_back({static_cast<int>(first), static_cast<int>(last),
                          parse_label(cworks::trim(line.text.substr(colon + 1)),
                                      {&options, kType, line.number}),
                          line.number});
        return true;
    });
    if (fields.empty()) throw Error(cworks::validation_failed("packet: no fields"));
    return fields;
}

/// Width of the longest word: what a label needs at least.
double widest_word(const RichText& text, const Font& font) {
    double width = 0.0;
    const std::string plain = text.plain();
    for (std::size_t at = 0; at < plain.size();) {
        const std::size_t end = std::min(plain.find(' ', at), plain.size());
        width = std::max(width, text_width(std::string_view(plain).substr(at, end - at), font));
        at = end + 1;
    }
    return width;
}

} // namespace

cplot::Scene build_packet(const Document& source, const RenderOptions& options) {
    const FrontMatter matter(source, options, kType);
    const cplot::Theme& theme = options.theme;
    const DiagramStyle sty = style_for(options);
    const std::vector<Field> fields = parse_packet(source, options);

    // Mermaid packet configuration; each key feeds the constant it names.
    const double configured_bits = matter.number("bitsPerRow").value_or(32.0);
    if (!(configured_bits >= 1 && configured_bits <= 1024))
        throw Error(cworks::validation_failed("packet: bitsPerRow must be between 1 and 1024"));
    const int bits_per_row = static_cast<int>(configured_bits);
    const bool show_bits = matter.boolean("showBits").value_or(true);
    bool highest_first = false;
    if (const std::optional<std::string> order = matter.text("bitOrder")) {
        highest_first = *order == "descending";
        if (!highest_first && *order != "ascending")
            diagnose_unsupported(options, kType, 1, "bitOrder: " + *order,
                                 "expects ascending or descending");
    }

    std::vector<Piece> pieces;
    int rows = 0;
    for (std::size_t i = 0; i < fields.size(); ++i)
        for (int row = fields[i].start / bits_per_row; row <= fields[i].end / bits_per_row; ++row) {
            const int offset = row * bits_per_row;
            pieces.push_back({i, row, std::max(fields[i].start, offset) - offset,
                              std::min(fields[i].end, offset + bits_per_row - 1) - offset});
            rows = std::max(rows, row + 1);
        }
    if (rows > 1024) throw Error(cworks::validation_failed("packet: exceeds 1024 rows"));

    const Font font = theme.base_font();
    const Font small = font.with_size(font.size - 2.0);
    const double margin = 22.0;
    const double row_gap = show_bits ? 20.0 : 8.0;  // room for bit-number labels

    // A bit is 17 px wide, and all bits are wider together where a word would
    // not fit its field, up to twice that and a bit more: 32 of them make a
    // wide picture. A name that would need more stands upright instead. Labels
    // of several words wrap, and the rows are as high as the tallest needs.
    constexpr double kWidestBit = 36.0;
    const double bit_width = std::max(4.0, matter.length("bitWidth").value_or(17.0));
    double cell_w = bit_width;
    std::vector<int> widest(fields.size(), 0); ///< bits of each field's longest piece
    for (const Piece& piece : pieces)
        widest[piece.field] = std::max(widest[piece.field], piece.bits());
    std::vector<double> words(fields.size());
    std::vector<bool> is_description(fields.size());
    for (std::size_t i = 0; i < fields.size(); ++i) {
        words[i] = widest_word(fields[i].label, font);
        is_description[i] = fields[i].label.plain().size() > kLongestName;
        const double level = (words[i] + kLabelPad) / widest[i];
        const double turned = (Label(fields[i].label, LabelStyle{font}).height() + 2.0) / widest[i];
        cell_w = std::max(cell_w, level <= std::max(kWidestBit, bit_width) ? level : turned);
    }

    // Every piece shows its field's name, as far as it has room for it; at
    // least the longest one has. A text that is no name but a description
    // stands there once: repeated in each of a thousand rows it would be the
    // most of the picture.
    double row_h = std::max(16.0, matter.length("rowHeight").value_or(34.0));
    struct Name {
        Label label;
        bool upright = false;
    };
    std::vector<Name> names;
    // The pieces of one length share their field's name, laid out once: a
    // field has three lengths at most, however many rows it covers.
    std::map<std::pair<std::size_t, int>, std::size_t> laid_out;
    std::vector<std::size_t> name_of(pieces.size());
    std::vector<bool> described(fields.size(), false);
    names.emplace_back(); // no name
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const Piece& piece = pieces[i];
        const RichText& written = fields[piece.field].label;
        const bool longest = piece.bits() == widest[piece.field];
        if (is_description[piece.field]) {
            if (!longest || described[piece.field]) continue;
            described[piece.field] = true;
        }
        const auto [known, fresh] = laid_out.try_emplace({piece.field, piece.bits()}, names.size());
        name_of[i] = known->second;
        if (!fresh) continue;
        Name& name = names.emplace_back();
        const double room = piece.bits() * cell_w - kLabelPad / 2.0;
        if (words[piece.field] > room) {
            if (!longest) continue;
            Label turned(written, LabelStyle{font});
            if (turned.height() <= piece.bits() * cell_w) {
                row_h = std::max(row_h, turned.width() + 12.0);
                name = {std::move(turned), true};
                continue;
            }
        }
        name.label = Label(written, LabelStyle{font, std::max(room, 1.0), LongWords::Break, 0.0});
        row_h = std::max(row_h, name.label.height() + 10.0);
    }

    Canvas canvas;
    canvas.background = sty.page;
    canvas.width = margin * 2.0 + bits_per_row * cell_w;
    canvas.height = margin * 2.0 + rows * (row_h + row_gap);

    std::vector<std::optional<RectF>> bounds(fields.size());
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const Piece& piece = pieces[i];
        const int column = highest_first ? bits_per_row - 1 - piece.last : piece.first;
        const RectF box{margin + column * cell_w,
                        margin + row_gap + piece.row * (row_h + row_gap),
                        piece.bits() * cell_w, row_h};
        const Color col = sty.series(piece.field);
        ShapeStyle cell;
        cell.fill = col.with_alpha(0.18);
        cell.stroke = col;
        cell.stroke_width = 1.0;
        canvas.rect(box, cell);
        const Name& name = names[name_of[i]];
        name.label.draw(canvas, {box.x + box.w / 2.0, box.y + row_h / 2.0}, sty.text,
                        HAlign::Center, VAlign::Middle, name.upright ? -90.0 : 0.0);
        std::optional<RectF>& all = bounds[piece.field];
        if (all) {
            const double x = std::min(all->x, box.x);
            all = RectF{x, all->y, std::max(all->x + all->w, box.x + box.w) - x,
                        box.y + box.h - all->y};
        } else {
            all = box;
        }
        // Bit indices above both ends, or in the middle of a single bit.
        if (!show_bits) continue;
        int left = piece.row * bits_per_row + piece.first;
        int right = piece.row * bits_per_row + piece.last;
        if (highest_first) std::swap(left, right);
        const std::string first = cworks::format_int(left), last = cworks::format_int(right);
        const double y = box.y - 3.0;
        if (left == right ||
            text_width(first, small) + text_width(last, small) + 6.0 > box.w) {
            canvas.text({box.x + box.w / 2.0, y}, left == right ? first : first + "–" + last, small,
                        sty.muted, HAlign::Center, VAlign::Bottom);
        } else {
            canvas.text({box.x + 2.0, y}, first, small, sty.muted, HAlign::Left, VAlign::Bottom);
            canvas.text({box.x + box.w - 2.0, y}, last, small, sty.muted, HAlign::Right,
                        VAlign::Bottom);
        }
    }
    if (options.regions != nullptr)
        for (std::size_t i = 0; i < fields.size(); ++i)
            options.regions->push_back({"#" + std::to_string(i), 0 /* HitRole::Node */, *bounds[i],
                                        {}, {}, {}, fields[i].line});
    return canvas.bake();
}

} // namespace cdiagram::detail
