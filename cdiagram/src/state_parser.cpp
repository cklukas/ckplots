// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The statements of a state diagram → state::Model.
//
// Two things make this more than reading lines. A state may be named in many
// places — described at the top, used in a transition inside a composite state
// — and stands in one of them, which is only known at the end. And a statement
// need not end with its line: `state X { a --> b }` is three of them. So the
// parser reads each statement from left to right and hands back what is left,
// notes for every state where it was named, and settles the tree afterwards.

#include "state_model.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <string_view>
#include <utility>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "entities.hpp"

namespace cdiagram::detail::state {

namespace {

// What the layout can take (see layout_dag). Checked while reading, so that a
// source of any size is refused after as many lines.
constexpr std::size_t kMaxStates = 1024;
constexpr std::size_t kMaxComposites = 128;
constexpr std::size_t kMaxTransitions = 4096;
constexpr std::size_t kMaxNotes = 1024;

bool is_blank(char c) { return c == ' ' || c == '\t' || c == '\n'; }

std::string_view skip_blanks(std::string_view text) {
    while (!text.empty() && is_blank(text.front())) text.remove_prefix(1);
    return text;
}

std::string_view trimmed(std::string_view text) {
    text = skip_blanks(text);
    while (!text.empty() && is_blank(text.back())) text.remove_suffix(1);
    return text;
}

bool begins(std::string_view text, std::string_view with) {
    return text.substr(0, with.size()) == with;
}

/// Take the word `word`, in any case, off the front of `text`.
bool take_word(std::string_view& text, std::string_view word) {
    if (!starts_word_ci(text, word)) return false;
    text = skip_blanks(text.substr(word.size()));
    return true;
}

/// Whether the last character of `text`, a `;`, is the end of an entity.
bool ends_with_entity(std::string_view text) {
    constexpr std::size_t kLongest = 40;  // no name of an entity is longer
    if (text.size() > kLongest) text.remove_prefix(text.size() - kLongest);
    const std::size_t mark = text.find_last_of("&#");
    if (mark == std::string_view::npos) return false;
    return entity_length(text, mark) == text.size() - mark ||
           (mark > 0 && entity_length(text, mark - 1) == text.size() - mark + 1);
}

/// `text` without the blanks and semicolons at its end.
std::string_view without_end(std::string_view text) {
    while (true) {
        text = trimmed(text);
        if (text.empty() || text.back() != ';' || ends_with_entity(text)) return text;
        text.remove_suffix(1);
    }
}

/// The text before `end note` at the end of `line`, if the line ends with it.
std::optional<std::string_view> before_end_note(std::string_view line) {
    line = without_end(line);
    const auto take_last = [&](std::string_view word) {
        if (line.size() < word.size()) return false;
        const std::size_t at = line.size() - word.size();
        if (lowercase(std::string(line.substr(at))) != word || (at > 0 && !is_blank(line[at - 1]))) return false;
        line = trimmed(line.substr(0, at));
        return true;
    };
    if (!take_last("note") || !take_last("end")) return std::nullopt;
    return line;
}

bool opens_note(std::string_view line) {
    return take_word(line, "note") && (starts_word_ci(line, "left") || starts_word_ci(line, "right"));
}

/// A state as a statement names it: `id`, `id:::class`, or `[*]`.
struct Name {
    std::string id{};
    bool mark = false;  ///< `[*]`
    std::vector<std::string> classes{};

    bool none() const { return id.empty() && !mark; }
};

/// Where a state was named, which decides where it stands.
struct Claim {
    int declared = -1;  ///< the first region with a statement about it alone
    int used = -1;      ///< the last one with a transition or a note
    int other = -1;     ///< another region with as good a claim

    int best() const { return declared >= 0 ? declared : used; }
};

/// A block that is being read; the diagram itself is the outermost one.
struct Scope {
    int composite = -1;
    int region = 0;
    std::size_t line = 0;
};

/// What is only of interest while reading a region.
struct RegionNotes {
    std::size_t line = 0;   ///< of the `--` it begins with
    bool occupied = false;  ///< something was said in it…
    bool leads = false;     ///< …and its direction before that
    int start = -1;
    int end = -1;
    OncePerDiagram once{};  ///< a region has one direction, as a diagram has
};

class Parser {
public:
    Parser(const Document& document, const RenderOptions& options)
        : document_(document), options_(options), name_(document.type_name()) {}

    Model run() {
        add_region(-1, 0);
        open_.push_back({-1, 0, 0});
        split_lines();
        while (at_ < lines_.size()) read_line();
        for (std::size_t i = open_.size(); i-- > 1;)
            warn(open_[i].line, "'state " + state_of(open_[i].composite).id + " {' is never closed with '}'");
        if (model_.states.empty() && model_.loose_notes.empty())
            throw Error(cworks::validation_failed("state diagram: no states"));
        settle();
        report_references();
        report_refused();
        return std::move(model_);
    }

private:
    // -- lines --------------------------------------------------------------------

    /// The statements, one per line of the source: in this grammar only the
    /// description in `state "…" as id` runs over several.
    void split_lines() {
        const std::vector<SourceLine>& statements = document_.statements();
        for (std::size_t i = 0; i < statements.size(); ++i) {
            std::string_view text = statements[i].text;
            if (i == 0) {
                // The header; Mermaid takes a statement behind it as well.
                text.remove_prefix(std::min(text.size(), text.find_first_of(" \t\n;:")));
                while (!text.empty() && (is_blank(text.front()) || text.front() == ';' || text.front() == ':'))
                    text.remove_prefix(1);
                if (text.empty()) continue;
            }
            std::string_view after = text;
            const bool quoted = take_word(after, "state") && begins(after, "\"");
            std::size_t number = statements[i].number;
            for (bool first = true; !text.empty(); first = false, ++number) {
                const std::size_t end = quoted ? text.size() : std::min(text.find('\n'), text.size());
                std::string_view line = text.substr(0, end);
                if (!first) line = line.substr(0, comment_start(line));
                if (line = trimmed(line); !line.empty()) lines_.push_back({std::string(line), number, 0});
                text.remove_prefix(std::min(end + 1, text.size()));
            }
        }
        // For every line, the next one that ends a note and the next one that
        // begins one: what lies between a beginning and its end is text.
        note_end_.assign(lines_.size() + 1, lines_.size());
        note_begin_.assign(lines_.size() + 1, lines_.size());
        for (std::size_t i = lines_.size(); i-- > 0;) {
            note_end_[i] = before_end_note(lines_[i].text) ? i : note_end_[i + 1];
            note_begin_[i] = opens_note(lines_[i].text) ? i : note_begin_[i + 1];
        }
    }

    /// Where the comment at the end of `line` begins, as the Document cuts it
    /// off a statement of one line.
    static std::size_t comment_start(std::string_view line) {
        const std::size_t colon = line.find(':');
        for (std::size_t i = line.find("%%"); i < colon; i = line.find("%%", i + 1))
            if (i == 0 || is_blank(line[i - 1])) return i;
        return line.size();
    }

    /// Read the next line, and those a note on it takes.
    void read_line() {
        const std::string_view line = lines_[at_].text;
        line_ = lines_[at_].number;
        ++at_;
        std::string_view rest = line;
        if (const int waiting = std::exchange(waiting_, -1); rest.front() == '{' && waiting >= 0) {
            // `state X` with its block on the next line.
            open_block(waiting);
            rest.remove_prefix(1);
        }
        while (!(rest = skip_blanks(rest)).empty()) {
            if (rest.front() == ';') {
                rest.remove_prefix(1);
            } else if (rest.front() == '}') {
                close_block();
                rest.remove_prefix(1);
            } else {
                rest = read_statement(rest);
            }
        }
    }

    // -- diagnostics ----------------------------------------------------------------

    void warn(std::size_t line, std::string_view what) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning, at_line(name_, line, what));
    }
    void ignored(std::string_view keyword, std::string_view note) const {
        diagnose_unsupported(options_, name_, line_, keyword, note);
    }
    /// Nothing is known about `text`: say so and go on behind it.
    std::string_view unknown(std::string_view text) const {
        static const std::vector<std::string> kKnown{"state", "note",  "direction", "classDef",
                                                     "class", "style", "click"};
        diagnose_unrecognized(options_, name_, line_, std::string(trimmed(text)), kKnown);
        return {};
    }
    /// Something stands behind a complete statement.
    std::string_view leftover(std::string_view text) const {
        warn(line_, "'" + excerpt(std::string(trimmed(text))) + "' behind the statement was ignored");
        return {};
    }

    // -- names and texts ------------------------------------------------------------

    /// Take a state's name off the front of `rest`: the characters up to white
    /// space or a character of the notation. Empty when there is none.
    static std::string_view take_id(std::string_view& rest) {
        std::size_t end = 0;
        if (begins(rest, "[")) {
            // `[*]`, or something in brackets that is none of ours.
            const std::size_t close = rest.find_first_of("] \t\n");
            if (close != std::string_view::npos && rest[close] == ']' && !begins(rest, "[[")) end = close + 1;
        } else {
            while (end < rest.size() && !is_blank(rest[end]) &&
                   std::string_view(":;{}\"<[").find(rest[end]) == std::string_view::npos &&
                   !begins(rest.substr(end), "--") && !begins(rest.substr(end), "->"))
                ++end;
        }
        const std::string_view id = rest.substr(0, end);
        rest.remove_prefix(end);
        return id;
    }

    /// Where a name with spaces ends at the latest: before what the notation
    /// has behind a name. npos when nothing of that kind follows.
    static std::size_t name_end(std::string_view all) {
        for (std::size_t i = 0; i < all.size(); ++i) {
            const char c = all[i];
            if (c == ':' || c == '{' || c == ';') return i;
            if ((c == '-' && begins(all.substr(i), "-->")) || (c == '<' && begins(all.substr(i), "<<")) ||
                (c == '[' && begins(all.substr(i), "[[")))
                return i;
        }
        return std::string_view::npos;
    }

    /// The part of `rest` that belongs to a statement without free text.
    static std::string_view up_to_end(std::string_view rest) {
        return trimmed(rest.substr(0, rest.find_first_of(";}")));
    }

    /// Whether `rest`, behind a name, can only be more of the name.
    static bool goes_on(std::string_view rest) {
        return !rest.empty() && std::string_view(":;{}<>[]-=~|\"").find(rest.front()) == std::string_view::npos;
    }

    /// Take a name with its `:::class`. A name with spaces in it is none in
    /// Mermaid; what the author means is plain wherever something behind it
    /// shows where it ends, and `to_end` says that the end of the line does.
    Name take_name(std::string_view& rest, bool to_end) {
        Name name;
        const std::string_view all = rest;
        if (begins(rest, "\"")) {
            const std::size_t close = rest.find('"', 1);
            if (close == std::string_view::npos) return name;
            name.id = trimmed(rest.substr(1, close - 1));
            rest.remove_prefix(close + 1);
        } else {
            name.id = take_id(rest);
            if (name.id == "[*]") {
                name.id.clear();
                name.mark = true;
            }
        }
        if (name.none()) return name;
        std::string_view next = skip_blanks(rest);
        if (!name.mark && goes_on(next)) {
            const std::size_t end = name_end(all);
            if (!to_end && (end == std::string_view::npos || all[end] == ';')) return name;
            const std::string_view whole = without_end(before_braces(all.substr(0, end)));
            name.id = whole;
            rest = all.substr(static_cast<std::size_t>(whole.data() - all.data()) + whole.size());
            next = skip_blanks(rest);
        }
        if (!name.mark && name.id.find_first_of(" \t\n") != std::string::npos)
            warn(line_, "a state's name has no spaces in Mermaid: write 'state \"" + excerpt(name.id) +
                            "\" as id' and use the id");
        while (begins(next, ":::")) {
            next.remove_prefix(3);
            std::size_t end = 0;
            while (end < next.size() && (std::isalnum(static_cast<unsigned char>(next[end])) != 0 ||
                                         next[end] == '_' || (next[end] == '-' && !begins(next.substr(end), "--")) ||
                                         static_cast<unsigned char>(next[end]) >= 0x80))
                ++end;
            if (end == 0) {
                warn(line_, "':::' without the name of a class (ignored)");
            } else {
                name.classes.emplace_back(next.substr(0, end));
            }
            next.remove_prefix(end);
            rest = next;
            next = skip_blanks(next);
        }
        return name;
    }

    /// `text` without the braces at its end that close blocks: those with no
    /// opening one before them in the text, as many as there are blocks.
    std::string_view before_braces(std::string_view text) const {
        text = without_end(text);
        auto surplus = std::count(text.begin(), text.end(), '}') - std::count(text.begin(), text.end(), '{');
        for (std::size_t blocks = open_.size() - 1; blocks > 0 && surplus > 0 && !text.empty() && text.back() == '}';
             --blocks, --surplus) {
            text.remove_suffix(1);
            text = without_end(text);
        }
        return text;
    }

    /// Take the text behind a colon, which runs to the end of the line.
    std::string_view take_text(std::string_view& rest) const {
        const std::string_view all = skip_blanks(rest);
        const std::string_view text = before_braces(all);
        rest = all.substr(text.size());
        return text;
    }

    // -- states ---------------------------------------------------------------------

    State& state_of(int composite) { return model_.states[model_.composites[composite].state]; }
    Scope& scope() { return open_.back(); }

    int add_region(int composite, std::size_t line) {
        const int region = static_cast<int>(model_.regions.size());
        model_.regions.push_back({composite, std::nullopt});
        notes_.push_back({line, false, false, -1, -1, {}});
        (composite < 0 ? model_.top : model_.composites[composite].regions).push_back(region);
        return region;
    }

    int add_state(State state) {
        if (model_.states.size() >= kMaxStates)
            throw Error(cworks::validation_failed(
                at_line(name_, line_, "more than " + std::to_string(kMaxStates) + " states")));
        state.region = scope().region;
        state.line = line_;
        model_.states.push_back(std::move(state));
        inner_.emplace_back();
        outer_.emplace_back();
        opened_.push_back(0);
        return static_cast<int>(model_.states.size()) - 1;
    }

    /// The state `name` stands for, entered where it is new. `declares`: the
    /// statement is about this state alone, so it belongs where that stands.
    int state(const Name& name, bool declares) {
        const auto [it, fresh] = by_id_.emplace(name.id, 0);
        if (fresh) {
            State state;
            state.id = name.id;
            it->second = add_state(std::move(state));
            if (begins(name.id, "[H"))
                warn(line_, "Mermaid has no history states: '" + name.id + "' is drawn as a state of that name");
        }
        const int s = it->second;
        for (const std::string& cls : name.classes) model_.sheet.assign(name.id, cls, line_);
        if (!name.classes.empty()) styled_.push_back({name.id, line_});
        const int region = scope().region;
        notes_[region].occupied = true;
        // Within its own block a state names itself, not a state inside.
        if (opened_[s] != 0) return s;
        Claim& claim = (model_.regions[region].composite >= 0 ? inner_ : outer_)[s];
        if (declares) {
            if (claim.declared < 0) {
                claim.declared = region;
                claim.other = -1;
            } else if (claim.declared != region) {
                claim.other = region;
            }
        } else {
            if (claim.declared < 0 && claim.used >= 0 && claim.used != region) claim.other = claim.used;
            claim.used = region;
        }
        return s;
    }

    /// `[*]` in the current region, as a start or as an end.
    int mark(Kind kind) {
        const int region = scope().region;
        notes_[region].occupied = true;
        const int known = kind == Kind::Start ? notes_[region].start : notes_[region].end;
        if (known >= 0) return known;
        State state;
        state.kind = kind;
        const int s = add_state(std::move(state));
        (kind == Kind::Start ? notes_[region].start : notes_[region].end) = s;
        return s;
    }

    void describe(int s, std::string_view text, bool quoted) {
        if (text.empty()) {
            warn(line_, "the description of '" + model_.states[s].id + "' is empty (ignored)");
            return;
        }
        model_.states[s].texts.push_back({std::string(text), quoted, line_});
    }

    // -- blocks and regions -----------------------------------------------------------

    void open_block(int s) {
        if (model_.states[s].composite < 0) {
            if (model_.composites.size() >= kMaxComposites)
                throw Error(cworks::validation_failed(
                    at_line(name_, line_, "more than " + std::to_string(kMaxComposites) + " composite states")));
            const int composite = static_cast<int>(model_.composites.size());
            model_.composites.push_back({s, {}, std::nullopt});
            model_.states[s].composite = composite;
            model_.states[s].region = scope().region;
            add_region(composite, line_);
        } else if (opened_[s] == 0) {
            const int first = model_.composites[model_.states[s].composite].regions.front();
            warn(line_, "'" + model_.states[s].id + "' has a block in line " + std::to_string(notes_[first].line) +
                            " already; what stands in this one is drawn in the same frame");
        }
        if (open_.size() > 2 * kMaxComposites)
            throw Error(cworks::validation_failed(at_line(name_, line_, "blocks are nested too deep")));
        if (opened_[s] != 0) warn(line_, "'" + model_.states[s].id + "' cannot contain itself");
        ++opened_[s];
        const int composite = model_.states[s].composite;
        open_.push_back({composite, model_.composites[composite].regions.back(), line_});
    }

    void close_block() {
        if (open_.size() == 1) {
            warn(line_, "'}' closes nothing (ignored)");
            return;
        }
        --opened_[model_.composites[scope().composite].state];
        open_.pop_back();
    }

    // -- statements -------------------------------------------------------------------

    /// Read one statement and return what follows it on the line.
    std::string_view read_statement(std::string_view all) {
        std::string_view rest = all;
        const std::string_view word = take_id(rest);
        const std::string_view behind = skip_blanks(rest);
        if (word.empty() && begins(all, "--") && !begins(all, "-->")) {
            rest = all.substr(std::min(all.find_first_not_of('-'), all.size()));
            if (!rest.empty() && !is_blank(rest.front()) && rest.front() != ';' && rest.front() != '}')
                return unknown(all);
            scope().region = add_region(scope().composite, line_);
            return rest;
        }
        // The words of the grammar name states too: what follows decides.
        if (!word.empty() && !begins(behind, "-->") && !begins(behind, ":")) {
            const std::string keyword = behind.empty() ? std::string(word) : lowercase(std::string(word));
            if (keyword == "state") return read_state(behind);
            if (keyword == "direction") return read_direction(behind);
            if (keyword == "classdef" || keyword == "classDef") return read_style("classDef", behind);
            if (keyword == "class" || keyword == "style") return read_style(keyword, behind);
            if (keyword == "click") return read_click(behind);
            if (keyword == "note") return read_note(behind);
            if (keyword == "hide" && lowercase(std::string(up_to_end(behind))) == "empty description") {
                ignored("hide empty description", "a state without a description shows its name in any case");
                return behind.substr(up_to_end(behind).size());
            }
            if (keyword == "scale" && !behind.empty() && std::isdigit(static_cast<unsigned char>(behind.front())) != 0) {
                ignored("scale", "the size of the picture follows from what is in it");
                return behind.substr(up_to_end(behind).size());
            }
            if (keyword == "end" && starts_word_ci(without_end(behind), "note")) {
                warn(line_, "'end note' without a note before it (ignored)");
                return {};
            }
        }
        rest = all;
        const Name name = take_name(rest, false);
        if (name.none()) return unknown(all);
        const std::string_view next = skip_blanks(rest);
        if (begins(next, "-->")) return read_transitions(name, next);
        if (name.mark) {
            warn(line_, "'[*]' stands for a start or an end only in a transition (ignored)");
            return begins(next, ":") ? std::string_view{} : next;
        }
        if (begins(next, ":")) {
            rest = next.substr(1);
            const int s = state(name, true);
            describe(s, take_text(rest), false);
            return rest;
        }
        if (next.empty() || next.front() == ';' || next.front() == '}') {
            state(name, true);
            return next;
        }
        if (next.find_first_of("-=<~") == 0) {
            warn(line_, "unrecognized statement '" + excerpt(std::string(trimmed(all))) +
                            "' — a transition is written 'A --> B' (ignored)");
            return {};
        }
        return unknown(all);
    }

    /// `A --> B : label`; `rest` begins with the arrow.
    std::string_view read_transitions(const Name& first, std::string_view rest) {
        const auto end_of = [&](const Name& name, Kind mark_kind) {
            if (!name.mark) return state(name, false);
            if (!name.classes.empty()) warn(line_, "a start or an end takes no class (ignored)");
            return mark(mark_kind);
        };
        Name source = first;
        for (bool chained = false;; chained = true) {
            rest = skip_blanks(rest.substr(3));
            const Name target = take_name(rest, true);
            if (target.none()) {
                warn(line_, "the transition from '" + (source.mark ? "[*]" : source.id) + "' leads nowhere (ignored)");
                return {};
            }
            if (model_.transitions.size() >= kMaxTransitions)
                throw Error(cworks::validation_failed(
                    at_line(name_, line_, "more than " + std::to_string(kMaxTransitions) + " transitions")));
            Transition transition;
            transition.line = line_;
            transition.from = end_of(source, Kind::Start);
            transition.to = end_of(target, Kind::End);
            const std::string_view next = skip_blanks(rest);
            if (begins(next, ":")) {
                rest = next.substr(1);
                if (const std::string_view text = take_text(rest); !text.empty())
                    transition.label = Text{std::string(text), false, line_};
            }
            model_.transitions.push_back(std::move(transition));
            rest = skip_blanks(rest);
            if (!begins(rest, "-->")) break;
            if (!chained)
                warn(line_, "Mermaid takes one transition per line; each arrow is drawn as one of its own");
            source = target;
        }
        if (rest.empty() || rest.front() == ';' || rest.front() == '}') return rest;
        return leftover(rest);
    }

    /// `state …`, behind the word.
    std::string_view read_state(std::string_view rest) {
        const std::string_view all = rest;
        if (rest.empty()) {
            warn(line_, "'state' without a name (ignored)");
            return {};
        }
        std::optional<Text> description;
        if (rest.front() == '"') {
            const std::size_t close = begins(rest, "\"`") ? rest.find("`\"", 2) : rest.find('"', 1);
            if (close != std::string_view::npos) {
                const std::size_t length = close + (rest[close] == '`' ? 2 : 1);
                std::string_view behind = skip_blanks(rest.substr(length));
                if (take_word(behind, "as")) {
                    description = Text{std::string(rest.substr(0, length)), true, line_};
                    rest = behind;
                }
            }
        } else if (const std::size_t as = find_as(rest); as != std::string_view::npos) {
            description = Text{std::string(trimmed(rest.substr(0, as))), false, line_};
            rest = skip_blanks(rest.substr(as + 4));
            warn(line_, "Mermaid takes a description only in quotes: state \"" + excerpt(description->source) +
                            "\" as …");
        }
        const Name name = take_name(rest, true);
        if (name.none()) {
            warn(line_, "'state " + excerpt(std::string(all)) + "' names no state (ignored)");
            return {};
        }
        if (name.mark) {
            warn(line_, "'[*]' cannot be declared: a transition makes it (ignored)");
            return {};
        }
        const int s = state(name, true);
        if (description) model_.states[s].texts.push_back(std::move(*description));
        rest = skip_blanks(rest);
        if (begins(rest, "<<") || begins(rest, "[[")) {
            const std::size_t close = rest.find(rest.front() == '<' ? ">>" : "]]");
            if (close == std::string_view::npos) return leftover(rest);
            set_kind(s, trimmed(rest.substr(2, close - 2)));
            rest = skip_blanks(rest.substr(close + 2));
        }
        if (begins(rest, ":")) {
            rest.remove_prefix(1);
            describe(s, take_text(rest), false);
            rest = skip_blanks(rest);
        }
        if (begins(rest, "{")) {
            open_block(s);
            return rest.substr(1);
        }
        if (rest.empty()) waiting_ = s;
        if (rest.empty() || rest.front() == ';' || rest.front() == '}') return rest;
        return leftover(rest);
    }

    /// Where ` as ` separates an unquoted description from an id.
    static std::size_t find_as(std::string_view rest) {
        const std::size_t end = rest.find_first_of("{}:;<[\"");
        const std::string head = lowercase(std::string(rest.substr(0, end)));
        return head.find(" as ");
    }

    void set_kind(int s, std::string_view word) {
        static constexpr std::pair<std::string_view, Kind> kKinds[] = {
            {"fork", Kind::Fork}, {"join", Kind::Join}, {"choice", Kind::Choice}};
        const std::string wanted = lowercase(std::string(word));
        for (const auto& [kind_name, kind] : kKinds) {
            if (wanted != kind_name) continue;
            if (const auto [at, first] = kinds_.emplace(s, Reference{wanted, line_}); !first) {
                if (at->second.name != wanted)
                    warn(line_, "'" + model_.states[s].id + "' is a " + at->second.name + " in line " +
                                    std::to_string(at->second.line) + "; this kind counts");
                at->second = {wanted, line_};
            }
            model_.states[s].kind = kind;
            return;
        }
        warn(line_, "'<<" + excerpt(std::string(word)) + ">>' is none of fork, join and choice: '" +
                        model_.states[s].id + "' is drawn as an ordinary state");
    }

    std::string_view read_direction(std::string_view rest) {
        const std::string_view word = take_id(rest);
        const std::string value = lowercase(std::string(word));
        std::optional<FlowDir> dir;
        if (value == "tb" || value == "td") dir = FlowDir::Down;
        else if (value == "bt") dir = FlowDir::Up;
        else if (value == "lr") dir = FlowDir::Right;
        else if (value == "rl") dir = FlowDir::Left;
        if (!dir) {
            warn(line_, "'direction " + excerpt(std::string(word)) + "' is none of TB, BT, LR and RL (ignored)");
            return {};
        }
        const int region = scope().region;
        notes_[region].once(options_, name_, line_, "direction");
        model_.regions[region].direction = Direction{*dir, line_};
        notes_[region].leads = notes_[region].leads || !notes_[region].occupied;
        rest = skip_blanks(rest);
        if (rest.empty() || rest.front() == ';' || rest.front() == '}') return rest;
        return leftover(rest);
    }

    /// `classDef`, `class` and `style`, which run to the end of the line.
    std::string_view read_style(const std::string& keyword, std::string_view all) {
        const std::string_view rest = before_braces(all);
        const std::string_view behind = all.substr(rest.size());
        parse_style_statement(keyword + " " + std::string(rest), model_.sheet, options_, name_, line_, "class",
                              StyleVocabulary::WithFont);
        // Which states it was about, to report those that do not exist.
        if (keyword == "classDef") return behind;
        const std::size_t split = keyword == "class" ? rest.find_last_of(" \t") : end_of_names(rest);
        if (split == std::string_view::npos) return behind;
        for (std::string& id : split_commas(unquote(trimmed(rest.substr(0, split))))) {
            styled_.push_back({id, line_});
            references_.push_back({std::move(id), line_});
        }
        return behind;
    }

    std::string_view read_click(std::string_view all) {
        const std::string_view rest = before_braces(all);
        const SourceLine line{"click " + std::string(rest), line_, 0};
        const std::size_t known = model_.links.size();
        if (!read_click_statement(line, options_, name_, model_.links)) return unknown(line.text);
        if (model_.links.size() > known) {
            std::string ref;
            LinkDirective link;
            parse_click_statement(line.text, ref, link);
            references_.push_back({std::move(ref), line_});
        }
        return all.substr(rest.size());
    }

    // -- notes ------------------------------------------------------------------------

    /// `note …`, behind the word. A note in a block takes the lines up to
    /// `end note` with it.
    std::string_view read_note(std::string_view all) {
        std::string_view rest = all;
        if (++note_count_ > kMaxNotes)
            throw Error(cworks::validation_failed(
                at_line(name_, line_, "more than " + std::to_string(kMaxNotes) + " notes")));
        // What lies before the next `end note` is text, unless another note
        // begins there: then this one was never closed.
        const std::size_t end = note_end_[at_];
        const bool closed = end < lines_.size() && end < note_begin_[at_];

        if (begins(rest, "\"")) {
            const std::size_t close = rest.find('"', 1);
            if (close != std::string_view::npos) {
                const int region = scope().region;
                notes_[region].occupied = true;
                warn(line_, "a note without a state is not in Mermaid's documentation (drawn on its own)");
                model_.loose_notes.push_back({{std::string(rest.substr(0, close + 1)), true, line_}, region});
                rest = skip_blanks(rest.substr(close + 1));
                if (take_word(rest, "as")) take_id(rest);
                rest = skip_blanks(rest);
                return rest.empty() || rest.front() == ';' || rest.front() == '}' ? rest : leftover(rest);
            }
        }
        Note note;
        note.text.line = line_;
        note.side = starts_word_ci(rest, "left") ? Side::Left : Side::Right;
        const bool placed = (take_word(rest, "left") || take_word(rest, "right")) && take_word(rest, "of");
        const Name name = placed ? take_name(rest, false) : Name{};
        if (name.none() || name.mark) {
            warn(line_, "'note " + excerpt(std::string(trimmed(all))) +
                            "' was ignored: a note is written 'note right of A: text' or 'note left of A: text', "
                            "where A is a state");
            if (closed && all.find(':') == std::string_view::npos) at_ = end + 1;
            return {};
        }
        const int s = state(name, false);
        rest = skip_blanks(rest);
        std::string text;
        if (begins(rest, ":")) {
            rest.remove_prefix(1);
            text = take_text(rest);
        }
        if (text.empty()) {
            text = without_end(rest);
            rest = {};
            if (closed) {
                const auto add = [&](std::string_view line) {
                    if (line.empty()) return;
                    if (!text.empty()) text.push_back('\n');
                    text += line;
                };
                for (; at_ < end; ++at_) add(lines_[at_].text);
                add(*before_end_note(lines_[at_].text));
                ++at_;
            } else {
                warn(line_, "this note is never closed with 'end note'" + std::string(text.empty() ? " (ignored)" : ""));
                if (text.empty()) return rest;
            }
        }
        if (text.empty()) {
            warn(line_, "the note at '" + name.id + "' has no text (ignored)");
        } else {
            note.text.source = std::move(text);
            model_.states[s].notes.push_back(std::move(note));
        }
        return rest;
    }

    // -- the tree ----------------------------------------------------------------------

    std::string place_name(int region) {
        const int composite = model_.regions[region].composite;
        return composite < 0 ? "the diagram" : "'" + state_of(composite).id + "'";
    }

    /// Is `composite` the one that region belongs to, or around it?
    bool encloses(int composite, int region) {
        for (int c = model_.regions[region].composite; c >= 0; c = model_.regions[state_of(c).region].composite)
            if (c == composite) return true;
        return false;
    }

    /// Decide where every state stands. One that a composite state names is in
    /// it, wherever else it is named: the diagram's own level speaks of states
    /// inside composite states too. Among several, the one that declares it
    /// goes before those that only lead transitions there, and of these it is
    /// the last, as in Mermaid.
    void settle() {
        // A block is where it was written, which cannot run in circles. One
        // written on the top level may belong into a composite state that uses
        // it, unless that lies inside itself.
        for (std::size_t s = 0; s < model_.states.size(); ++s) {
            State& state = model_.states[s];
            if (state.kind == Kind::Start || state.kind == Kind::End) continue;
            const Claim& claim = inner_[s].best() >= 0 ? inner_[s] : outer_[s];
            const int region = claim.best();
            if (region < 0) continue;
            if (state.composite >= 0 &&
                (model_.regions[state.region].composite >= 0 || model_.regions[region].composite < 0 ||
                 encloses(state.composite, region)))
                continue;
            state.region = region;
            if (claim.other < 0) continue;
            const std::string here = place_name(region), there = place_name(claim.other);
            const std::string where =
                here == there ? "in two regions of " + here : "in " + there + " and in " + here;
            warn(state.line, "state '" + state.id + "' is " + (claim.declared >= 0 ? "declared " : "used ") + where +
                                 "; it is drawn " +
                                 (here == there ? (claim.declared >= 0 ? "in the first" : "in the last")
                                                : "in " + here));
        }

        std::vector<int> members(model_.regions.size(), 0);
        for (const State& state : model_.states) ++members[state.region];
        for (const LooseNote& note : model_.loose_notes) ++members[note.region];
        const auto settle_regions = [&](std::vector<int>& regions, std::optional<Direction>& direction) {
            // A direction in front of everything is that of the whole, not only
            // of the first region.
            const int first = regions.front();
            if (notes_[first].leads) std::swap(direction, model_.regions[first].direction);
            for (std::size_t i = 0; i < regions.size() && regions.size() > 1; ++i)
                if (members[regions[i]] == 0)
                    warn(notes_[regions[std::max<std::size_t>(i, 1)]].line,
                         "'--' separates two regions, but one of them is empty (ignored)");
            std::erase_if(regions, [&](int region) { return members[region] == 0; });
            if (regions.size() != 1) return;
            std::optional<Direction>& own = model_.regions[regions.front()].direction;
            if (own) direction = std::exchange(own, std::nullopt);
        };
        std::optional<Direction> direction;
        settle_regions(model_.top, direction);
        if (direction) model_.dir = direction->dir;
        for (Composite& composite : model_.composites) settle_regions(composite.regions, composite.direction);
        order_composites();

        for (State& state : model_.states) {
            if (state.kind != Kind::Fork && state.kind != Kind::Join && state.kind != Kind::Choice) continue;
            if (state.composite >= 0) {
                warn(state.line, "'" + state.id + "' has states inside, so it is drawn as a composite state only");
                state.kind = Kind::Plain;
            } else if (!state.texts.empty()) {
                warn(state.texts.front().line,
                     "a fork, a join or a choice shows no text: that of '" + state.id + "' is not drawn");
            }
        }
    }

    /// Outer composite states before those inside them, and without the empty
    /// ones, which are drawn as simple states.
    void order_composites() {
        const std::size_t count = model_.composites.size();
        std::vector<int> depth(count, 0), order;
        for (std::size_t c = 0; c < count; ++c) {
            if (model_.composites[c].regions.empty()) continue;
            for (int p = model_.regions[state_of(static_cast<int>(c)).region].composite; p >= 0;
                 p = model_.regions[state_of(p).region].composite)
                ++depth[c];
            order.push_back(static_cast<int>(c));
        }
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return depth[a] < depth[b]; });
        std::vector<int> renumbered(count, -1);
        std::vector<Composite> sorted;
        for (const int c : order) {
            renumbered[c] = static_cast<int>(sorted.size());
            sorted.push_back(std::move(model_.composites[c]));
        }
        model_.composites = std::move(sorted);
        for (State& state : model_.states)
            if (state.composite >= 0) state.composite = renumbered[state.composite];
        for (Region& region : model_.regions)
            if (region.composite >= 0) region.composite = renumbered[region.composite];
    }

    /// Names in `class`, `style`, `click` and `:::` that stand for nothing.
    void report_references() const {
        for (const auto& [id, line] : references_)
            if (by_id_.count(id) == 0)
                warn(line, id == "[*]" ? std::string("a start or an end takes neither a style nor a link (ignored)")
                                       : "there is no state '" + excerpt(id) + "' (ignored)");
        model_.sheet.report_undefined(options_, name_);
    }

    /// What is drawn although Mermaid's documentation rules it out, so that
    /// the author knows that other renderers will not show it.
    void report_refused() {
        const auto around = [&](int s) { return model_.regions[model_.states[s].region].composite; };
        const auto holds = [&](int outer, int inner) {
            while (inner >= 0 && inner != outer) inner = around(model_.composites[inner].state);
            return inner == outer;
        };
        const auto called = [&](int s) { return model_.states[s].id.empty() ? "[*]" : model_.states[s].id; };
        for (const Transition& t : model_.transitions) {
            const int from = around(t.from), to = around(t.to);
            if (from < 0 || to < 0 || holds(from, to) || holds(to, from)) continue;
            warn(t.line, "'" + called(t.from) + "' and '" + called(t.to) +
                             "' stand in different composite states, '" + state_of(from).id + "' and '" +
                             state_of(to).id + "' (drawn; Mermaid refuses such a transition)");
        }
        for (const auto& [id, line] : styled_) {
            const auto known = by_id_.find(id);
            if (known == by_id_.end()) continue;
            if (model_.states[known->second].composite < 0 && around(known->second) < 0) continue;
            warn(line, "'" + excerpt(id) + (model_.states[known->second].composite >= 0
                                                ? "' is a composite state"
                                                : "' stands in a composite state") +
                           ", where Mermaid's documentation allows no classes (applied; said once per diagram)");
            break;
        }
    }

    const Document& document_;
    const RenderOptions& options_;
    const std::string name_;
    std::vector<SourceLine> lines_{};
    std::vector<std::size_t> note_end_{}, note_begin_{};
    std::size_t at_ = 0;    ///< the next of them
    std::size_t line_ = 0;  ///< the number of the one being read

    Model model_{};
    std::vector<Scope> open_{};
    std::size_t note_count_ = 0;
    int waiting_ = -1;  ///< the state whose block may begin on the next line
    std::vector<RegionNotes> notes_{};
    // Per state:
    std::vector<Claim> inner_{};  ///< by composite states…
    std::vector<Claim> outer_{};  ///< …and by the regions of the diagram itself
    std::vector<int> opened_{};   ///< how many of its blocks are being read
    std::map<std::string, int, std::less<>> by_id_{};

    struct Reference {
        std::string name{};
        std::size_t line = 0;
    };
    std::vector<Reference> references_{};
    std::vector<Reference> styled_{};      ///< the states that classes and styles are for
    std::map<int, Reference> kinds_{};     ///< `<<fork>>` and the like, by state
};

} // namespace

Model parse(const Document& document, const RenderOptions& options) { return Parser(document, options).run(); }

} // namespace cdiagram::detail::state
