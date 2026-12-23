// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The grammar of block diagrams. A line holds any number of
//
//     a  b["Text"]:2  space:3  arrow<["Text"]>(right, down)
//     block:id:2 … end        block … end
//     a --> b -- "Text" --> c
//
// and `columns N`, `style`, `classDef`, `class` and `click` stand alone. A
// block is placed where it is named first; naming it again, as connections
// do, gives it no second place, but may give it its text and shape.

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "block_model.hpp"
#include "cdiagram/error.hpp"
#include "cursor.hpp"
#include "diagnostics.hpp"

namespace cdiagram::detail::block {

namespace {

constexpr int kMaxColumns = 1024;
constexpr std::size_t kMaxBlocks = 1024;
constexpr std::size_t kMaxEdges = 4096;
constexpr std::size_t kMaxDepth = 64;

struct Brackets {
    std::string_view open, close;
    flow::Shape shape;
};

/// The longer openings first, so that `((` is not read as `(`.
constexpr Brackets kBrackets[] = {
    {"(((", ")))", flow::Shape::DoubleCircle}, {"((", "))", flow::Shape::Circle},
    {"([", "])", flow::Shape::Stadium},        {"(-", "-)", flow::Shape::Ellipse},
    {"[[", "]]", flow::Shape::Subroutine},     {"[(", ")]", flow::Shape::Cylinder},
    {"{{", "}}", flow::Shape::Hexagon},        {"[", "]", flow::Shape::Rect},
    {"(", ")", flow::Shape::Rounded},          {"{", "}", flow::Shape::Diamond},
    {">", "]", flow::Shape::Odd},
};

class Parser {
public:
    Parser(const Document& document, const RenderOptions& options)
        : document_(document), options_(options) {
        Block whole;
        whole.kind = Kind::Composite;
        whole.parent = -1;
        model_.blocks.push_back(whole);
        open_.push_back(0);
    }

    Model run() {
        const std::vector<std::string> known = {"columns", "block", "space", "end",
                                                "style", "classDef", "class", "click"};
        for_each_statement(document_, options_, known,
                           [&](const SourceLine& statement) { return read(statement); });
        for (std::size_t i = 1; i < open_.size(); ++i)
            warn(block(open_[i]).line, "'block' has no 'end'");
        for (const auto& [ref, link] : model_.links)
            if (by_id_.count(ref) == 0) warn(link.line, "there is no block '" + ref + "' to link (ignored)");
        for (const auto& [id, line] : styled_)
            if (by_id_.count(id) == 0) warn(line, "there is no block '" + id + "' to style (ignored)");
        model_.sheet.report_undefined(options_, document_.type_name());
        return std::move(model_);
    }

private:
    Block& block(int i) { return model_.blocks[static_cast<std::size_t>(i)]; }

    void warn(std::size_t line, const std::string& what) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning, at_line(document_.type_name(), line, what));
    }

    bool read(const SourceLine& statement) {
        line_ = statement.number;
        if (read_click_statement(statement, options_, document_.type_name(), model_.links)) return true;
        if (parse_style_statement(statement.text, model_.sheet, options_, document_.type_name(), line_)) {
            note_styled(statement.text);
            return true;
        }
        Cursor cursor(statement.text);
        bool first = true;
        for (cursor.skip_blanks(); !cursor.at_end(); cursor.skip_blanks(), first = false) {
            if (cursor.take(";")) continue;
            const std::size_t from = cursor.position();
            if (read_item(cursor)) continue;
            if (first && cursor.position() == from) return false;
            warn(line_, "cannot read '" + excerpt(std::string(cursor.rest())) + "' (ignored)");
            return true;
        }
        return true;
    }

    /// Remember which blocks a `style` or `class` statement names: they may
    /// be declared later, and one that never is deserves a message.
    void note_styled(std::string_view statement) {
        for (const std::string_view keyword : {std::string_view("style"), std::string_view("class")}) {
            if (!starts_word(statement, keyword)) continue;
            Cursor cursor(statement);
            cursor.advance(keyword.size());
            cursor.skip_blanks();
            const std::string_view names = cursor.rest();
            for (const std::string& id : split_commas(names.substr(0, end_of_names(names))))
                styled_.push_back({id, line_});
        }
    }

    /// One of the things a line consists of. False when there is none here.
    bool read_item(Cursor& cursor) {
        if (cursor.take_word("columns")) {
            read_columns(cursor);
            return true;
        }
        if (cursor.take_word("end")) {
            if (open_.size() == 1) warn(line_, "'end' without a 'block' (ignored)");
            else open_.pop_back();
            return true;
        }
        if (cursor.take_word("space")) {
            Block space;
            space.kind = Kind::Space;
            space.span = read_span(cursor);
            (void)place(std::move(space));
            return true;
        }
        if (cursor.take_word("block")) {
            open_block(cursor);
            return true;
        }
        std::optional<int> from = read_block(cursor, false);
        if (!from) return false;
        // A chain of connections, if one follows.
        while (true) {
            const std::size_t here = cursor.position();
            cursor.skip_blanks();
            Edge edge;
            if (!read_link(cursor, edge)) {
                cursor.go(here);
                return true;
            }
            cursor.skip_blanks();
            const std::optional<int> to = read_block(cursor, true);
            if (!to) {
                warn(line_, "the connection from '" + block(*from).id + "' leads nowhere (not drawn)");
                return true;
            }
            edge.from = *from;
            edge.to = *to;
            edge.line = line_;
            if (model_.edges.size() == kMaxEdges)
                throw Error(cworks::validation_failed(
                    at_line(document_.type_name(), line_, "more than 4096 connections cannot be drawn")));
            model_.edges.push_back(std::move(edge));
            from = to;
        }
    }

    void read_columns(Cursor& cursor) {
        cursor.skip_blanks();
        const std::string value(cursor.take_name());
        Block& around = block(open_.back());
        const std::optional<int> count = whole_number(value);
        if (value == "auto" || (count && *count >= 1))
            columns_of_[open_.back()](options_, document_.type_name(), line_, "columns");
        if (value == "auto") {
            around.columns = 0;
        } else if (count && *count >= 1) {
            if (*count > kMaxColumns)
                throw Error(cworks::validation_failed("block: exceeds 1024 columns"));
            around.columns = *count;
        } else {
            warn(line_, "columns needs a number or 'auto', got '" + excerpt(value) + "' (ignored)");
        }
    }

    /// `:2`, the number of columns a block takes.
    int read_span(Cursor& cursor) {
        if (cursor.peek() != ':' || cursor.peek(1) == ':') return 1;
        cursor.advance();
        const std::string value(cursor.take_name());
        const std::optional<int> span = whole_number(value);
        if (!span || *span < 1) {
            warn(line_, "a width is a number of columns, got '" + excerpt(value) + "' (ignored)");
            return 1;
        }
        if (*span > kMaxColumns)
            throw Error(cworks::validation_failed("block: span exceeds 1024 columns"));
        return *span;
    }

    /// Give a block its place in the composite that is open.
    int place(Block made) {
        if (model_.blocks.size() > kMaxBlocks)
            throw Error(cworks::validation_failed(
                at_line(document_.type_name(), line_, "more than 1024 blocks cannot be drawn")));
        const int index = static_cast<int>(model_.blocks.size());
        made.parent = open_.back();
        made.line = line_;
        if (!made.id.empty()) by_id_.emplace(made.id, index);
        block(open_.back()).children.push_back(index);
        model_.blocks.push_back(std::move(made));
        return index;
    }

    /// `block` alone, or `block:id["Title"]:2`.
    void open_block(Cursor& cursor) {
        if (open_.size() > kMaxDepth)
            throw Error(cworks::validation_failed(
                at_line(document_.type_name(), line_, "blocks are nested deeper than 64")));
        Block made;
        made.kind = Kind::Composite;
        if (cursor.peek() == ':') {
            cursor.advance();
            made.id = std::string(take_id(cursor));
            if (made.id.empty()) warn(line_, "'block:' needs an id (ignored)");
            (void)read_shape(cursor, made);
            made.kind = Kind::Composite;
            read_classes(cursor, made.id);
            made.span = read_span(cursor);
        }
        if (!made.id.empty() && by_id_.count(made.id) != 0) {
            warn(line_, "the block '" + made.id + "' is already placed, so this one has no id");
            made.id.clear();
        }
        const int index = place(std::move(made));
        open_.push_back(index);
    }

    /// A block with everything that may follow its id.
    std::optional<int> read_block(Cursor& cursor, bool connected) {
        Block made;
        made.id = std::string(take_id(cursor));
        if (made.id.empty()) return std::nullopt;
        const bool described = read_shape(cursor, made);
        read_classes(cursor, made.id);
        const bool wide = cursor.peek() == ':';
        made.span = read_span(cursor);
        read_classes(cursor, made.id);
        const auto known = by_id_.find(made.id);
        if (known == by_id_.end()) {
            if (!described) made.label = made.id;
            return place(std::move(made));
        }
        Block& there = block(known->second);
        if (described && there.kind != Kind::Composite) {
            there.kind = made.kind;
            there.shape = made.shape;
            there.label = made.label;
            there.left = made.left;
            there.right = made.right;
            there.up = made.up;
            there.down = made.down;
        } else if (described) {
            there.label = made.label;
        }
        // In a connection a block is meant to be there already.
        if (wide || (!connected && !connection_follows(cursor)))
            warn(line_, "the block '" + made.id + "' already has its place in line " +
                            std::to_string(there.line) + " (kept that one)");
        return known->second;
    }

    static bool connection_follows(Cursor cursor) {
        cursor.skip_blanks();
        Edge edge;
        return read_link(cursor, edge);
    }

    static bool id_char(char c) {
        return !Cursor::blank(c) && c != '\0' &&
               std::string_view("()[]{}<>:;\"'`|~=&,-").find(c) == std::string_view::npos;
    }
    static std::string_view take_id(Cursor& cursor) {
        const std::size_t from = cursor.position();
        while (id_char(cursor.peek()) ||
               (cursor.position() > from && cursor.peek() == '-' && id_char(cursor.peek(1)) &&
                cursor.peek(1) != '.'))
            cursor.advance();
        return cursor.between(from, cursor.position());
    }

    void read_classes(Cursor& cursor, const std::string& id) {
        while (cursor.sees(":::")) {
            cursor.advance(3);
            const std::string name(cursor.take_name());
            if (name.empty()) warn(line_, "':::' needs the name of a class (ignored)");
            else if (!id.empty()) model_.sheet.assign(id, name, line_);
        }
    }

    /// The brackets behind an id, with the label in them.
    bool read_shape(Cursor& cursor, Block& made) {
        if (cursor.sees("<[")) {
            const auto label = cursor.take_enclosed("<[", "]>");
            if (!label) return unclosed(cursor, "<[", "]>");
            made.kind = Kind::Arrow;
            made.label = std::string(*label);
            read_directions(cursor, made);
            return true;
        }
        for (const Brackets& brackets : kBrackets) {
            if (!cursor.sees(brackets.open)) continue;
            const auto label = cursor.take_enclosed(brackets.open, brackets.close);
            if (!label) return unclosed(cursor, brackets.open, brackets.close);
            made.shape = brackets.shape;
            made.label = std::string(*label);
            if (brackets.open == "[") slant(made);
            return true;
        }
        return false;
    }

    /// `[/Text/]` and its three relatives: a box with a slash or a backslash
    /// at both of its ends has slanted sides.
    static void slant(Block& made) {
        const std::string& text = made.label;
        const auto slanted = [](char c) { return c == '/' || c == '\\'; };
        if (text.size() < 2 || !slanted(text.front()) || !slanted(text.back())) return;
        const bool slash = text.front() == '/';
        made.shape = text.front() == text.back() ? (slash ? flow::Shape::LeanRight : flow::Shape::LeanLeft)
                                                 : (slash ? flow::Shape::Trapezoid : flow::Shape::InvTrapezoid);
        made.label = text.substr(1, text.size() - 2);
    }

    /// The rest of the line belongs to a label without an end.
    bool unclosed(Cursor& cursor, std::string_view open, std::string_view close) {
        warn(line_, "'" + std::string(open) + "' has no closing '" + std::string(close) + "' (label ignored)");
        cursor.advance(cursor.rest().size());
        return false;
    }

    void read_directions(Cursor& cursor, Block& made) {
        const auto list = cursor.take_enclosed("(", ")");
        for (const std::string& name : split_commas(list ? *list : std::string_view())) {
            if (name == "left" || name == "x") made.left = true;
            if (name == "right" || name == "x") made.right = true;
            if (name == "up" || name == "y") made.up = true;
            if (name == "down" || name == "y") made.down = true;
            if (name != "left" && name != "right" && name != "up" && name != "down" && name != "x" && name != "y")
                warn(line_, "a block arrow points right, left, up, down, x or y, not '" + excerpt(name) +
                                "' (ignored)");
        }
        if (made.left || made.right || made.up || made.down) return;
        warn(line_, "the block arrow '" + made.id + "' has no direction (drawn to the right)");
        made.right = true;
    }

    static Marker marker_of(char c) {
        return c == '>' || c == '<' ? Marker::Arrow : c == 'o' ? Marker::Circle : c == 'x' ? Marker::Cross : Marker::None;
    }

    /// The end of a line in the stroke of `edge`: `-->`, `==o`, `.->`. The
    /// marker is taken with it. `least` is how many of its characters it has
    /// at least.
    static bool take_line_end(Cursor& cursor, Edge& edge, std::size_t least) {
        const char c = edge.stroke == Stroke::Thick ? '=' : edge.stroke == Stroke::Dotted ? '.' : '-';
        std::size_t count = 0;
        while (cursor.peek(count) == c) ++count;
        if (edge.stroke == Stroke::Dotted) {
            if (count == 0 || cursor.peek(count) != '-') return false;
            ++count;
            while (cursor.peek(count) == '-') ++count;
        }
        if (count < least) return false;
        const char next = cursor.peek(count);
        edge.end = next == '<' ? Marker::None : marker_of(next);
        cursor.advance(count + (edge.end == Marker::None ? 0 : 1));
        return true;
    }

    /// `-->`, `---`, `<-->`, `x--x`, `==>`, `-.->`, `~~~`, and with a label
    /// `-- "text" -->` or `-->|text|`.
    static bool read_link(Cursor& cursor, Edge& edge) {
        Cursor c = cursor;
        std::size_t tildes = 0;
        while (c.peek(tildes) == '~') ++tildes;
        if (tildes >= 3) {
            c.advance(tildes);
            edge.stroke = Stroke::Invisible;
            cursor = c;
            return true;
        }
        const auto line_at = [&](std::size_t ahead) {
            const char a = c.peek(ahead), b = c.peek(ahead + 1);
            return (a == '-' && (b == '-' || b == '.')) || (a == '=' && b == '=');
        };
        if (const char head = c.peek(); (head == '<' || head == 'x' || head == 'o') && line_at(1)) {
            edge.start = marker_of(head);
            c.advance();
        } else if (!line_at(0)) {
            return false;
        }
        edge.stroke = c.peek() == '=' ? Stroke::Thick : c.peek(1) == '.' ? Stroke::Dotted : Stroke::Normal;
        if (edge.stroke == Stroke::Dotted) c.advance();  // its first dash
        Cursor whole = c;
        const std::size_t closed = edge.stroke == Stroke::Dotted ? 2 : 3;
        bool ended = take_line_end(whole, edge, 2);
        // Two dashes without a marker only begin a line with a label in it.
        if (ended && edge.end == Marker::None && whole.position() - c.position() < closed) ended = false;
        if (ended) {
            c = whole;
            c.skip_blanks();
            if (c.peek() == '|') {
                if (const auto label = c.take_enclosed("|", "|")) edge.label = std::string(*label);
                whole = c;
            }
            cursor = whole;
            return true;
        }
        c.advance(edge.stroke == Stroke::Dotted ? 1 : 2);
        c.skip_blanks();
        const std::size_t from = c.position();
        if (c.peek() == '"' && !c.take_quoted()) return false;
        const char dash = edge.stroke == Stroke::Thick ? '=' : edge.stroke == Stroke::Dotted ? '.' : '-';
        for (; !c.at_end(); c.advance()) {
            const std::size_t to = c.position();
            // A run of dashes that is no end from its first one on is none from a later one.
            if (to > from && c.peek() == dash && c.previous() == dash) continue;
            Cursor end = c;
            if (!take_line_end(end, edge, 2)) continue;
            edge.label = cworks::trim(std::string(c.between(from, to)));
            cursor = end;
            return !edge.label.empty();
        }
        return false;
    }

    const Document& document_;
    const RenderOptions& options_;
    Model model_;
    std::map<std::string, int> by_id_;
    std::vector<std::pair<std::string, std::size_t>> styled_;  ///< named by style and class
    std::vector<int> open_;  ///< the composites around the line that is read
    std::map<int, OncePerDiagram> columns_of_;  ///< the `columns` lines of each composite
    std::size_t line_ = 0;
};

} // namespace

Model parse(const Document& document, const RenderOptions& options) {
    return Parser(document, options).run();
}

} // namespace cdiagram::detail::block
