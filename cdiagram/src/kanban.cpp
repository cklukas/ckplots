// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Kanban board (`kanban`): columns (the least indented lines), each with a
// stack of cards (the lines indented under it). A card shows its text and,
// from `@{ … }`, its ticket, the person it is assigned to and its priority.
// Pure geometry.

#include <algorithm>
#include <cstddef>
#include <exception>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>
#include <cworks/yaml.hpp>

#include "builders.hpp"
#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "links.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

constexpr const char* kType = "kanban";

struct Card {
    std::string id;
    std::string text; ///< source text of the label
    std::string assigned;
    std::string ticket;
    std::string priority;
    std::size_t line = 0;
};

struct Column {
    std::string key; ///< the statement as written, which an editor finds it by
    std::string title;
    std::vector<Card> cards;
    std::size_t line = 0;
};

struct Board {
    std::vector<Column> columns;
    LinkTable links;  ///< card id or label -> hyperlink (click …)
};

/// `id[Label]`, `[Label]` or `id(Label)`: the id and the label. A text without
/// brackets is both.
std::pair<std::string, std::string> split_node(const std::string& text) {
    const std::size_t open = text.find_first_of("[(\"");
    if (open != std::string::npos && text[open] != '"') {
        const char close = text[open] == '[' ? ']' : ')';
        const std::size_t end = text.rfind(close);
        if (end != std::string::npos && end > open)
            return {cworks::trim(text.substr(0, open)),
                    cworks::trim(text.substr(open + 1, end - open - 1))};
    }
    return {text, text};
}

/// The colour that stands for a priority, or nothing for a word that is none.
std::optional<Color> priority_color(const std::string& priority, const DiagramStyle& sty) {
    static constexpr const char* kNames[] = {"Very High", "High", "Medium", "Low", "Very Low"};
    for (std::size_t i = 0; i < std::size(kNames); ++i)
        // The scores of a journey run from bad to good in the same five steps.
        if (priority == kNames[i]) return sty.score_scale[i];
    return std::nullopt;
}

/// The settings in `@{ … }` of a card.
void read_settings(const std::string& settings, Card& card, const RenderOptions& options,
                   const DiagramStyle& sty) {
    cworks::YamlNode parsed;
    try {
        parsed = cworks::parse_yaml(settings);
    } catch (const std::exception&) {
        parsed = cworks::YamlNode{};
    }
    const auto warn = [&](const std::string& what) {
        diagnose(options, cworks::Diagnostic::Severity::Warning, at_line(kType, card.line, what));
    };
    if (!parsed.is_map()) {
        warn("the settings '@" + excerpt(settings) + "' are not { key: value } (ignored)");
        return;
    }
    for (const auto& entry : parsed.map) {
        const std::string& value = entry.second.scalar;
        if (!entry.second.is_scalar())
            warn("the setting '" + excerpt(entry.first) + "' has no single value (ignored)");
        else if (entry.first == "assigned")
            card.assigned = value;
        else if (entry.first == "ticket")
            card.ticket = value;
        else if (entry.first == "label")
            card.text = value;
        else if (entry.first == "priority") {
            card.priority = value;
            if (!priority_color(value, sty))
                warn("'" + excerpt(value) +
                     "' is no priority: write Very High, High, Medium, Low or Very Low");
        } else {
            warn("the setting '" + excerpt(entry.first) + "' is not drawn");
        }
    }
}

Board parse_kanban(const Document& source, const RenderOptions& options, const DiagramStyle& sty) {
    static const std::vector<std::string> kKnown = {"click"};
    Board board;
    std::optional<std::size_t> base_indent;
    for_each_statement(source, options, kKnown, [&](const SourceLine& line) {
        if (read_click_statement(line, options, kType, board.links)) return true;
        const std::size_t settings = line.text.find("@{");
        const std::string node = cworks::trim(line.text.substr(0, settings));
        // Settings without a card belong to nothing.
        if (node.empty()) return false;
        if (!base_indent) base_indent = line.indent;
        auto [id, text] = split_node(node);
        const bool is_column = line.indent <= *base_indent || board.columns.empty();
        if (is_column) {
            if (line.indent < *base_indent)
                diagnose(options, cworks::Diagnostic::Severity::Warning,
                         at_line(kType, line.number,
                                 "'" + excerpt(text) + "' stands left of the first column (drawn "
                                     "as a column; Mermaid refuses it)"));
            board.columns.push_back({line.text, std::move(text), {}, line.number});
            if (settings != std::string::npos)
                diagnose_unsupported(options, kType, line.number, "@{…}",
                                     "a column has no ticket, priority or assignee");
            return true;
        }
        Card card;
        card.id = std::move(id);
        card.text = std::move(text);
        card.line = line.number;
        if (settings != std::string::npos)
            read_settings(line.text.substr(settings + 1), card, options, sty);
        board.columns.back().cards.push_back(std::move(card));
        return true;
    });
    if (board.columns.empty()) throw Error(cworks::validation_failed("kanban: no columns"));
    return board;
}

} // namespace

cplot::Scene build_kanban(const Document& source, const RenderOptions& options) {
    const cplot::Theme& theme = options.theme;
    const DiagramStyle sty = style_for(options);
    const FrontMatter matter(source, options, kType);
    const Board board = parse_kanban(source, options, sty);
    const std::string ticket_url = matter.text("ticketBaseUrl").value_or("");

    const Font font = theme.base_font();
    const Font small = font.with_size(font.size - 1.0);
    const Font header_font = font.with_weight(cplot::FontWeight::Bold);
    const double margin = 20.0;
    const double column_gap = 16.0, card_gap = 8.0, pad = 10.0;
    const double column_w = std::max(80.0, matter.wrap_width("sectionWidth", 200.0));
    const double card_w = column_w - 2.0 * pad;
    const double text_w = card_w - 2.0 * pad;

    /// A card measured: its text, and a row under it for the settings.
    struct Placed {
        Label text;
        Label ticket;
        Label assigned;
        bool stacked = false; ///< the two do not fit beside each other
        double row_h = 0.0;
        double h = 0.0;
    };
    const auto label = [&](const std::string& text, std::size_t line, const Font& face, double w) {
        return make_label(text, {&options, kType, line}, {face, w, LongWords::Break, 0.0});
    };
    std::vector<Label> titles;
    std::vector<std::vector<Placed>> cards;
    double header_h = 0.0, stack_h = 0.0;
    for (const Column& column : board.columns) {
        titles.push_back(label(column.title, column.line, header_font, text_w));
        header_h = std::max(header_h, titles.back().height() + 12.0);
        cards.emplace_back();
        double h = 0.0;
        for (const Card& card : column.cards) {
            Placed placed;
            placed.text = label(card.text, card.line, font, text_w);
            placed.ticket = label(card.ticket, card.line, small, text_w);
            placed.assigned = label(card.assigned, card.line, small, text_w);
            const double beside = placed.ticket.width() + placed.assigned.width() + 8.0;
            placed.stacked = !placed.ticket.empty() && !placed.assigned.empty() && beside > text_w;
            placed.row_h = placed.stacked
                               ? placed.ticket.height() + placed.assigned.height()
                               : std::max(placed.ticket.height(), placed.assigned.height());
            placed.h = placed.text.height() + placed.row_h + (placed.row_h > 0.0 ? 4.0 : 0.0) +
                       2.0 * pad;
            h += placed.h + card_gap;
            cards.back().push_back(std::move(placed));
        }
        stack_h = std::max(stack_h, h);
    }

    Canvas canvas;
    canvas.background = sty.page;
    const double count = static_cast<double>(board.columns.size());
    canvas.width = 2.0 * margin + count * column_w + (count - 1.0) * column_gap;
    canvas.height = margin + header_h + 10.0 + stack_h + margin;

    // Cards are counted across all columns, in the order of the source.
    std::size_t ordinal = 0;
    for (std::size_t c = 0; c < board.columns.size(); ++c) {
        const Column& column = board.columns[c];
        const Color color = sty.series(c);
        const double x = margin + static_cast<double>(c) * (column_w + column_gap);
        ShapeStyle lane;
        lane.fill = sty.grid.with_alpha(0.06);
        const RectF lane_box{x, margin, column_w, canvas.height - 2.0 * margin};
        canvas.rounded_rect(lane_box, 8.0, lane);
        // A column is a container, so it is reported before the cards it
        // contains. Scene-map hit testing can then favour a card over its
        // lane while clicks on the header or unused lane area select the
        // Column itself.
        if (options.regions != nullptr)
            options.regions->push_back(
                {column.key, 2 /* HitRole::Group */, lane_box, {}, {}, {}, column.line});
        ShapeStyle header;
        header.fill = color.with_alpha(0.85);
        canvas.rounded_rect(RectF{x, margin, column_w, header_h}, 8.0, header);
        titles[c].draw(canvas, {x + column_w / 2.0, margin + header_h / 2.0},
                       text_on(cplot::composite(*header.fill, sty.label_mask), sty));

        double y = margin + header_h + 10.0;
        for (std::size_t i = 0; i < column.cards.size(); ++i) {
            const Card& card = column.cards[i];
            const Placed& placed = cards[c][i];
            const RectF box{x + pad, y, card_w, placed.h};
            ShapeStyle frame;
            frame.fill = sty.entity_fill;
            frame.stroke = color;
            frame.stroke_width = 1.0;
            canvas.rounded_rect(box, 5.0, frame);
            if (const std::optional<Color> priority = priority_color(card.priority, sty)) {
                ShapeStyle bar;
                bar.stroke = *priority;
                bar.stroke_width = 4.0;
                bar.cap = cplot::LineCap::Round;
                canvas.line({box.x + 4.0, box.y + 7.0}, {box.x + 4.0, box.y + box.h - 7.0}, bar);
            }
            if (options.regions != nullptr)
                options.regions->push_back(
                    {"#" + std::to_string(ordinal++), 0 /* HitRole::Node */, box, {}, {}, {}, card.line});
            const double middle = box.x + box.w / 2.0;
            placed.text.draw(canvas, {middle, box.y + pad}, sty.text, HAlign::Center, VAlign::Top);
            if (const LinkDirective* link =
                    find_link(board.links, {card.id, card.text, placed.text.text()}))
                canvas.add_link(box, link->href, link->title, link->target);
            const double bottom = box.y + box.h - pad;
            if (!placed.ticket.empty()) {
                const Point at{box.x + pad, bottom - (placed.stacked ? placed.assigned.height() : 0.0)};
                placed.ticket.draw(canvas, at, sty.muted, HAlign::Left, VAlign::Bottom);
                // The link of the ticket lies over that of the card.
                if (!ticket_url.empty()) {
                    std::string address = ticket_url;
                    constexpr std::string_view kPlace = "#TICKET#";
                    if (const std::size_t place = address.find(kPlace); place != std::string::npos)
                        address.replace(place, kPlace.size(), card.ticket);
                    else
                        address += card.ticket;
                    canvas.add_link(placed.ticket.bounds(at, HAlign::Left, VAlign::Bottom), address);
                }
            }
            placed.assigned.draw(canvas, {box.x + box.w - pad, bottom}, sty.muted, HAlign::Right,
                                 VAlign::Bottom);
            y += placed.h + card_gap;
        }
    }
    return canvas.bake();
}

} // namespace cdiagram::detail
