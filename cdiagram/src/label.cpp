// ckplots cdiagram — label text: from what the author wrote to what is drawn
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "label.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <set>
#include <utility>

#include <ckplots/math.hpp>
#include <cplot/color.hpp>
#include <cplot/text.hpp>
#include <cworks/text.hpp>

#include "diagnostics.hpp"
#include "entities.hpp"
#include "source.hpp"

namespace cdiagram::detail {

namespace {

// -- reading: the source text as a list of atoms -----------------------------

/// What the reader finds in a label. Markdown emphasis is resolved over the
/// whole list, because a `**` means nothing until its partner is found.
struct Atom {
    enum class Kind {
        Text,  ///< characters, as they are shown
        Break, ///< a line end
        Open,  ///< an HTML start tag that sets a style
        Close, ///< an HTML end tag
        Mark,  ///< a run of `*` or `_` in a Markdown string
    };
    Kind kind = Kind::Text;
    std::string text; ///< the characters, the tag's name, or the run of marks
    RunStyle style{}; ///< Open: the properties the tag turns on
    // Mark: the emphasis that begins or ends here, once resolved, and how many
    // of its characters found no partner and are shown.
    int strong_on = 0, strong_off = 0;
    int em_on = 0, em_off = 0;
    std::size_t left_over = 0;
};

bool word_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || static_cast<unsigned char>(c) >= 0x80;
}

bool space_char(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

/// A tag as written: `<name attributes>`, `</name>` or `<name/>`.
struct Tag {
    std::string name;  ///< in lower case
    std::string attributes;
    bool closing = false;
    bool capitalized = false; ///< written `<Name>`: a type's name, not HTML
    std::size_t length = 0;
};

/// The longest tag read. A `<` with no `>` within it is a character, which
/// also keeps text full of `<` cheap to read.
constexpr std::size_t kLongestTag = 400;

/// The most style tags that may be open at once.
constexpr std::size_t kDeepestNesting = 64;

/// The tag that starts at `at`, a `<`. False when it is not one.
bool read_tag(std::string_view text, std::size_t at, Tag& tag) {
    std::size_t i = at + 1;
    tag = Tag{};
    if (i < text.size() && text[i] == '/') {
        tag.closing = true;
        ++i;
    }
    const std::size_t name = i;
    while (i < text.size() && std::isalnum(static_cast<unsigned char>(text[i]))) ++i;
    if (i == name || std::isdigit(static_cast<unsigned char>(text[name]))) return false;
    bool upper_rest = true;
    for (std::size_t k = name; k < i; ++k) {
        const auto c = static_cast<unsigned char>(text[k]);
        if (k > name && std::islower(c)) upper_rest = false;
        tag.name.push_back(static_cast<char>(std::tolower(c)));
    }
    tag.capitalized = std::isupper(static_cast<unsigned char>(text[name])) != 0 &&
                      i - name > 1 && !upper_rest;
    // The attributes run to the `>` outside their quotes.
    const std::size_t rest = i;
    const std::size_t limit = std::min(text.size(), at + kLongestTag);
    char quote = 0;
    while (i < limit && (quote != 0 || text[i] != '>')) {
        if (quote != 0) {
            if (text[i] == quote) quote = 0;
        } else if (text[i] == '"' || text[i] == '\'') {
            quote = text[i];
        } else if (text[i] == '<') {
            return false;
        }
        ++i;
    }
    if (i >= limit || text[i] != '>') return false;
    // Something other than white space or `/` right after the name — `<a, b>`,
    // `<key:value>` — is not a tag.
    if (i > rest && !space_char(text[rest]) && text[rest] != '/') return false;
    tag.attributes = std::string(text.substr(rest, i - rest));
    tag.length = i + 1 - at;
    return true;
}

/// The value of `name` in a tag's attribute text.
std::string attribute(const std::string& attributes, std::string_view name) {
    std::size_t i = 0;
    while (i < attributes.size()) {
        while (i < attributes.size() && (space_char(attributes[i]) || attributes[i] == '/')) ++i;
        const std::size_t start = i;
        while (i < attributes.size() && !space_char(attributes[i]) && attributes[i] != '=') ++i;
        const std::string key = attributes.substr(start, i - start);
        while (i < attributes.size() && space_char(attributes[i])) ++i;
        std::string value;
        if (i < attributes.size() && attributes[i] == '=') {
            ++i;
            while (i < attributes.size() && space_char(attributes[i])) ++i;
            if (i < attributes.size() && (attributes[i] == '"' || attributes[i] == '\'')) {
                const std::size_t close = attributes.find(attributes[i], i + 1);
                if (close == std::string::npos) return {};
                value = attributes.substr(i + 1, close - i - 1);
                i = close + 1;
            } else {
                const std::size_t begin = i;
                while (i < attributes.size() && !space_char(attributes[i])) ++i;
                value = attributes.substr(begin, i - begin);
            }
        } else if (i == start) {
            ++i; // neither a name nor a value: step over it
        }
        if (key == name) return value;
    }
    return {};
}

/// HTML elements that are not drawn as such: their tags go, their text stays.
/// Sorted.
constexpr std::string_view kOtherElements[] = {
    "a",       "abbr",    "address", "article", "aside",   "audio",      "big",
    "blockquote", "button", "canvas", "center",  "cite",    "dd",         "details",
    "dfn",     "div",     "dl",      "dt",      "embed",   "figcaption", "figure",
    "footer",  "form",    "h1",      "h2",      "h3",      "h4",         "h5",
    "h6",      "header",  "hr",      "iframe",  "img",     "input",      "label",
    "li",      "link",    "main",    "mark",    "nav",     "object",     "ol",
    "option",  "p",       "picture", "pre",     "q",       "script",     "section",
    "select",  "small",   "source",  "style",   "summary", "svg",        "table",
    "tbody",   "td",      "textarea", "tfoot",  "th",      "thead",      "time",
    "tr",      "ul",      "video",   "wbr"};

/// Elements without an end tag.
bool void_element(std::string_view name) {
    return name == "img" || name == "hr" || name == "input" || name == "wbr" || name == "link" ||
           name == "source" || name == "embed";
}

/// Elements that stand on lines of their own.
bool block_element(std::string_view name) {
    static constexpr std::string_view kBlocks[] = {
        "address", "article", "aside",  "blockquote", "center", "dd",     "details", "div",
        "dl",      "dt",      "figure", "footer",     "form",   "h1",     "h2",      "h3",
        "h4",      "h5",      "h6",     "header",     "hr",     "li",     "main",    "nav",
        "ol",      "p",       "pre",    "section",    "table",  "tr",     "ul"};
    return std::binary_search(std::begin(kBlocks), std::end(kBlocks), name);
}

void report(const LabelSite& site, const std::string& what) {
    if (site.options != nullptr && site.options->diagnostics != nullptr)
        diagnose(*site.options, cworks::Diagnostic::Severity::Warning,
                 at_line(site.type, site.line, what));
}

/// The properties of `<span style="…">` a label can show; the rest is reported.
RunStyle css_style(const std::string& css, const LabelSite& site) {
    RunStyle style;
    std::size_t start = 0;
    while (start < css.size()) {
        const std::size_t end = std::min(css.find(';', start), css.size());
        const std::string entry = cworks::trim(css.substr(start, end - start));
        start = end + 1;
        if (entry.empty()) continue;
        const std::size_t colon = entry.find(':');
        const std::string key = lowercase(cworks::trim(entry.substr(0, colon)));
        const std::string value =
            colon == std::string::npos ? "" : cworks::trim(entry.substr(colon + 1));
        const std::string word = lowercase(value);
        if (key == "color") {
            if (const std::optional<Color> color = cplot::parse_css_color(value)) style.color = color;
            else report(site, "unrecognized colour '" + value + "' in a label (ignored)");
        } else if (key == "font-weight" && (word == "bold" || word == "bolder" || word == "600" ||
                                            word == "700" || word == "800" || word == "900")) {
            style.bold = true;
        } else if (key == "font-style" && (word == "italic" || word == "oblique")) {
            style.italic = true;
        } else if (key == "text-decoration" && word == "underline") {
            style.underline = true;
        } else if (key == "text-decoration" && word == "line-through") {
            style.strike = true;
        } else if (key == "font-family" && word.find("mono") != std::string::npos) {
            style.code = true;
        } else {
            report(site, "the style '" + key + "' of a label's text is not drawn (ignored)");
        }
    }
    return style;
}

/// The style an HTML start tag sets, or nullopt when it sets none.
std::optional<RunStyle> tag_style(const Tag& tag, const LabelSite& site) {
    RunStyle style;
    if (tag.name == "b" || tag.name == "strong") style.bold = true;
    else if (tag.name == "i" || tag.name == "em") style.italic = true;
    else if (tag.name == "u" || tag.name == "ins") style.underline = true;
    else if (tag.name == "s" || tag.name == "strike" || tag.name == "del") style.strike = true;
    else if (tag.name == "code" || tag.name == "tt" || tag.name == "kbd") style.code = true;
    else if (tag.name == "sub") style.script = Script::Sub;
    else if (tag.name == "sup") style.script = Script::Super;
    else if (tag.name == "span") return css_style(attribute(tag.attributes, "style"), site);
    else if (tag.name == "font") {
        const std::string color = attribute(tag.attributes, "color");
        return css_style(color.empty() ? "" : "color:" + color, site);
    } else return std::nullopt;
    return style;
}

/// The length of a Font Awesome icon reference (`fa:fa-car`, `fab:fa-github`)
/// at `at`, or 0. `name` receives the icon's name without its prefix.
std::size_t icon_length(std::string_view text, std::size_t at, std::string& name) {
    if (at > 0 && word_char(text[at - 1])) return 0;
    std::size_t i = at;
    if (text.compare(i, 2, "fa") != 0) return 0;
    i += 2;
    if (i < text.size() && std::string_view("bklrs").find(text[i]) != std::string_view::npos) ++i;
    if (text.compare(i, 4, ":fa-") != 0) return 0;
    i += 4;
    const std::size_t start = i;
    while (i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) ||
                               text[i] == '-' || text[i] == '_'))
        ++i;
    if (i == start) return 0;
    name = std::string(text.substr(start, i - start));
    return i - at;
}

/// Turns the source text into atoms.
class Reader {
public:
    Reader(std::string_view text, bool markdown, const LabelSite& site)
        : text_(text), markdown_(markdown), site_(site) {
        collect_end_tags();
    }

    std::vector<Atom> read() {
        std::size_t i = 0;
        while (i < text_.size()) i = step(i);
        // A label that is nothing but an icon would come out empty: its name
        // says more than a blank box.
        if (!icon_.empty() && !shown_)
            put(icon_);
        return std::move(atoms_);
    }

private:
    /// The names of all end tags in the text, so that `List<data>` can be told
    /// from `<data>…</data>` without a search per tag.
    void collect_end_tags() {
        for (std::size_t i = text_.find("</"); i != std::string_view::npos;
             i = text_.find("</", i + 2)) {
            Tag tag;
            if (read_tag(text_, i, tag)) end_tags_.insert(tag.name);
        }
    }

    void put(std::string_view characters) {
        if (atoms_.empty() || atoms_.back().kind != Atom::Kind::Text) atoms_.push_back({});
        atoms_.back().text += characters;
        if (!shown_)
            shown_ = std::any_of(characters.begin(), characters.end(),
                                 [](char c) { return !space_char(c); });
    }

    void put(Atom::Kind kind, std::string text = {}, RunStyle style = {}) {
        Atom atom;
        atom.kind = kind;
        atom.text = std::move(text);
        atom.style = style;
        atoms_.push_back(std::move(atom));
    }

    /// A line end that only a non-empty line needs, for a block element.
    void fresh_line() {
        for (std::size_t i = atoms_.size(); i-- > 0;) {
            if (atoms_[i].kind == Atom::Kind::Break) return;
            if (atoms_[i].kind == Atom::Kind::Text &&
                atoms_[i].text.find_first_not_of(' ') != std::string::npos) {
                put(Atom::Kind::Break);
                return;
            }
        }
    }

    std::size_t step(std::size_t i) {
        const char c = text_[i];
        if (c == '\n') {
            put(Atom::Kind::Break);
            return i + 1;
        }
        if (c == '\r') return i + 1;
        if (c == '\\' && i + 1 < text_.size()) {
            if (text_[i + 1] == 'n') {
                put(Atom::Kind::Break);
                return i + 2;
            }
            if (markdown_ && std::ispunct(static_cast<unsigned char>(text_[i + 1]))) {
                put(text_.substr(i + 1, 1));
                return i + 2;
            }
        }
        if (c == '<') {
            if (const std::size_t end = tag(i); end != i) return end;
        }
        if (c == '&' || c == '#') {
            std::size_t length = 0;
            if (const std::optional<char32_t> code = read_entity(text_, i, length)) {
                std::string character;
                append_utf8(character, *code);
                put(character);
                return i + length;
            }
        }
        if (c == 'f') {
            std::string name;
            if (const std::size_t length = icon_length(text_, i, name); length != 0) {
                report(site_, "the icon '" + std::string(text_.substr(i, length)) +
                                  "' is not drawn (icons need a font this library does not carry)");
                if (icon_.empty()) icon_ = name;
                return i + length;
            }
        }
        if (c == '$' && text_.compare(i, 2, "$$") == 0) {
            const std::size_t close = text_.find("$$", i + 2);
            if (close != std::string_view::npos && close > i + 2) {
                report(site_, "the formula '" + std::string(text_.substr(i, close + 2 - i)) +
                                  "' is shown as its source text, not as mathematics");
                put(text_.substr(i + 2, close - i - 2));
                return close + 2;
            }
        }
        if (markdown_ && (c == '*' || c == '_')) {
            std::size_t end = i;
            while (end < text_.size() && text_[end] == c) ++end;
            put(Atom::Kind::Mark, std::string(end - i, c));
            marks_.push_back({atoms_.size() - 1, i, end});
            return end;
        }
        put(c == '\t' ? std::string_view(" ") : text_.substr(i, 1));
        return i + 1;
    }

    /// Read the tag at `i`; `i` itself when it is a character after all.
    std::size_t tag(std::size_t i) {
        if (!open_comment_ && text_.compare(i, 4, "<!--") == 0) {
            const std::size_t end = text_.find("-->", i + 4);
            if (end != std::string_view::npos) return end + 3;
            // Nor does a later one end.
            open_comment_ = true;
        }
        Tag tag;
        if (!read_tag(text_, i, tag) || tag.capitalized) return i;
        // `List<S>` is a type, `<S>old</S>` is not.
        if (tag.length == 3 && std::isupper(static_cast<unsigned char>(text_[i + 1])) != 0 &&
            end_tags_.count(tag.name) == 0)
            return i;
        const std::size_t end = i + tag.length;
        if (tag.name == "br") {
            put(Atom::Kind::Break);
            return end;
        }
        if (tag.closing) {
            // An end tag belongs to its start tag; one without is dropped, as
            // a browser drops it, when it names an element at all.
            if (const auto open = std::find(open_.begin(), open_.end(), tag.name);
                open != open_.end()) {
                open_.erase(open);
                put(Atom::Kind::Close, tag.name);
                return end;
            }
            if (!known(tag)) return i;
            if (block_element(tag.name)) fresh_line();
            return end;
        }
        if (std::optional<RunStyle> style = tag_style(tag, site_)) {
            // Tags nested deeper than there are styles to set add nothing,
            // and each costs a look at all of them.
            if (open_.size() >= kDeepestNesting) return end;
            open_.push_back(tag.name);
            put(Atom::Kind::Open, tag.name, *style);
            return end;
        }
        // A word in angle brackets is an element only when it is written as
        // one: with attributes, with an end tag, or one that has none.
        const bool element = std::binary_search(std::begin(kOtherElements),
                                                std::end(kOtherElements), tag.name);
        if (!element || (tag.attributes.empty() && !void_element(tag.name) &&
                         end_tags_.count(tag.name) == 0))
            return i;
        const bool code = tag.name == "script" || tag.name == "style";
        report(site_, "the HTML element <" + tag.name +
                          (code ? "> and its content are left out" : "> is not drawn (its text is kept)"));
        if (block_element(tag.name)) fresh_line();
        if (tag.name == "li") put("\xE2\x80\xA2 "); // a bullet
        if (tag.name == "img") put(attribute(tag.attributes, "alt"));
        if (code) {
            // Not text: skip to the end tag.
            const std::size_t close = text_.find("</" + tag.name, end);
            return close == std::string_view::npos ? text_.size() : close;
        }
        return end;
    }

    static bool known(const Tag& tag) {
        return std::binary_search(std::begin(kOtherElements), std::end(kOtherElements),
                                  tag.name) ||
               tag_style(tag, LabelSite{}).has_value();
    }

public:
    /// A run of emphasis marks and where it stands in the text.
    struct MarkAt {
        std::size_t atom = 0;
        std::size_t begin = 0;
        std::size_t end = 0;
    };
    const std::vector<MarkAt>& marks() const { return marks_; }

private:
    std::string_view text_;
    bool markdown_;
    LabelSite site_;
    std::vector<Atom> atoms_;
    std::vector<MarkAt> marks_;
    std::vector<std::string> open_; ///< the style tags still open
    std::set<std::string, std::less<>> end_tags_;
    std::string icon_;
    bool shown_ = false;
    bool open_comment_ = false; ///< a comment was met that never ends
};

// -- Markdown emphasis --------------------------------------------------------

/// Pair the runs of `*` and `_` by CommonMark's delimiter rules, so that
/// `snake_case_name` stays itself and `**a *b* c**` nests. `openers_bottom`
/// is CommonMark's bound on how far back a closer looks: it keeps a text of
/// nothing but marks linear.
void resolve_emphasis(std::string_view text, const std::vector<Reader::MarkAt>& marks,
                      std::vector<Atom>& atoms) {
    struct Delimiter {
        char mark = '*';
        std::size_t count = 0;    ///< marks not yet used
        std::size_t original = 0; ///< marks as written
        bool can_open = false;
        bool can_close = false;
        std::size_t previous = 0; ///< list of the delimiters still in play
        std::size_t next = 0;
    };
    const std::size_t none = marks.size();
    std::vector<Delimiter> list(marks.size());
    const auto blank = [](char c) { return space_char(c); };
    const auto punctuation = [](char c) {
        return std::ispunct(static_cast<unsigned char>(c)) != 0;
    };
    for (std::size_t k = 0; k < marks.size(); ++k) {
        const auto [atom, begin, end] = marks[k];
        const char before = begin == 0 ? ' ' : text[begin - 1];
        const char after = end >= text.size() ? ' ' : text[end];
        const bool left = !blank(after) && (!punctuation(after) || blank(before) ||
                                            punctuation(before));
        const bool right = !blank(before) && (!punctuation(before) || blank(after) ||
                                              punctuation(after));
        Delimiter& d = list[k];
        d.mark = text[begin];
        d.count = d.original = end - begin;
        d.can_open = d.mark == '*' ? left : left && (!right || punctuation(before));
        d.can_close = d.mark == '*' ? right : right && (!left || punctuation(after));
        d.previous = k == 0 ? none : k - 1;
        d.next = k + 1;
    }
    const auto unlink = [&](std::size_t k) {
        if (list[k].previous != none) list[list[k].previous].next = list[k].next;
        if (list[k].next != none) list[list[k].next].previous = list[k].previous;
    };
    // Per mark, whether the closer can also open, and its length modulo 3.
    // A bottom is the delimiter below which no opener is left, plus one.
    std::array<std::size_t, 12> bottoms{};
    std::size_t closer = marks.empty() ? none : 0;
    while (closer != none) {
        Delimiter& c = list[closer];
        if (!c.can_close || c.count == 0) {
            closer = c.next;
            continue;
        }
        std::size_t& bottom = bottoms[(c.mark == '_' ? 6U : 0U) + (c.can_open ? 3U : 0U) +
                                      c.original % 3];
        std::size_t opener = c.previous;
        bool found = false;
        while (opener != none && opener + 1 > bottom) {
            const Delimiter& o = list[opener];
            const bool odd = (o.can_close || c.can_open) && (o.original + c.original) % 3 == 0 &&
                             !(o.original % 3 == 0 && c.original % 3 == 0);
            if (o.mark == c.mark && o.can_open && o.count > 0 && !odd) {
                found = true;
                break;
            }
            opener = o.previous;
        }
        if (!found) {
            bottom = closer;
            const std::size_t next = c.next;
            if (!c.can_open) unlink(closer);
            closer = next;
            continue;
        }
        const bool strong = list[opener].count >= 2 && c.count >= 2;
        const std::size_t used = strong ? 2 : 1;
        Atom& from = atoms[marks[opener].atom];
        Atom& to = atoms[marks[closer].atom];
        ++(strong ? from.strong_on : from.em_on);
        ++(strong ? to.strong_off : to.em_off);
        list[opener].count -= used;
        c.count -= used;
        // Whatever stands between the two is inside them and pairs no more.
        for (std::size_t k = c.previous; k != opener && k != none; k = list[k].previous) unlink(k);
        if (list[opener].count == 0) unlink(opener);
        if (c.count == 0) {
            const std::size_t next = c.next;
            unlink(closer);
            closer = next;
        }
    }
    for (std::size_t k = 0; k < marks.size(); ++k) atoms[marks[k].atom].left_over = list[k].count;
}

// -- atoms to lines of runs -----------------------------------------------------

/// Add one character run to a line, joining it with the last one where the
/// style is the same, and runs of spaces to one.
void append_run(RichLine& line, std::string_view text, const RunStyle& style) {
    for (const char c : text) {
        if (c == ' ') {
            const bool at_start = line.empty();
            const bool after_space = !line.empty() && line.back().text.back() == ' ';
            if (at_start || after_space) continue;
        }
        if (line.empty() || !(line.back().style == style)) line.push_back({std::string(), style});
        line.back().text.push_back(c);
    }
}

void finish_line(RichText& out, RichLine&& line) {
    while (!line.empty() && line.back().text.back() == ' ') {
        line.back().text.pop_back();
        if (line.back().text.empty()) line.pop_back();
    }
    out.lines.push_back(std::move(line));
}

RunStyle combined(const RunStyle& outer, const RunStyle& inner) {
    RunStyle style = outer;
    style.bold = outer.bold || inner.bold;
    style.italic = outer.italic || inner.italic;
    style.underline = outer.underline || inner.underline;
    style.strike = outer.strike || inner.strike;
    style.code = outer.code || inner.code;
    if (inner.script != Script::None) style.script = inner.script;
    if (inner.color) style.color = inner.color;
    return style;
}

RichText to_lines(const std::vector<Atom>& atoms) {
    RichText out;
    RichLine line;
    struct Open {
        std::string name;
        RunStyle style;
    };
    std::vector<Open> tags;
    int strong = 0;
    int em = 0;
    RunStyle current;
    const auto restyle = [&] {
        current = RunStyle{};
        for (const Open& tag : tags) current = combined(current, tag.style);
        current.bold = current.bold || strong > 0;
        current.italic = current.italic || em > 0;
    };
    for (const Atom& atom : atoms) {
        switch (atom.kind) {
        case Atom::Kind::Text:
            append_run(line, atom.text, current);
            break;
        case Atom::Kind::Break:
            finish_line(out, std::move(line));
            line = RichLine{};
            break;
        case Atom::Kind::Open:
            tags.push_back({atom.text, atom.style});
            restyle();
            break;
        case Atom::Kind::Close:
            for (std::size_t i = tags.size(); i-- > 0;)
                if (tags[i].name == atom.text) {
                    tags.erase(tags.begin() + static_cast<std::ptrdiff_t>(i));
                    break;
                }
            restyle();
            break;
        case Atom::Kind::Mark:
            strong -= atom.strong_off;
            em -= atom.em_off;
            restyle();
            append_run(line, std::string(atom.left_over, atom.text.front()), current);
            strong += atom.strong_on;
            em += atom.em_on;
            restyle();
            break;
        }
    }
    finish_line(out, std::move(line));
    // Blank lines around the text are how a Markdown string is laid out in
    // the source, not part of it.
    while (out.lines.size() > 1 && out.lines.back().empty()) out.lines.pop_back();
    std::size_t blank = 0;
    while (blank + 1 < out.lines.size() && out.lines[blank].empty()) ++blank;
    out.lines.erase(out.lines.begin(), out.lines.begin() + static_cast<std::ptrdiff_t>(blank));
    return out;
}

// -- measuring and wrapping --------------------------------------------------

constexpr double kScriptScale = 0.72;
constexpr double kCodeScale = 0.92;
/// Every fixed-width face the code font names sets its characters this wide.
constexpr double kCodeAdvance = 0.6;
constexpr const char* kCodeFamily = "Menlo, Consolas, Liberation Mono, monospace";

Font run_font(const Font& base, const RunStyle& style) {
    Font font = base;
    if (style.bold) font.weight = cplot::FontWeight::Bold;
    if (style.italic) font.style = cplot::FontStyle::Italic;
    if (style.code) {
        font.family = kCodeFamily;
        font.size *= kCodeScale;
    }
    if (style.script != Script::None) font.size *= kScriptScale;
    return font;
}

double run_width(std::string_view text, const Font& base, const RunStyle& style) {
    const Font font = run_font(base, style);
    if (style.code) return kCodeAdvance * font.size * static_cast<double>(cworks::code_points(text));
    return text_width(text, font);
}

/// Decode the character at `at` of valid UTF-8 and step past it.
char32_t next_character(std::string_view text, std::size_t& at) {
    const auto lead = static_cast<unsigned char>(text[at++]);
    if (lead < 0x80) return lead;
    const int more = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : 1;
    char32_t code = lead & (0x3FU >> more);
    for (int k = 0; k < more && at < text.size(); ++k, ++at)
        code = (code << 6) | (static_cast<unsigned char>(text[at]) & 0x3FU);
    return code;
}

/// Whether `code` is written into the character before it: a combining mark,
/// a variation selector, a joiner, an emoji's skin tone. No line begins with
/// one.
bool joins_previous(char32_t code) {
    const auto in = [code](char32_t low, char32_t high) { return code >= low && code <= high; };
    return in(0x0300, 0x036F) || in(0x0483, 0x0489) || in(0x0591, 0x05BD) || in(0x064B, 0x065F) ||
           in(0x093A, 0x094F) || in(0x0E31, 0x0E3A) || in(0x0E47, 0x0E4E) || in(0x1AB0, 0x1AFF) ||
           in(0x1DC0, 0x1DFF) || in(0x20D0, 0x20FF) || in(0x3099, 0x309A) || in(0xFE00, 0xFE0F) ||
           in(0xFE20, 0xFE2F) || in(0x1F3FB, 0x1F3FF) || in(0xE0020, 0xE007F) ||
           in(0xE0100, 0xE01EF) || code == 0x200D;
}

bool regional_indicator(char32_t code) { return code >= 0x1F1E6 && code <= 0x1F1FF; }

/// One character of a line on its way to being wrapped.
struct Glyph {
    std::size_t run = 0;    ///< the run it belongs to
    std::size_t begin = 0;  ///< its bytes in that run
    std::size_t end = 0;
    double x = 0.0;         ///< where it starts on the unwrapped line
    bool space = false;
    bool may_split = false; ///< a line may be forced to begin with it
};

/// Wrap one line at `limit` px and append the pieces to `out`. A word may stay
/// wider than that up to `hard`, and is cut beyond it.
void wrap_line(const RichLine& line, const Font& font, double limit, double hard, std::vector<RichLine>& out) {
    std::vector<Glyph> glyphs;
    std::u32string characters;
    double x = 0.0;
    std::size_t flags = 0; // regional indicators in a row, for their pairs
    for (std::size_t r = 0; r < line.size(); ++r) {
        const std::string& text = line[r].text;
        std::size_t at = 0;
        while (at < text.size()) {
            Glyph glyph;
            glyph.run = r;
            glyph.begin = at;
            const char32_t code = next_character(text, at);
            glyph.end = at;
            glyph.x = x;
            glyph.space = code == U' ';
            const char32_t previous = characters.empty() ? 0 : characters.back();
            flags = regional_indicator(code) ? flags + 1 : 0;
            glyph.may_split = !joins_previous(code) && previous != 0x200D &&
                              !(regional_indicator(code) && flags % 2 == 0);
            x += run_width(std::string_view(text).substr(glyph.begin, glyph.end - glyph.begin),
                           font, line[r].style);
            glyphs.push_back(glyph);
            characters.push_back(code);
        }
    }
    if (x <= limit + 1e-9) {
        out.push_back(line);
        return;
    }
    const std::size_t n = glyphs.size();
    const auto left_of = [&](std::size_t i) { return i < n ? glyphs[i].x : x; };
    const auto emit = [&](std::size_t begin, std::size_t end) {
        while (begin < end && glyphs[begin].space) ++begin;
        while (end > begin && glyphs[end - 1].space) --end;
        RichLine piece;
        std::size_t i = begin;
        while (i < end) {
            const std::size_t run = glyphs[i].run;
            std::size_t j = i;
            while (j < end && glyphs[j].run == run) ++j;
            piece.push_back({line[run].text.substr(glyphs[i].begin,
                                                   glyphs[j - 1].end - glyphs[i].begin),
                             line[run].style});
            i = j;
        }
        if (!piece.empty()) out.push_back(std::move(piece));
    };
    // The width of the text [begin, end) without the spaces that end it.
    const auto width_of = [&](std::size_t begin, std::size_t end) {
        while (end > begin && glyphs[end - 1].space) --end;
        return left_of(end) - left_of(begin);
    };
    std::size_t start = 0;       // where the current line begins
    std::size_t candidate = 0;   // the last opportunity that still fits
    const auto place = [&](std::size_t position) {
        // [start, position) is the current line if it ended here.
        if (width_of(start, position) > limit + 1e-9 && candidate > start) {
            emit(start, candidate);
            start = candidate;
            while (start < position && glyphs[start].space) ++start;
        }
        // One word alone, too wide even so: cut it where a character ends.
        while (width_of(start, position) > hard + 1e-9) {
            std::size_t cut = start + 1;
            while (cut < position && left_of(cut + 1) - left_of(start) <= hard + 1e-9) ++cut;
            while (cut > start + 1 && !glyphs[cut].may_split) --cut;
            if (cut == start + 1)
                while (cut < position && !glyphs[cut].may_split) ++cut;
            if (cut >= position) break;
            emit(start, cut);
            start = cut;
        }
        candidate = position;
    };
    for (const cplot::LineBreak& at : cplot::line_breaks(characters))
        if (glyphs[at.position].may_split) place(at.position);
    place(n);
    emit(start, n);
}

} // namespace

// -- RichText -------------------------------------------------------------------

bool RichText::empty() const {
    return std::all_of(lines.begin(), lines.end(),
                       [](const RichLine& line) { return line.empty(); });
}

std::string RichText::plain(std::string_view separator) const {
    std::string out;
    bool first = true;
    for (const RichLine& line : lines) {
        if (line.empty()) continue;
        if (!first) out += separator;
        first = false;
        for (const TextRun& run : line) out += run.text;
    }
    return out;
}

RichText parse_label(std::string_view source, const LabelSite& site, LabelSyntax syntax) {
    while (!source.empty() && space_char(source.front())) source.remove_prefix(1);
    while (!source.empty() && space_char(source.back())) source.remove_suffix(1);
    bool markdown = false;
    if (syntax.quotes && source.size() >= 2 && source.front() == '"' && source.back() == '"')
        source = source.substr(1, source.size() - 2);
    if (syntax.markdown) {
        std::string_view inner = source;
        while (!inner.empty() && space_char(inner.front())) inner.remove_prefix(1);
        while (!inner.empty() && space_char(inner.back())) inner.remove_suffix(1);
        if (inner.size() >= 2 && inner.front() == '`' && inner.back() == '`') {
            source = inner.substr(1, inner.size() - 2);
            markdown = true;
        }
    }
    // The document's text is valid already; a caller's own may not be, and
    // everything below counts on it.
    std::string repaired;
    if (!cworks::valid_utf8(source)) {
        repaired = cworks::xml_safe_text(source);
        source = repaired;
    }
    Reader reader(source, markdown, site);
    std::vector<Atom> atoms = reader.read();
    if (markdown) resolve_emphasis(source, reader.marks(), atoms);
    return to_lines(atoms);
}

RichText literal_label(std::string_view text) {
    RichText out;
    std::size_t start = 0;
    while (true) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        RichLine line;
        if (end > start) line.push_back({std::string(text.substr(start, end - start)), {}});
        out.lines.push_back(std::move(line));
        if (end == text.size()) return out;
        start = end + 1;
    }
}

std::string plain_text(std::string_view source, const LabelSite& site, LabelSyntax syntax,
                       std::string_view separator) {
    return parse_label(source, site, syntax).plain(separator);
}

// -- Label ----------------------------------------------------------------------

Label::Label(const RichText& text, LabelStyle style) : font_(std::move(style.font)) {
    line_height_ = style.line_height > 0.0 ? style.line_height : font_.size * 1.35;
    if (text.empty()) return;
    std::vector<RichLine> wrapped;
    const double limit = style.wrap_width;
    const double hard = style.long_words == LongWords::Break ? limit
                        : style.longest_word > 0.0           ? std::max(style.longest_word, limit)
                                                             : 3.0 * limit;
    for (const RichLine& line : text.lines) {
        if (limit > 0.0 && !line.empty())
            wrap_line(line, font_, limit, hard, wrapped);
        else
            wrapped.push_back(line);
    }
    lines_.reserve(wrapped.size());
    for (RichLine& runs : wrapped) {
        Line line;
        line.widths.reserve(runs.size());
        for (const TextRun& run : runs) {
            line.widths.push_back(run_width(run.text, font_, run.style));
            line.width += line.widths.back();
        }
        line.runs = std::move(runs);
        width_ = std::max(width_, line.width);
        lines_.push_back(std::move(line));
    }
}

std::vector<std::string> Label::line_texts() const {
    std::vector<std::string> out;
    out.reserve(lines_.size());
    for (const Line& line : lines_) {
        std::string text;
        for (const TextRun& run : line.runs) text += run.text;
        out.push_back(std::move(text));
    }
    return out;
}

std::string Label::text() const { return cworks::joined(line_texts(), " "); }

std::size_t Label::run_count() const {
    std::size_t runs = 0;
    for (const Line& line : lines_) runs += line.runs.size();
    return runs;
}

double Label::top_of(Point anchor, VAlign valign) const {
    switch (valign) {
    case VAlign::Top: return anchor.y;
    case VAlign::Middle: return anchor.y - height() / 2.0;
    case VAlign::Bottom: return anchor.y - height();
    case VAlign::Baseline: break;
    }
    // The first baseline lies on the anchor: 0.24 of the size below the
    // middle of its line (0.74 ascent, 0.26 descent).
    return anchor.y - 0.24 * font_.size - line_height_ / 2.0;
}

RectF Label::bounds(Point anchor, HAlign halign, VAlign valign) const {
    double left = anchor.x;
    if (halign == HAlign::Center) left -= width_ / 2.0;
    else if (halign == HAlign::Right) left -= width_;
    return RectF{left, top_of(anchor, valign), width_, height()};
}

void Label::draw(Canvas& canvas, Point anchor, Color color, HAlign halign, VAlign valign,
                 double rotation) const {
    double sine = 0.0;
    double cosine = 1.0;
    if (rotation != 0.0) ckplots::math::sincos_deg(rotation, sine, cosine);
    // Where a point of the unrotated block lies once it is turned.
    const auto turned = [&](double x, double y) {
        if (rotation == 0.0) return Point{x, y};
        const double dx = x - anchor.x;
        const double dy = y - anchor.y;
        return Point{anchor.x + dx * cosine - dy * sine, anchor.y + dx * sine + dy * cosine};
    };
    const double top = top_of(anchor, valign);
    for (std::size_t i = 0; i < lines_.size(); ++i) {
        const Line& line = lines_[i];
        if (line.runs.empty()) continue;
        const double middle = top + (static_cast<double>(i) + 0.5) * line_height_;
        const bool plain = line.runs.size() == 1 && line.runs.front().style.script == Script::None &&
                           !line.runs.front().style.underline && !line.runs.front().style.strike &&
                           !line.runs.front().style.code;
        if (plain) {
            // One run is one text element that carries the alignment itself,
            // so it stays centred even where the viewer's font is another.
            const TextRun& run = line.runs.front();
            canvas.text(turned(anchor.x, middle), run.text, run_font(font_, run.style),
                        run.style.color.value_or(color), halign, VAlign::Middle, rotation);
            continue;
        }
        double x = anchor.x;
        if (halign == HAlign::Center) x -= line.width / 2.0;
        else if (halign == HAlign::Right) x -= line.width;
        const double baseline = middle + 0.24 * font_.size;
        for (std::size_t r = 0; r < line.runs.size(); ++r) {
            const TextRun& run = line.runs[r];
            const Color run_color = run.style.color.value_or(color);
            double y = baseline;
            if (run.style.script == Script::Sub) y += 0.18 * font_.size;
            if (run.style.script == Script::Super) y -= 0.34 * font_.size;
            // SVG drops the spaces a text element begins or ends with, so the
            // space between two runs is a distance and never part of a text.
            const std::size_t first = run.text.find_first_not_of(' ');
            if (first != std::string::npos) {
                const std::size_t last = run.text.find_last_not_of(' ');
                const double indent = run_width(run.text.substr(0, first), font_, run.style);
                canvas.text(turned(x + indent, y), run.text.substr(first, last + 1 - first),
                            run_font(font_, run.style), run_color, HAlign::Left,
                            VAlign::Baseline, rotation);
            }
            const double right = x + line.widths[r];
            const double size = run_font(font_, run.style).size;
            ShapeStyle rule;
            rule.stroke = run_color;
            rule.stroke_width = std::max(0.6, size * 0.07);
            if (run.style.underline)
                canvas.line(turned(x, y + 0.13 * size), turned(right, y + 0.13 * size), rule);
            if (run.style.strike)
                canvas.line(turned(x, y - 0.27 * size), turned(right, y - 0.27 * size), rule);
            x = right;
        }
    }
}

void Label::draw_masked(Canvas& canvas, Point anchor, Color color, Color mask, HAlign halign,
                        VAlign valign) const {
    if (lines_.empty()) return;
    const RectF box = bounds(anchor, halign, valign);
    // The backdrop reaches 3 px past the characters themselves, not past the
    // line height, which has the space between lines in it.
    const double slack = (line_height_ - font_.size) / 2.0 - 3.0;
    ShapeStyle backdrop;
    backdrop.fill = mask.with_alpha(0.75);
    canvas.rect(RectF{box.x - 3.0, box.y + slack, box.w + 6.0, box.h - 2.0 * slack}, backdrop);
    draw(canvas, anchor, color, halign, valign);
}

Label make_label(std::string_view source, const LabelSite& site, LabelStyle style,
                 LabelSyntax syntax) {
    return Label(parse_label(source, site, syntax), std::move(style));
}

} // namespace cdiagram::detail
