// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "source.hpp"

#include <algorithm>
#include <cctype>
#include <exception>
#include <optional>
#include <utility>

#include <cworks/format.hpp>
#include <cworks/text.hpp>

#include "entities.hpp"

namespace cdiagram::detail {

namespace {

// -- how each grammar splits its text --------------------------------------------

/// Where a grammar takes the word `title` at the start of a statement.
enum class TitleRule {
    None,      ///< never: the word is content (a mindmap's node, a kanban column)
    Statement, ///< always: `title` is a statement of this grammar
    /// Mermaid gives this type no title statement, so `title …` in front of
    /// anything but an operator can only be meant as one.
    Fallback,
};

struct Grammar {
    DiagramType type;
    const char* name;            ///< the type as messages name it
    TitleRule title;
    bool semicolons = false;     ///< `;` ends a statement
    bool quotes_span = false;    ///< a quoted text may run over several lines
    const char* brackets = "";   ///< the opening brackets whose text may do so
    bool pipes = false;          ///< `|text|` holds text of its own
};

constexpr Grammar kGrammars[] = {
    {DiagramType::Flowchart, "flowchart", TitleRule::Fallback, true, true, "[({", true},
    {DiagramType::Sequence, "sequence", TitleRule::Statement, true},
    {DiagramType::Class, "class", TitleRule::Fallback, false, true},
    {DiagramType::State, "state", TitleRule::Fallback, false, true},
    {DiagramType::Er, "er", TitleRule::Fallback, false, true},
    {DiagramType::Pie, "pie", TitleRule::Statement, true},
    {DiagramType::Gantt, "gantt", TitleRule::Statement},
    {DiagramType::Journey, "journey", TitleRule::Statement},
    {DiagramType::Mindmap, "mindmap", TitleRule::None, false, true, "["},
    {DiagramType::Timeline, "timeline", TitleRule::Statement},
    {DiagramType::Quadrant, "quadrantChart", TitleRule::Statement, true},
    {DiagramType::Git, "gitGraph", TitleRule::Fallback},
    {DiagramType::XyChart, "xychart-beta", TitleRule::Statement, true},
    {DiagramType::Kanban, "kanban", TitleRule::None, false, true, "[{"},
    {DiagramType::Packet, "packet", TitleRule::Statement},
    {DiagramType::Requirement, "requirement", TitleRule::Fallback, false, true},
    {DiagramType::Radar, "radar", TitleRule::Statement, false, false, "{"},
    {DiagramType::Treemap, "treemap", TitleRule::Statement},
    {DiagramType::Block, "block", TitleRule::Fallback, false, true},
    {DiagramType::C4, "c4", TitleRule::Statement, false, true},
    {DiagramType::Sankey, "sankey", TitleRule::None},
    {DiagramType::Architecture, "architecture", TitleRule::Statement},
    {DiagramType::ZenUml, "zenuml", TitleRule::Statement},
    {DiagramType::Heatmap, "heatmap", TitleRule::Statement},
};

const Grammar& grammar_of(DiagramType type) {
    static constexpr Grammar kPlain{DiagramType::Unknown, "diagram", TitleRule::None};
    for (const Grammar& grammar : kGrammars)
        if (grammar.type == type) return grammar;
    return kPlain;
}

/// How far ahead the end of a quoted or bracketed text is looked for on later
/// lines. Beyond it the opening character was a character, not a delimiter.
constexpr std::size_t kLongestSpan = 8000;

/// How deep brackets may lie in each other in a text that ends on a later
/// line. More are not a text but brackets nobody closes, and following them
/// from every line again would take the square of their number.
constexpr std::size_t kDeepestSpan = 64;

bool blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

bool word_byte(char c) {
    const auto byte = static_cast<unsigned char>(c);
    return std::isalnum(byte) != 0 || byte >= 0x80 || c == '_';
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (blank(text.front()) || text.front() == '\n')) text.remove_prefix(1);
    while (!text.empty() && (blank(text.back()) || text.back() == '\n')) text.remove_suffix(1);
    return text;
}

/// Overwrite [begin, end) with spaces, line ends kept, so that everything
/// around it keeps its line and column.
void blank_out(std::string& text, std::size_t begin, std::size_t end) {
    for (std::size_t i = begin; i < end && i < text.size(); ++i)
        if (text[i] != '\n') text[i] = ' ';
}

std::size_t line_end(std::string_view text, std::size_t at) {
    return std::min(text.find('\n', at), text.size());
}

/// Line numbers by offset, for offsets asked in rising order.
class LineCounter {
public:
    explicit LineCounter(std::string_view text) : text_(text) {}
    /// The 1-based line that `offset` lies on; `start` receives where it begins.
    std::size_t line(std::size_t offset, std::size_t& start) {
        while (at_ < offset && at_ < text_.size()) {
            if (text_[at_] == '\n') {
                ++line_;
                start_ = at_ + 1;
            }
            ++at_;
        }
        start = start_;
        return line_;
    }

private:
    std::string_view text_;
    std::size_t at_ = 0;
    std::size_t line_ = 1;
    std::size_t start_ = 0;
};

// -- comments, directives, front matter ------------------------------------------

struct Directive {
    std::string text; ///< between `%%{` and `}%%`
    std::size_t line = 0;
    bool closed = true;
};

/// A source with its common surroundings taken apart.
struct Parts {
    std::string text;           ///< as written, made safe
    std::string body;           ///< comments and directives blanked
    std::size_t content = 0;    ///< where the text after the front matter begins
    std::string front_matter;
    std::vector<Directive> directives;
    std::size_t replaced = 0;   ///< bytes that were no text
    std::size_t replaced_line = 0;
};

Parts take_apart(std::string_view source) {
    Parts parts;
    parts.text = cworks::xml_safe_text(source, &parts.replaced);
    if (parts.replaced != 0) {
        const auto [a, b] = std::mismatch(source.begin(), source.end(), parts.text.begin(),
                                          parts.text.end());
        (void)b;
        parts.replaced_line = 1 + static_cast<std::size_t>(std::count(source.begin(), a, '\n'));
    }
    std::string& text = parts.text;
    // A byte order mark is not part of the first word, and a carriage return
    // without a line feed is a line end of its own.
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.replace(0, 3, "   ");
    for (std::size_t i = text.find('\r'); i != std::string::npos; i = text.find('\r', i + 1))
        if (i + 1 >= text.size() || text[i + 1] != '\n') text[i] = '\n';

    // Front matter: the first line that is not blank is `---`, and another
    // one closes the block. An unclosed block is no block.
    std::size_t at = 0;
    while (at < text.size() && trimmed(std::string_view(text).substr(at, line_end(text, at) - at)).empty())
        at = line_end(text, at) + 1;
    if (at < text.size() &&
        trimmed(std::string_view(text).substr(at, line_end(text, at) - at)) == "---") {
        const std::size_t begin = line_end(text, at) + 1;
        for (std::size_t line = begin; line < text.size(); line = line_end(text, line) + 1) {
            if (trimmed(std::string_view(text).substr(line, line_end(text, line) - line)) != "---")
                continue;
            parts.front_matter = text.substr(begin, line - begin);
            parts.content = std::min(line_end(text, line) + 1, text.size());
            break;
        }
    }

    parts.body = text;
    std::string& body = parts.body;
    LineCounter lines(text);
    std::size_t start = 0;
    for (std::size_t i = body.find("%%{", parts.content); i != std::string::npos;
         i = body.find("%%{", i + 3)) {
        Directive directive;
        directive.line = lines.line(i, start);
        std::size_t end = body.find("}%%", i + 3);
        directive.closed = end != std::string::npos;
        if (!directive.closed) end = line_end(body, i);
        directive.text = body.substr(i + 3, end - i - 3);
        blank_out(body, i, directive.closed ? end + 3 : end);
        parts.directives.push_back(std::move(directive));
    }
    for (std::size_t line = parts.content; line < body.size(); line = line_end(body, line) + 1) {
        std::size_t first = line;
        while (first < body.size() && blank(body[first])) ++first;
        if (body.compare(first, 2, "%%") == 0) blank_out(body, first, line_end(body, first));
    }
    return parts;
}

/// The header's keyword: the text from `at` up to white space, `;` or `:`.
std::string keyword_at(std::string_view text, std::size_t at) {
    while (at < text.size() && (blank(text[at]) || text[at] == '\n')) ++at;
    std::size_t end = at;
    while (end < text.size() && !blank(text[end]) && text[end] != '\n' && text[end] != ';' &&
           text[end] != ':')
        ++end;
    return std::string(text.substr(at, end - at));
}

// -- splitting into statements -------------------------------------------------

/// Whether `piece` can stand on its own in a sequence diagram. Its text runs
/// to the end of the line with no quotes around it, and authors write a `;`
/// in it; Mermaid then refuses the diagram. What follows such a `;` is
/// recognised by not being a statement.
bool sequence_statement(std::string_view piece) {
    static constexpr std::string_view kWords[] = {
        "participant", "actor",  "create", "destroy",  "box",        "loop",       "end",
        "opt",         "alt",    "else",   "par",      "par_over",   "and",        "critical",
        "option",      "break",  "rect",   "activate", "deactivate", "title",      "accTitle",
        "accDescr",    "links",  "link",   "details",  "properties", "autonumber", "note",
        "title:",      "accTitle:", "accDescr:"};
    for (const std::string_view word : kWords)
        if (starts_word_ci(piece, word)) return true;
    const std::string_view head = piece.substr(0, piece.find(':'));
    for (const std::string_view arrow :
         {"->", "-x", "-)", "-|", "-/", "-\\", "<<-", "|-", "/-", "\\-"})
        if (head.find(arrow) != std::string_view::npos) return true;
    return false;
}

/// Where a text stands next in another one. The last answer is kept, so that
/// asking at every position of a long line reads the line once.
class Next {
public:
    explicit Next(std::string_view what) : what_(what) {}

    /// The first place at or after `i`; the size of `text` when there is none.
    std::size_t in(std::string_view text, std::size_t i) {
        if (known_ && i < from_) {
            // Nothing stands between from_ and at_: only what is new is read.
            const std::size_t end = std::min(text.size(), from_ + what_.size() - 1);
            const std::size_t found = text.substr(0, end).find(what_, i);
            if (found != std::string_view::npos) at_ = found;
        } else if (!known_ || i > at_) {
            at_ = std::min(text.find(what_, i), text.size());
        } else {
            return at_;
        }
        known_ = true;
        from_ = i;
        return at_;
    }

private:
    std::string_view what_;
    std::size_t from_ = 0;
    std::size_t at_ = 0;
    bool known_ = false;
};

/// The brackets that are open at a place in the text.
class OpenBrackets {
public:
    bool empty() const { return closing_.empty(); }
    std::size_t depth() const { return closing_.size(); }

    void open(char c) {
        closing_.push_back(c == '[' ? ']' : c == '(' ? ')' : '}');
        ++count(closing_.back());
    }

    /// `[one (two]`: the bracket around it closes what it holds. One that
    /// closes nothing is a character.
    void close(char c) {
        if (count(c) == 0) return;
        for (bool found = false; !found; closing_.pop_back()) {
            found = closing_.back() == c;
            --count(closing_.back());
        }
    }

private:
    std::size_t& count(char closing) {
        return counts_[closing == ']' ? 0 : closing == ')' ? 1 : 2];
    }

    std::string closing_{};
    std::size_t counts_[3] = {};
};

class Splitter {
public:
    Splitter(std::string_view body, const Grammar& grammar, const RenderOptions& options)
        : text_(body), grammar_(grammar), options_(options), lines_(body) {}

    std::vector<SourceLine> split(std::size_t from) {
        std::vector<SourceLine> out;
        std::size_t at = from;
        while (at < text_.size()) {
            while (at < text_.size() && (blank(text_[at]) || text_[at] == '\n')) ++at;
            if (at >= text_.size()) break;
            const std::size_t end = statement_end(at);
            add(out, at, end);
            at = end < text_.size() ? end + 1 : end;
        }
        return out;
    }

private:
    void add(std::vector<SourceLine>& out, std::size_t begin, std::size_t end) {
        std::size_t start = 0;
        const std::size_t number = lines_.line(begin, start);
        const std::string_view piece = trimmed(text_.substr(begin, comment_start(begin, end) - begin));
        if (piece.empty()) {
            after_semicolon_ = false;
            return;
        }
        const bool continues = after_semicolon_;
        after_semicolon_ = end < text_.size() && text_[end] == ';';
        if (continues && grammar_.type == DiagramType::Sequence && out.size() > 1 &&
            !sequence_statement(piece)) {
            out.back().text += "; ";
            out.back().text += piece;
            diagnose(options_, cworks::Diagnostic::Severity::Warning,
                     at_line(grammar_.name, number,
                             "';' ends a statement in Mermaid, but '" + std::string(piece) +
                                 "' after it is none: taken as text (write #59; for the character)"));
            return;
        }
        // A text over several lines keeps its line ends, without the space
        // around them.
        std::string text;
        std::size_t line = 0;
        while (line <= piece.size()) {
            const std::size_t stop = line_end(piece, line);
            if (line > 0) text.push_back('\n');
            text += trimmed(piece.substr(line, stop - line));
            line = stop + 1;
        }
        out.push_back({std::move(text), number, begin - start});
    }

    /// The end of the statement that begins at `i`: a line feed, a `;` or the
    /// end of the text.
    std::size_t statement_end(std::size_t i) {
        OpenBrackets open;
        const std::size_t begin = i;
        while (i < text_.size()) {
            const char c = text_[i];
            if (c == '\n') {
                if (open.empty()) return i;
                const std::size_t close = closing_ahead(i, open);
                if (close == std::string_view::npos) return i;
                open = {};
                i = close + 1;
                continue;
            }
            if (c == ';' && grammar_.semicolons && open.empty()) return i;
            i = step(i, begin, open);
        }
        return i;
    }

    /// Step over what stands at `i` — a quoted text, an entity, a bracket or
    /// one character — and note in `open` the brackets that open and close.
    std::size_t step(std::size_t i, std::size_t begin, OpenBrackets& open) {
        const char c = text_[i];
        if (c == '#' || c == '&') {
            const std::size_t length = entity_length(text_, i);
            return length == 0 ? i + 1 : i + length;
        }
        if (c == '"' && (i == begin || !word_byte(text_[i - 1]))) {
            const std::size_t close = quote_end(i);
            return close == std::string_view::npos ? i + 1 : close;
        }
        if (c == '|' && grammar_.pipes) {
            const std::size_t close = pipe_.in(text_, i + 1);
            return close < line_feed_.in(text_, i) ? close + 1 : i + 1;
        }
        if (std::string_view(grammar_.brackets).find(c) != std::string_view::npos) {
            open.open(c);
        } else if (c == ']' || c == ')' || c == '}') {
            open.close(c);
        }
        return i + 1;
    }

    /// Past the quote that closes the one at `i`, or npos when it opens
    /// nothing. "`…`" is a Markdown string, which may hold plain quotes.
    std::size_t quote_end(std::size_t i) {
        const bool markdown = i + 1 < text_.size() && text_[i + 1] == '`';
        const std::size_t close = markdown ? markdown_end_.in(text_, i + 2) : quote_.in(text_, i + 1);
        if (close >= text_.size()) return std::string_view::npos;
        if (close > line_feed_.in(text_, i) && (!grammar_.quotes_span || close - i > kLongestSpan))
            return std::string_view::npos;
        return close + (markdown ? 2 : 1);
    }

    /// Where the outermost bracket of `open` closes on a later line, from the
    /// line end at `i`; npos when it does not.
    std::size_t closing_ahead(std::size_t i, OpenBrackets open) {
        const std::size_t begin = i;
        const std::size_t limit = std::min(text_.size(), i + kLongestSpan);
        while (i < limit && open.depth() <= kDeepestSpan) {
            const std::size_t next = step(i, begin, open);
            if (open.empty()) return next - 1;
            i = next;
        }
        return std::string_view::npos;
    }

    /// Where a comment at the end of the statement [begin, end) starts, or
    /// `end`: `%%` after white space, outside quotes, brackets and the text
    /// behind a colon.
    std::size_t comment_start(std::size_t begin, std::size_t end) {
        OpenBrackets open;
        std::size_t i = begin;
        while (i < end) {
            if (text_[i] == ':') return end;
            if (text_[i] == '%' && i > begin && blank(text_[i - 1]) && open.empty() &&
                text_.compare(i, 2, "%%") == 0)
                return i;
            i = step(i, begin, open);
        }
        return end;
    }

    std::string_view text_;
    const Grammar& grammar_;
    const RenderOptions& options_;
    LineCounter lines_;
    Next line_feed_{"\n"};
    Next pipe_{"|"};
    Next quote_{"\""};
    Next markdown_end_{"`\""};
    bool after_semicolon_ = false;
};

// -- configuration ------------------------------------------------------------

/// Lay `over` on top of `base`: maps merge, anything else replaces.
void merge(cworks::YamlNode& base, const cworks::YamlNode& over) {
    if (!base.is_map() || !over.is_map()) {
        base = over;
        return;
    }
    for (const auto& entry : over.map) merge(base.insert(entry.first), entry.second);
}

/// Configuration about the page or the browser Mermaid runs in. It has no
/// meaning for a picture made ahead of time, so ignoring it changes nothing.
bool about_the_browser(std::string_view key) {
    static constexpr std::string_view kKeys[] = {
        "arrowMarkerAbsolute", "deterministicIDSeed",  "deterministicIds",
        "dompurifyConfig",     "forceLegacyMathML",    "htmlLabels",
        "legacyMathML",        "logLevel",             "maxEdges",
        "maxTextSize",         "secure",               "securityLevel",
        "startOnLoad",         "suppressErrorRendering", "suppressErrors",
        "useMaxWidth"};
    return std::binary_search(std::begin(kKeys), std::end(kKeys), key);
}

/// `keyword:` or `keyword {` at the start of `line`: the offset of what
/// follows the keyword's punctuation, and which one it was.
struct AccessibleHead {
    std::size_t value = 0;
    char mark = 0; ///< ':', '{', or 0 when the author left it out
};

std::optional<AccessibleHead> accessible_head(std::string_view line, std::string_view keyword) {
    if (line.substr(0, keyword.size()) != keyword) return std::nullopt;
    std::size_t i = keyword.size();
    if (i < line.size() && word_byte(line[i])) return std::nullopt;
    while (i < line.size() && blank(line[i])) ++i;
    if (i < line.size() && line[i] == ':') return AccessibleHead{i + 1, ':'};
    if (i < line.size() && line[i] == '{') return AccessibleHead{i + 1, '{'};
    if (i == keyword.size()) return i == line.size() ? std::optional(AccessibleHead{i, 0}) : std::nullopt;
    // `accTitle --> B`, `accTitle[Box]`: an element that happens to have this
    // name. Plain words behind it are the text, its colon forgotten.
    if (i < line.size() && !word_byte(line[i]) && line[i] != '"') return std::nullopt;
    return AccessibleHead{i, 0};
}

/// The end of the note that statement `i` of a state diagram begins, as the
/// index behind its `end note`, or `i` when it begins none. `note left of A`
/// without a colon takes the lines up to there as its text; one that is never
/// closed ends nowhere, so it takes none.
std::size_t behind_note(const std::vector<SourceLine>& statements, std::size_t i) {
    const auto begins_note = [](std::string_view text) {
        if (!starts_word_ci(text, "note")) return false;
        text = trimmed(text.substr(4));
        return starts_word_ci(text, "left") || starts_word_ci(text, "right");
    };
    const auto ends_note = [](std::string_view text) {
        while (!text.empty() && (blank(text.back()) || text.back() == ';')) text.remove_suffix(1);
        if (text.size() < 8 || !starts_word_ci(text.substr(text.size() - 4), "note")) return false;
        const std::string_view before = trimmed(text.substr(0, text.size() - 4));
        if (before.size() < 3 || before.size() + 4 == text.size()) return false;
        return starts_word_ci(before.substr(before.size() - 3), "end") &&
               (before.size() == 3 || blank(before[before.size() - 4]) || before[before.size() - 4] == '\n');
    };
    if (!begins_note(statements[i].text) || statements[i].text.find(':') != std::string::npos) return i;
    for (std::size_t j = i + 1; j < statements.size() && !begins_note(statements[j].text); ++j)
        if (ends_note(statements[j].text)) return j + 1;
    return i;
}

} // namespace

// -- Document ---------------------------------------------------------------------

Document::Document(std::string_view source, DiagramType type, const RenderOptions& options)
    : type_(type) {
    const Grammar& grammar = grammar_of(type);
    name_ = grammar.type == type ? grammar.name : type_keyword(type);
    Parts parts = take_apart(source);
    if (parts.replaced != 0)
        diagnose(options, cworks::Diagnostic::Severity::Warning,
                 at_line(name_, parts.replaced_line,
                         std::to_string(parts.replaced) +
                             (parts.replaced == 1 ? " character that is" : " characters that are") +
                             " not text (control characters or invalid UTF-8) replaced"));
    text_ = std::move(parts.text);
    body_ = std::move(parts.body);
    if (!parts.front_matter.empty()) read_front_matter(parts.front_matter, options);
    for (const Directive& directive : parts.directives) {
        if (!directive.closed)
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(name_, directive.line, "the directive is never closed with '}%%'"));
        read_directive(directive.text, directive.line, options);
    }

    const auto text_of = [&](std::string_view value) { return std::string(trimmed(value)); };
    const auto missing_mark = [&](std::size_t line, const char* keyword) {
        diagnose(options, cworks::Diagnostic::Severity::Warning,
                 at_line(name_, line, std::string("'") + keyword +
                                          "' is written with a colon: " + keyword + ": text"));
    };

    // accTitle and accDescr run to the end of their line, whatever a `;` or a
    // quote means elsewhere, and a description in braces runs over several:
    // they go before the text is split.
    LineCounter lines(text_);
    std::size_t line_start = 0;
    OncePerDiagram once;
    for (std::size_t at = parts.content; at < body_.size();) {
        std::size_t end = line_end(body_, at);
        std::size_t first = at;
        while (first < end && blank(body_[first])) ++first;
        const std::string_view line = std::string_view(body_).substr(first, end - first);
        const std::size_t number = lines.line(first, line_start);
        if (const auto head = accessible_head(line, "accTitle"); head && head->mark != '{') {
            once(options, name_, number, "accTitle");
            acc_title_ = text_of(line.substr(head->value));
            if (head->mark == 0) missing_mark(number, "accTitle");
            blank_out(body_, first, end);
        } else if (const auto description = accessible_head(line, "accDescr")) {
            once(options, name_, number, "accDescr");
            std::size_t begin = first + description->value;
            std::size_t stop = end;
            if (description->mark == '{') {
                const std::size_t close = body_.find('}', begin);
                if (close == std::string::npos) {
                    diagnose(options, cworks::Diagnostic::Severity::Warning,
                             at_line(name_, number, "'accDescr {' is never closed with '}'"));
                } else {
                    stop = close;
                    end = close + 1;
                }
            } else if (description->mark == 0) {
                missing_mark(number, "accDescr");
            }
            acc_description_.clear();
            while (begin <= stop) {
                const std::size_t next = std::min(line_end(body_, begin), stop);
                const std::string one = text_of(std::string_view(body_).substr(begin, next - begin));
                if (!one.empty()) {
                    if (!acc_description_.empty()) acc_description_.push_back('\n');
                    acc_description_ += one;
                }
                begin = next + 1;
            }
            blank_out(body_, first, end);
        }
        at = line_end(body_, end) + 1;
    }

    statements_ = Splitter(body_, grammar, options).split(parts.content);
    if (statements_.empty() || grammar.title == TitleRule::None) return;

    // The title: a statement of its own, or words of the header line
    // (`pie title Pets`, `pie showData title Pets`).
    const auto title_value = [&](const std::string& text) -> std::optional<std::string> {
        if (!starts_word(text, "title") && text.compare(0, 6, "title:") != 0) return std::nullopt;
        const std::string value =
            text_of(std::string_view(text).substr(text.compare(0, 6, "title:") == 0 ? 6 : 5));
        if (grammar.title == TitleRule::Fallback &&
            (value.empty() || (!word_byte(value.front()) && value.front() != '"') ||
             text[5] == ':'))
            return std::nullopt;
        return value;
    };
    if (grammar.title == TitleRule::Statement) {
        std::string& header = statements_.front().text;
        for (const std::string_view before : {" showData ", " "}) {
            const std::size_t word = header.find_first_of(" \t");
            if (word == std::string::npos) break;
            if (header.compare(word, before.size(), before) != 0) continue;
            const std::size_t at = word + before.size();
            if (const auto value = title_value(cworks::trim(header.substr(at)))) {
                title_ = *value;
                once(options, name_, statements_.front().number, "title");
                header = cworks::trim(header.substr(0, at));
                break;
            }
        }
    }
    std::size_t kept = 1;
    std::size_t behind = 1; // the last note
    for (std::size_t i = 1; i < statements_.size(); ++i) {
        if (type == DiagramType::State && i >= behind) behind = behind_note(statements_, i);
        if (i < behind) {
            if (kept != i) statements_[kept] = std::move(statements_[i]);
            ++kept;
            continue;
        }
        const std::optional<std::string> value = title_value(statements_[i].text);
        if (!value) {
            if (kept != i) statements_[kept] = std::move(statements_[i]);
            ++kept;
            continue;
        }
        if (value->empty()) {
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(name_, statements_[i].number, "'title' without a text (ignored)"));
        } else {
            title_ = *value;
            once(options, name_, statements_[i].number, "title");
        }
        if (grammar.title == TitleRule::Fallback && !value->empty())
            diagnose(options, cworks::Diagnostic::Severity::Note,
                     at_line(name_, statements_[i].number,
                             "Mermaid has no 'title' statement for this diagram type: write the "
                             "title in the front matter for other renderers"));
    }
    statements_.erase(statements_.begin() + static_cast<std::ptrdiff_t>(kept), statements_.end());
}

void Document::read_front_matter(const std::string& block, const RenderOptions& options) {
    try {
        front_matter_ = cworks::parse_yaml(block);
    } catch (const std::exception& error) {
        (void)error;
        diagnose_unsupported(options, name_, 1, "front matter",
                             "the front-matter block is not valid YAML");
        front_matter_ = cworks::YamlNode{};
        return;
    }
    if (const cworks::YamlNode* title = front_matter_.find("title");
        title != nullptr && title->is_scalar())
        title_ = title->scalar;
}

void Document::read_directive(const std::string& directive, std::size_t line,
                              const RenderOptions& options) {
    std::string text(trimmed(directive));
    const std::size_t colon = text.find(':');
    const std::string word(trimmed(std::string_view(text).substr(0, colon)));
    if (colon == std::string::npos && (word == "wrap" || word == "nowrap")) {
        cworks::YamlNode& config = front_matter_.insert("config");
        config.type = cworks::YamlNode::Type::Map;
        config.insert("wrap") = cworks::YamlNode::make_scalar(word == "wrap" ? "true" : "false");
        return;
    }
    if (colon == std::string::npos || (word != "init" && word != "initialize")) {
        diagnose_unsupported(options, name_, line, "%%{" + word + "}%%", "unknown directive");
        return;
    }
    text = text.substr(colon + 1);
    std::replace(text.begin(), text.end(), '\n', ' ');
    cworks::YamlNode parsed;
    try {
        parsed = cworks::parse_yaml(cworks::trim(text));
    } catch (const std::exception& error) {
        (void)error;
        parsed = cworks::YamlNode{};
    }
    if (!parsed.is_map()) {
        diagnose_unsupported(options, name_, line, "%%{init: …}%%",
                             "its argument is not an object such as {\"theme\": \"base\"}");
        return;
    }
    merge(front_matter_.insert("config"), parsed);
}

void Document::report_unused_config(const RenderOptions& options) const {
    if (options.diagnostics == nullptr) return;
    // Whether anything in `node` was read.
    const auto any_used = [&](const auto& self, const cworks::YamlNode& node) -> bool {
        if (used_.count(&node) != 0) return true;
        return std::any_of(node.map.begin(), node.map.end(),
                           [&](const auto& entry) { return self(self, entry.second); });
    };
    const auto report = [&](const auto& self, const cworks::YamlNode& node,
                            const std::string& path) -> void {
        for (const auto& entry : node.map) {
            if (about_the_browser(entry.first) || used_.count(&entry.second) != 0) continue;
            const std::string here = path.empty() ? entry.first : path + "." + entry.first;
            if (entry.second.is_map() &&
                (sections_.count(&entry.second) != 0 || any_used(any_used, entry.second))) {
                self(self, entry.second, here);
                continue;
            }
            // A section whose keys are all about the browser says nothing
            // about the picture either.
            if (entry.second.is_map() &&
                std::all_of(entry.second.map.begin(), entry.second.map.end(),
                            [](const auto& key) { return about_the_browser(key.first); }))
                continue;
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     name_ + ": the configuration '" + here + "' has no effect here (ignored)");
        }
    };
    for (const auto& entry : front_matter_.map) {
        static constexpr std::string_view kKnown[] = {"title", "displayMode", "config", "link",
                                                      "linkTarget"};
        if (entry.first == "placement" && type_ == DiagramType::Flowchart) continue;
        if (std::find(std::begin(kKnown), std::end(kKnown), entry.first) == std::end(kKnown))
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     name_ + ": the front-matter key '" + entry.first +
                         "' has no effect (ignored)");
    }
    if (const cworks::YamlNode* config = front_matter_.find("config")) report(report, *config, "");
}

// -- free functions ---------------------------------------------------------------

std::string leading_keyword(std::string_view source) {
    const Parts parts = take_apart(source);
    return keyword_at(parts.body, parts.content);
}

std::string frontmatter(std::string_view source) { return take_apart(source).front_matter; }

std::string lowercase(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return text;
}

std::string unquote(std::string_view text) {
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"')
        return std::string(text.substr(1, text.size() - 2));
    return std::string(text);
}

bool starts_word(std::string_view line, std::string_view word) {
    return line.substr(0, word.size()) == word &&
           (line.size() == word.size() || blank(line[word.size()]));
}

bool starts_word_ci(std::string_view line, std::string_view word) {
    if (line.size() < word.size()) return false;
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    for (std::size_t i = 0; i < word.size(); ++i)
        if (lower(line[i]) != lower(word[i])) return false;
    return line.size() == word.size() || blank(line[word.size()]);
}

bool parse_number(std::string_view text, double& out) {
    return cworks::parse_double(text, out);
}

std::vector<std::string> label_lines(std::string_view text) {
    static constexpr std::string_view breaks[] = {"<br/>", "<br />", "<br>", "\\n"};
    std::vector<std::string> lines;
    std::string current;
    std::size_t i = 0;
    while (i < text.size()) {
        bool matched = false;
        for (const std::string_view brk : breaks) {
            if (text.compare(i, brk.size(), brk) == 0) {
                lines.push_back(std::move(current));
                current.clear();
                i += brk.size();
                matched = true;
                break;
            }
        }
        if (!matched) current.push_back(text[i++]);
    }
    lines.push_back(std::move(current));
    for (std::string& line : lines) line = cworks::trim(line);
    return lines;
}

} // namespace cdiagram::detail
