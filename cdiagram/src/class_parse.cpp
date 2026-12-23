// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The statements of a class diagram, read along Mermaid's grammar:
//
//   NAME      word | word-word | word.word | `any text`, then ~T~, then :::style
//   relation  NAME ["card"] ARROW ["card"] NAME [: label]
//   ARROW     [END] (-- | ..) [END]       END  <| |> < > * o ()
//   class     class NAME [["label"]] [<<note>>] [{ members }]
//   member    NAME : member
//
// Everything a statement says goes into the model or into a warning.

#include "class_model.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <utility>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "statement_cursor.hpp"

namespace cdiagram::detail::uml {

namespace {

/// Frames deeper than this could not be told apart, and each costs a pass of
/// the layout.
constexpr std::size_t kDeepestSpace = 24;

const std::vector<std::string>& known_words() {
    static const std::vector<std::string> words = {
        "class", "classDef", "style",     "cssClass",  "callback", "link",
        "note",  "namespace", "direction", "click", "title", "accTitle", "accDescr"};
    return words;
}

bool word_byte(char c) { return StatementCursor::word_byte(c); }

/// A class name, bare or in backticks. A hyphen or a dot belongs to it where
/// it joins two words; where it begins a line (`A--B`, `A..B`) it does not.
std::optional<std::string> take_name(StatementCursor& cursor) {
    if (cursor.peek() == '`') {
        const std::size_t before = cursor.position();
        std::optional<std::string> name = cursor.take_quoted('`');
        if (name) *name = cworks::trim(*name);
        if (!name || name->empty()) {
            cursor.go(before);
            return std::nullopt;
        }
        return name;
    }
    std::string name;
    while (!cursor.at_end()) {
        std::size_t length = 0;
        if (word_byte(cursor.peek())) length = 1;
        else if (name.empty()) break;
        else if ((cursor.peek() == '-' || cursor.peek() == '.') && word_byte(cursor.peek(1))) length = 1;
        else if (cursor.sees("::") && word_byte(cursor.peek(2))) length = 2;
        if (length == 0) break;
        name += cursor.rest().substr(0, length);
        cursor.advance(length);
    }
    if (name.empty()) return std::nullopt;
    return name;
}

/// The name of a style class: `a-z`, digits, `_` and `-`.
std::string take_style_name(StatementCursor& cursor) {
    std::string name;
    while (!cursor.at_end() && (word_byte(cursor.peek()) || cursor.peek() == '-')) {
        name.push_back(cursor.peek());
        cursor.advance();
    }
    return name;
}

struct Arrow {
    std::optional<EndMark> from, to;  ///< nothing = the ring of a lollipop
    bool dashed = false;
    bool glued_o = false;  ///< `--oB`: the o was left to the name
};

/// One end of an arrow. Mermaid takes either spelling of a mark at either
/// end. False when no mark stands here.
bool take_mark(StatementCursor& cursor, std::optional<EndMark>& mark) {
    if (cursor.take("<|") || cursor.take("|>")) mark = EndMark::Triangle;
    else if (cursor.take("<") || cursor.take(">")) mark = EndMark::Arrow;
    else if (cursor.take("*")) mark = EndMark::DiamondFilled;
    else if (cursor.take("()")) mark = std::nullopt;
    else return false;
    return true;
}

std::optional<Arrow> take_arrow(StatementCursor& cursor) {
    Arrow arrow{EndMark::None, EndMark::None};
    const std::size_t begin = cursor.position();
    if (!take_mark(cursor, arrow.from) && cursor.take("o")) arrow.from = EndMark::DiamondHollow;
    cursor.skip_blanks();
    if (cursor.take("..")) arrow.dashed = true;
    else if (!cursor.take("--")) {
        cursor.go(begin);
        return std::nullopt;
    }
    // An `o` is a letter as well: it is a mark where it touches the line and
    // no name goes on behind it.
    if (cursor.peek() == 'o') {
        if (word_byte(cursor.peek(1))) {
            arrow.glued_o = true;
        } else {
            cursor.advance();
            arrow.to = EndMark::DiamondHollow;
        }
        return arrow;
    }
    cursor.skip_blanks();
    take_mark(cursor, arrow.to);
    return arrow;
}

class Parser {
public:
    Parser(const Document& document, const RenderOptions& options, bool nested)
        : document_(document), options_(options), nested_(nested) {}

    Model read() {
        const std::vector<SourceLine>& statements = document_.statements();
        for (std::size_t i = 1; i < statements.size(); ++i) {
            line_ = statements[i].number;
            // What follows a brace on the same line is a statement too.
            std::string_view text = statements[i].text;
            while (!text.empty()) text = trimmed(step(text));
        }
        finish();
        return std::move(model_);
    }

private:
    struct Reference {  ///< to an element that may be declared later
        std::string name;
        std::size_t line = 0;
        const char* what = "";
        std::optional<StyleProps> props{};
        StyleClassesPtr style_classes{};
        std::optional<LinkDirective> link{};
        std::optional<std::size_t> note{};
    };
    struct Endpoint {
        std::string name;
        std::string generic;
        std::vector<std::string> style_classes;
    };

    static std::string_view trimmed(std::string_view text) {
        while (!text.empty() && StatementCursor::blank(text.front())) text.remove_prefix(1);
        while (!text.empty() && StatementCursor::blank(text.back())) text.remove_suffix(1);
        return text;
    }

    void warn(std::size_t line, const std::string& what) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning,
                 at_line(document_.type_name(), line, what));
    }

    int space() const { return open_spaces_.empty() ? -1 : open_spaces_.back(); }

    std::size_t class_of(const std::string& name) {
        const auto [it, added] = by_name_.emplace(name, model_.classes.size());
        if (added) {
            Class one;
            one.name = name;
            one.line = line_;
            model_.classes.push_back(std::move(one));
        }
        Class& found = model_.classes[it->second];
        ++found.mentions;
        if (found.space < 0) found.space = space();
        return it->second;
    }

    Class& class_of(const Endpoint& end) {
        Class& found = model_.classes[class_of(end.name)];
        if (found.generic.empty()) found.generic = end.generic;
        else if (!end.generic.empty() && end.generic != found.generic)
            warn(line_, "class '" + found.name + "' has the type '" + excerpt(found.generic) + "' already (kept)");
        give(found.name, end.style_classes);
        return found;
    }

    Reference& refer(const std::string& name, const char* what) {
        references_.push_back({name, line_, what});
        return references_.back();
    }

    /// `:::a:::b` behind a name.
    void give(const std::string& name, const std::vector<std::string>& style_classes) {
        if (style_classes.empty()) return;
        refer(name, "").style_classes =
            std::make_shared<const StyleClasses>(StyleClasses{style_classes, line_});
    }

    std::optional<Endpoint> take_endpoint(StatementCursor& cursor) const {
        const std::optional<std::string> name = take_name(cursor);
        if (!name) return std::nullopt;
        Endpoint end{*name, cworks::trim(cursor.take_generic().value_or("")), {}};
        take_style_classes(cursor, end.style_classes);
        return end;
    }

    static void take_style_classes(StatementCursor& cursor, std::vector<std::string>& out) {
        while (cursor.sees(":::")) {
            const std::size_t before = cursor.position();
            cursor.advance(3);
            cursor.skip_blanks();
            std::string name = take_style_name(cursor);
            if (name.empty()) {
                cursor.go(before);
                return;
            }
            out.push_back(std::move(name));
        }
    }

    /// Read one statement at the beginning of `text` and return what is left
    /// behind it: nothing, or what follows a brace.
    std::string_view step(std::string_view text) {
        if (body_) return body_line(text);
        if (text.front() == '}') {
            if (open_spaces_.empty()) {
                warn(line_, "'}' closes nothing (ignored)");
            } else {
                open_spaces_.pop_back();
                space_lines_.pop_back();
            }
            return text.substr(1);
        }
        // A `;` may end a statement; it is no part of the last word.
        while (!text.empty() && (text.back() == ';' || StatementCursor::blank(text.back())))
            text.remove_suffix(1);
        if (text.empty()) return text;
        StatementCursor cursor(text);
        // Relations and members first: with an arrow or a colon behind it, a
        // word such as `link` or `note` is the name of a class.
        const bool known = relation(cursor) || member_of(cursor) || keyword(cursor) || bare_class(cursor);
        if (!known) {
            diagnose_unrecognized(options_, document_.type_name(), line_, std::string(text), known_words());
            return {};
        }
        cursor.skip_blanks();
        const std::string_view rest = cursor.rest();
        if (rest.empty() || rest.front() == '}' || body_ || opened_space_) {
            opened_space_ = false;
            return rest;
        }
        warn(line_, "'" + excerpt(std::string(rest)) + "' is not understood here (ignored)");
        return {};
    }

    // -- relations ---------------------------------------------------------------

    bool relation(StatementCursor& cursor) {
        const std::size_t begin = cursor.position();
        const auto fail = [&] {
            cursor.go(begin);
            return false;
        };
        const std::optional<Endpoint> from = take_endpoint(cursor);
        if (!from) return fail();
        cursor.skip_blanks();
        const std::optional<std::string> from_label = cursor.take_quoted();
        cursor.skip_blanks();
        const std::optional<Arrow> arrow = take_arrow(cursor);
        if (!arrow) return fail();
        cursor.skip_blanks();
        const std::optional<std::string> to_label = cursor.take_quoted();
        cursor.skip_blanks();
        const std::optional<Endpoint> to = take_endpoint(cursor);
        if (!to) return fail();
        cursor.skip_blanks();
        if (!cursor.at_end() && cursor.peek() != ':' && cursor.peek() != '}') return fail();

        Relation relation;
        relation.line = line_;
        relation.dashed = arrow->dashed;
        relation.from_label = from_label.value_or("");
        relation.to_label = to_label.value_or("");
        relation.from = end_of(*from, arrow->from, true);
        relation.to = end_of(*to, arrow->to, false);
        relation.from_mark = arrow->from.value_or(EndMark::None);
        relation.to_mark = arrow->to.value_or(EndMark::None);
        // The ring hangs on a class and stands where that does.
        if (relation.from.is_interface && !relation.to.is_interface)
            hanging_.push_back({relation.from.index, relation.to.index});
        if (relation.to.is_interface && !relation.from.is_interface)
            hanging_.push_back({relation.to.index, relation.from.index});
        if (arrow->glued_o) glued_.push_back({to->name, line_});
        if (cursor.take(":")) {
            relation.label = cworks::trim(std::string(cursor.rest()));
            cursor.advance(cursor.rest().size());
        }
        model_.relations.push_back(std::move(relation));
        return true;
    }

    End end_of(const Endpoint& end, const std::optional<EndMark>& mark, bool is_from) {
        if (mark) {
            class_of(end);
            return {false, by_name_.at(end.name)};
        }
        std::string name = end.name;
        if (!end.generic.empty()) name += "~" + end.generic + "~";
        model_.interfaces.push_back({std::move(name), is_from, space(), line_});
        return {true, model_.interfaces.size() - 1};
    }

    // -- classes and members -------------------------------------------------------

    bool member_of(StatementCursor& cursor) {
        const std::size_t begin = cursor.position();
        const std::optional<Endpoint> end = take_endpoint(cursor);
        if (end) {
            cursor.skip_blanks();
            if (cursor.peek() == ':' && cursor.peek(1) != ':') {
                cursor.advance();
                const std::string text = cworks::trim(std::string(cursor.rest()));
                if (!text.empty()) {
                    cursor.advance(cursor.rest().size());
                    add_member(class_of(*end), text);
                    return true;
                }
            }
        }
        cursor.go(begin);
        return false;
    }

    /// `A` alone, or with what a declaration may carry: a class.
    bool bare_class(StatementCursor& cursor) {
        const std::size_t begin = cursor.position();
        const std::optional<Endpoint> end = take_endpoint(cursor);
        cursor.skip_blanks();
        // `style` alone is a statement that was not finished, and no class.
        const auto& words = known_words();
        if (!end || !(cursor.at_end() || cursor.peek() == '}') ||
            std::find(words.begin(), words.end(), end->name) != words.end()) {
            cursor.go(begin);
            return false;
        }
        class_of(*end);
        return true;
    }

    void add_member(Class& to, std::string_view text) {
        text = trimmed(text);
        if (text.empty()) return;
        if (text.size() > 4 && text.substr(0, 2) == "<<" && text.substr(text.size() - 2) == ">>") {
            annotate(to, text.substr(2, text.size() - 4));
            return;
        }
        bool is_method = false;
        Member member = parse_member(text, line_, is_method);
        (is_method ? to.methods : to.attributes).push_back(std::move(member));
    }

    static void annotate(Class& to, std::string_view text) {
        std::string annotation = cworks::trim(std::string(text));
        if (annotation.empty() || std::find(to.annotations.begin(), to.annotations.end(), annotation) !=
                                      to.annotations.end())
            return;
        to.annotations.push_back(std::move(annotation));
    }

    /// A line of a class body. The brace that closes it may stand behind a
    /// member; one a member has opened itself does not.
    std::string_view body_line(std::string_view text) {
        std::size_t depth = 0;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '{') ++depth;
            if (text[i] != '}') continue;
            if (depth > 0) {
                --depth;
                continue;
            }
            add_member(model_.classes[*body_], text.substr(0, i));
            body_.reset();
            return text.substr(i + 1);
        }
        add_member(model_.classes[*body_], text);
        return {};
    }

    /// The last text counts, as in Mermaid, and the author hears of the first.
    void relabel(std::optional<std::string>& shown, std::string text, const std::string& what) const {
        if (shown && unquote(*shown) != unquote(text))
            warn(line_, what + " is shown as '" + excerpt(unquote(*shown)) + "' already; this text counts");
        shown = std::move(text);
    }

    bool declare_class(StatementCursor& cursor) {
        const std::optional<Endpoint> end = take_endpoint(cursor);
        if (!end) return false;
        const std::size_t index = class_of(end->name);
        Class& one = class_of(*end);
        if (one.space != space() && space() >= 0)
            warn(line_, "class '" + one.name + "' already stands in the namespace '" +
                            model_.spaces[static_cast<std::size_t>(one.space)].path + "' and stays there");
        for (;;) {
            cursor.skip_blanks();
            if (cursor.peek() == '[') {
                const std::optional<std::string> label = cursor.take_bracketed('[', ']');
                if (!label) return true;
                relabel(one.label, cworks::trim(*label), "class '" + one.name + "'");
            } else if (cursor.sees(":::")) {
                std::vector<std::string> names;
                take_style_classes(cursor, names);
                if (names.empty()) return true;
                give(one.name, names);
            } else if (cursor.sees("<<")) {
                const std::size_t close = cursor.rest().find(">>");
                if (close == std::string_view::npos) return true;
                annotate(one, cursor.rest().substr(2, close - 2));
                cursor.advance(close + 2);
            } else if (cursor.take("{")) {
                body_ = index;
                body_line_ = line_;
                return true;
            } else {
                return true;
            }
        }
    }

    // -- the statements that begin with a word ----------------------------------------

    bool keyword(StatementCursor& cursor) {
        const std::size_t begin = cursor.position();
        bool known = false;
        if (cursor.sees("<<")) {
            known = annotation(cursor);
        } else {
            std::string word;
            while (word_byte(cursor.peek())) {
                word.push_back(cursor.peek());
                cursor.advance();
            }
            // Without a blank behind it, it is the beginning of something else.
            if (word.empty() || !cursor.skip_blanks()) {
                cursor.go(begin);
                return false;
            }
            if (word == "class") known = declare_class(cursor);
            else if (word == "namespace") known = open_space(cursor);
            else if (word == "note") known = note(cursor);
            else if (word == "direction") known = direction(cursor);
            else if (word == "click" || word == "link" || word == "callback") known = link(cursor, word);
            else if (word == "style" || word == "cssClass") known = style(cursor, word);
            else if (word == "classDef") known = define(cursor);
        }
        if (!known) cursor.go(begin);
        return known;
    }

    bool annotation(StatementCursor& cursor) {
        const std::size_t close = cursor.rest().find(">>");
        if (close == std::string_view::npos) return false;
        const std::string text(cursor.rest().substr(2, close - 2));
        cursor.advance(close + 2);
        cursor.skip_blanks();
        const std::optional<Endpoint> end = take_endpoint(cursor);
        if (!end) return false;
        annotate(class_of(*end), text);
        return true;
    }

    bool direction(StatementCursor& cursor) {
        const std::string word = cworks::trim(std::string(cursor.rest()));
        const std::optional<FlowDir> dir = parse_direction(word);
        if (space() >= 0) warn(line_, "'direction' stands for the whole diagram, not for a namespace (ignored)");
        else if (!dir) warn(line_, "'" + excerpt(word) + "' is no direction: TB, BT, LR or RL (ignored)");
        else {
            once_(options_, document_.type_name(), line_, "direction");
            model_.dir = *dir;
        }
        cursor.advance(cursor.rest().size());
        return true;
    }

    bool note(StatementCursor& cursor) {
        std::optional<std::string> target;
        if (cursor.take_phrase("for ")) {
            target = take_name(cursor);
            if (!target) return false;
            cursor.take_generic();
            cursor.skip_blanks();
        }
        const std::string_view text = trimmed(cursor.rest());
        if (text.size() < 2 || text.front() != '"' || text.back() != '"') return false;
        model_.notes.push_back({std::string(text), -1, space(), line_});
        if (target) refer(*target, "note for").note = model_.notes.size() - 1;
        cursor.advance(cursor.rest().size());
        return true;
    }

    bool link(StatementCursor& cursor, const std::string& word) {
        const std::optional<std::string> name = take_name(cursor);
        if (!name) return false;
        cursor.take_generic();
        cursor.skip_blanks();
        std::string action(cursor.rest());
        cursor.advance(action.size());
        LinkDirective link;
        // `link` is always followed by an address, `callback` never.
        if (word == "link" && action.rfind("href", 0) != 0) action = "href " + action;
        if (word == "callback" || (parse_click_action(action, link) && link.callback)) {
            diagnose_unsupported(options_, document_.type_name(), line_, word,
                                 "callbacks are not rendered in a static export");
        } else if (link.href.empty()) {
            warn(line_, "'" + word + " " + excerpt(*name) + "' has no address (ignored)");
        } else {
            refer(*name, word == "link" ? "link" : "click").link = std::move(link);
        }
        return true;
    }

    /// `style A,B fill:…` and `cssClass "A,B" name`.
    bool style(StatementCursor& cursor, const std::string& word) {
        std::vector<std::string> names;
        const auto take_names = [&](StatementCursor& list) {
            do {
                list.skip_blanks();
                const std::optional<std::string> name = take_name(list);
                if (!name) return false;
                list.take_generic();
                names.push_back(*name);
                const std::size_t behind = list.position();
                list.skip_blanks();
                if (list.peek() != ',') {
                    list.go(behind);
                    return true;
                }
                list.advance();
            } while (true);
        };
        bool complete = false;
        if (cursor.peek() == '"') {
            const std::optional<std::string> quoted = cursor.take_quoted();
            if (!quoted) return false;
            StatementCursor list(*quoted);
            complete = take_names(list) && list.at_end();
        } else {
            complete = take_names(cursor);
        }
        cursor.skip_blanks();
        const std::string rest = cworks::trim(std::string(cursor.rest()));
        cursor.advance(cursor.rest().size());
        if (!complete || rest.empty()) {
            warn(line_, "'" + word + "' needs the names of classes and " +
                            (word == "style" ? "properties such as fill:#f96" : "the name of a style class") +
                            " (ignored)");
            return true;
        }
        if (word == "style") {
            const StyleProps props =
                parse_style_props(rest, options_, document_.type_name(), line_, StyleVocabulary::WithFont);
            for (const std::string& name : names) refer(name, "style").props = props;
        } else {
            const auto given = std::make_shared<const StyleClasses>(StyleClasses{split_commas(rest), line_});
            for (const std::string& name : names) refer(name, "cssClass").style_classes = given;
        }
        return true;
    }

    bool define(StatementCursor& cursor) {
        const std::string statement = "classDef " + std::string(cursor.rest());
        cursor.advance(cursor.rest().size());
        // Two sheets, one for the classes and one for the frames, and the
        // definitions are the same in both; the problems are reported once.
        parse_style_statement(statement, model_.styles, options_, document_.type_name(), line_, "class",
                              StyleVocabulary::WithFont);
        parse_style_statement(statement, model_.space_styles, RenderOptions{}, document_.type_name(), line_, "class",
                              StyleVocabulary::WithFont);
        return true;
    }

    // -- namespaces ---------------------------------------------------------------

    bool open_space(StatementCursor& cursor) {
        const bool verbatim = cursor.peek() == '`';
        const std::optional<std::string> name = take_name(cursor);
        if (!name) return false;
        cursor.skip_blanks();
        std::optional<std::string> label;
        if (cursor.peek() == '[') label = cursor.take_bracketed('[', ']');
        cursor.skip_blanks();
        if (!cursor.take("{")) return false;
        std::vector<std::string> parts;
        for (std::size_t from = 0; nested_ && !verbatim;) {
            const std::size_t dot = name->find('.', from);
            parts.push_back(name->substr(from, dot == std::string::npos ? dot : dot - from));
            if (dot == std::string::npos) break;
            from = dot + 1;
        }
        if (parts.empty()) parts.push_back(*name);
        int inner = space();
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (depth_of(inner) >= kDeepestSpace) {
                warn(line_, "namespaces are drawn " + std::to_string(kDeepestSpace) +
                                " deep; '" + excerpt(parts[i]) + "' is left out as a frame");
                break;
            }
            inner = space_of(inner, parts[i]);
        }
        if (label && inner >= 0) {
            Namespace& one = model_.spaces[static_cast<std::size_t>(inner)];
            relabel(one.label, cworks::trim(*label), "namespace '" + one.path + "'");
        }
        open_spaces_.push_back(inner);
        space_lines_.push_back(line_);
        opened_space_ = true;
        return true;
    }

    std::size_t depth_of(int space) const {
        return space < 0 ? 0 : depth_[static_cast<std::size_t>(space)];
    }

    int space_of(int around, const std::string& name) {
        const std::string path =
            around < 0 ? name : model_.spaces[static_cast<std::size_t>(around)].path + "." + name;
        const auto [it, added] = space_by_path_.emplace(path, static_cast<int>(model_.spaces.size()));
        if (added) {
            model_.spaces.push_back({path, nested_ ? name : path, std::nullopt, nested_ ? around : -1, line_});
            depth_.push_back(depth_of(around) + 1);
        }
        return it->second;
    }

    // -- the end ----------------------------------------------------------------

    void finish() {
        if (body_)
            warn(body_line_, "the body of class '" + model_.classes[*body_].name + "' is never closed with '}'");
        if (!open_spaces_.empty())
            warn(space_lines_.back(), "the namespace is never closed with '}'");
        for (const Reference& reference : references_) settle(reference);
        model_.styles.report_undefined(options_, document_.type_name());
        model_.space_styles.report_undefined(options_, document_.type_name());
        for (const auto& [ring, holder] : hanging_)
            model_.interfaces[ring].space = model_.classes[holder].space;
        for (const auto& [name, line] : glued_) {
            // Read as a name, but it may have been meant as a mark.
            const Class& one = model_.classes[by_name_.at(name)];
            if (one.mentions == 1 && by_name_.count(name.substr(1)) != 0)
                warn(line, "'" + excerpt(name) + "' is read as the name of a class; for an aggregation " +
                               "write 'o " + excerpt(name.substr(1)) + "' with a blank");
        }
        if (model_.classes.empty() && model_.interfaces.empty() && model_.notes.empty())
            throw Error(cworks::validation_failed("classDiagram: no classes"));
    }

    void settle(const Reference& reference) {
        const auto found = by_name_.find(reference.name);
        const bool is_class = found != by_name_.end();
        const bool is_space = !is_class && space_by_path_.count(reference.name) != 0;
        if (!is_class && !(is_space && (reference.props || reference.style_classes))) {
            warn(reference.line, std::string("'") + reference.what + " " + excerpt(reference.name) +
                                     "' names no class of the diagram" +
                                     (reference.note ? " (drawn on its own)" : " (ignored)"));
            return;
        }
        StyleSheet& sheet = is_class ? model_.styles : model_.space_styles;
        if (reference.props) sheet.style(reference.name, *reference.props);
        if (reference.style_classes) sheet.assign(reference.name, reference.style_classes);
        if (reference.note) model_.notes[*reference.note].target = static_cast<int>(found->second);
        if (reference.link && !model_.links.insert_or_assign(reference.name, *reference.link).second)
            warn(reference.line, "class '" + reference.name + "' has another link already; this one counts");
    }

    const Document& document_;
    const RenderOptions& options_;
    const bool nested_;
    Model model_;
    std::map<std::string, std::size_t> by_name_;
    std::map<std::string, int> space_by_path_;
    std::vector<std::size_t> depth_;       ///< per namespace, 1 = outermost
    std::vector<int> open_spaces_;         ///< the innermost last
    std::vector<std::size_t> space_lines_; ///< where each of them was opened
    std::vector<Reference> references_;
    OncePerDiagram once_;
    std::vector<std::pair<std::size_t, std::size_t>> hanging_;  ///< interface, class
    std::vector<std::pair<std::string, std::size_t>> glued_;    ///< name, line
    std::optional<std::size_t> body_;  ///< the class whose body is open
    std::size_t body_line_ = 0;
    bool opened_space_ = false;
    std::size_t line_ = 0;
};

} // namespace

std::string with_generics(std::string_view text, std::string_view open, std::string_view close) {
    std::size_t left = static_cast<std::size_t>(std::count(text.begin(), text.end(), '~'));
    std::size_t depth = 0;
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '~') {
            out.push_back(text[i]);
            continue;
        }
        --left;  // the tildes behind this one
        const bool after_name = i > 0 && word_byte(text[i - 1]);
        const bool before_name = i + 1 < text.size() && word_byte(text[i + 1]);
        // It opens where a name goes on into another and enough tildes follow
        // to close it and all around it.
        if (after_name && (before_name || depth == 0) && left > depth) {
            ++depth;
            out += open;
        } else if (depth > 0) {
            --depth;
            out += close;
        } else {
            out.push_back('~');
        }
    }
    return out;
}

Member parse_member(std::string_view source, std::size_t line, bool& is_method) {
    std::string text = cworks::trim(std::string(source));
    Member member;
    member.line = line;
    std::string mark;
    if (!text.empty() && std::string_view("+-#~").find(text.front()) != std::string_view::npos) {
        mark = text.substr(0, 1);
        text = cworks::trim(text.substr(1));
    }
    // `$` is static and `*` abstract: at the very end, or right behind the
    // parentheses of a method.
    const auto classify = [&](char c) {
        if (c == '$') member.is_static = true;
        else if (c == '*') member.is_abstract = true;
        else return false;
        return true;
    };
    const auto strip_end = [&](std::string& part) {
        while (!part.empty() && classify(part.back())) {
            part.pop_back();
            part = cworks::trim(part);
        }
    };
    const std::size_t open = text.find('(');
    std::size_t close = std::string::npos;
    std::size_t depth = 0;
    for (std::size_t i = open; i < text.size(); ++i) {
        if (text[i] == '(') ++depth;
        if (text[i] == ')' && --depth == 0) {
            close = i;
            break;
        }
    }
    is_method = close != std::string::npos;
    const auto generics = [](std::string_view part) { return with_generics(part, "&lt;", "&gt;"); };
    if (!is_method) {
        strip_end(text);
        member.text = mark + generics(text);
        return member;
    }
    std::string returns = cworks::trim(text.substr(close + 1));
    while (!returns.empty() && classify(returns.front())) returns = cworks::trim(returns.substr(1));
    strip_end(returns);
    // Mermaid puts a colon between a method and its type; many write one.
    if (!returns.empty() && returns.front() == ':') returns = cworks::trim(returns.substr(1));
    member.text = mark + generics(cworks::trim(text.substr(0, open))) +
                  generics(text.substr(open, close + 1 - open));
    if (!returns.empty()) member.text += " : " + generics(returns);
    return member;
}

Model parse(const Document& document, const RenderOptions& options, bool nested) {
    return Parser(document, options, nested).read();
}

} // namespace cdiagram::detail::uml
