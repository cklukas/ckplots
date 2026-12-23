// ckplots cdiagram — what a flowchart says: the parser
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Two layers. Cursor is the tokenizer: it reads one lexical element at a
// place — an id, a link, a quoted text, a block of properties — by the rules
// of Mermaid's lexer, and leaves the place alone when there is none. Parser is
// the grammar: it asks for the elements a rule allows, collects a whole
// statement before it changes the model, and reports what it could not read.
//
// Mermaid's lexer has a few rules an author does not expect, and they matter
// here because other renderers follow them: `A---oB` ends in a circle and
// names a node "B", a `-` belongs to an id only when no second one, no `.` and
// no `>` follows, and `end` always closes a subgraph.

#include <algorithm>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <utility>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "flow_model.hpp"

namespace cdiagram::detail::flow {

namespace {

/// Mermaid's own limit: more dashes than this make a link no longer.
constexpr int kLongestLink = 10;

bool blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

bool letter_or_digit(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           static_cast<unsigned char>(c) >= 0x80;
}

/// A link as it is written: `-->`, `x==x`, `-. ` with its text still to come.
struct Link {
    Stroke stroke = Stroke::Normal;
    Marker start = Marker::None;
    Marker end = Marker::None;
    int length = 1;
    bool opens_text = false; ///< `--`, `==` or `-.`: text follows, then a link
    bool letter = false;     ///< its end is an `o` or `x` with a name right behind it
};

struct Property {
    std::string key;
    std::string value; ///< without quotes
    bool quoted = false;
};

/// The tokenizer: a place in the text of one statement. No source may take
/// more than linear time, so what was looked for to the end of the text and is
/// not there is not looked for again.
class Cursor {
public:
    Cursor(std::string_view text, std::size_t line) : s_(text), line_(line) {
        for (std::size_t at = s_.find('\n'); at != std::string_view::npos; at = s_.find('\n', at + 1))
            line_ends_.push_back(at);
    }

    bool done() {
        skip_blanks();
        return at_ >= s_.size();
    }
    void skip_blanks() {
        while (at_ < s_.size() && blank(s_[at_])) ++at_;
    }
    /// The source line of the current place.
    std::size_t line() const {
        return line_ + static_cast<std::size_t>(std::lower_bound(line_ends_.begin(), line_ends_.end(), at_) -
                                                line_ends_.begin());
    }
    std::string rest() const { return std::string(s_.substr(at_)); }
    std::size_t place() const { return at_; }
    void move_to(std::size_t place) { at_ = place; }
    char peek(std::size_t ahead = 0) const { return at_ + ahead < s_.size() ? s_[at_ + ahead] : '\0'; }

    bool take(std::string_view token) {
        if (s_.compare(at_, token.size(), token) != 0) return false;
        at_ += token.size();
        return true;
    }

    /// A node's id, or a class name behind `:::`; empty when none begins here.
    std::string id() {
        const std::size_t begin = at_;
        while (at_ < s_.size()) {
            const char c = s_[at_], next = at_ + 1 < s_.size() ? s_[at_ + 1] : '\0';
            const bool lone_and = c == '&' && (next == '\0' || blank(next) || at_ == begin);
            if (letter_or_digit(c) || (std::string_view("!\"#$%&'*+.`?\\/_,").find(c) != std::string_view::npos && !lone_and)) {
                ++at_;
            } else if (c == '-' ? next != '-' && next != '>' && next != '.' && next != '\0'
                                : c == '=' ? next != '='
                                           : c == ':' && s_.compare(at_, 3, ":::") != 0) {
                ++at_;
            } else {
                break;
            }
        }
        return std::string(s_.substr(begin, at_ - begin));
    }

    /// The link that begins at the current place, if one does.
    std::optional<Link> link() {
        std::size_t next = 0;
        const std::optional<Link> found = link_at(at_, next);
        if (found) at_ = next;
        return found;
    }

    /// The text of a link opened by `open`, up to and with the link that
    /// closes it, whose end and length are taken over. Nothing when it is
    /// never closed.
    std::optional<std::string> link_text(Link& open) {
        skip_blanks();
        const auto closes = [&](std::size_t at, std::size_t& next) {
            const std::optional<Link> found = link_at(at, next);
            if (!found || found->opens_text || found->stroke != open.stroke) return false;
            open.end = found->end;
            open.length = found->length;
            open.letter = found->letter;
            open.opens_text = false;
            return true;
        };
        const std::size_t begin = at_;
        std::size_t next = 0;
        if (const std::size_t quoted = quote_end(at_); quoted != std::string_view::npos) {
            std::size_t at = quoted;
            while (at < s_.size() && blank(s_[at])) ++at;
            if (closes(at, next)) {
                at_ = next;
                return std::string(s_.substr(begin, quoted - begin));
            }
        }
        bool& unclosed = unclosed_[static_cast<std::size_t>(open.stroke)];
        for (std::size_t at = begin; at < s_.size() && !unclosed; ++at) {
            // A marker at the closing link's left belongs to the text.
            const char c = s_[at];
            if (c != '-' && c != '=' && c != '.') continue;
            if (closes(at, next)) {
                at_ = next;
                return cworks::trim(std::string(s_.substr(begin, at - begin)));
            }
            while (at + 1 < s_.size() && s_[at + 1] == c && !(c == '-' && at + 2 < s_.size() && s_[at + 2] == '.')) ++at;
        }
        unclosed = true;
        return std::nullopt;
    }

    /// `|text|` behind a link.
    std::optional<std::string> pipe_text() {
        if (peek() != '|') return std::nullopt;
        std::size_t at = at_ + 1;
        while (at < s_.size() && blank(s_[at])) ++at;
        if (const std::size_t quoted = quote_end(at); quoted != std::string_view::npos) at = quoted;
        const std::size_t close = s_.find('|', at);
        if (close == std::string_view::npos) return std::nullopt;
        const std::string text = cworks::trim(std::string(s_.substr(at_ + 1, close - at_ - 1)));
        at_ = close + 1;
        return text;
    }

    /// The id in front of a link: `e1@` in `A e1@--> B`.
    std::optional<std::string> edge_id() {
        // A link right here has none, and can be long.
        std::size_t at = at_, link_end = 0;
        if (link_at(at, link_end)) return std::nullopt;
        while (at < s_.size() && !blank(s_[at]) && s_[at] != '"' && s_[at] != '@') ++at;
        std::size_t next = 0;
        if (at == at_ || at >= s_.size() || s_[at] != '@' || !link_at(at + 1, next)) return std::nullopt;
        const std::string id(s_.substr(at_, at - at_));
        at_ = at + 1;
        return id;
    }

    /// The text of a node from the current place, behind its opening bracket,
    /// up to `closer`, which is taken as well. With `paired`, brackets in the
    /// text come in pairs, and the closer is the first one outside of them.
    /// Without, it is the first of all; `limit` is how far to look then.
    std::optional<std::string> bracket_text(std::string_view closer, bool paired,
                                            std::size_t limit = std::string_view::npos) {
        const auto closes = [&](std::size_t at) { return s_.compare(at, closer.size(), closer) == 0; };
        const auto cut = [&](std::size_t end) {
            const std::string text = cworks::trim(std::string(s_.substr(at_, end - at_)));
            at_ = end + closer.size();
            return text;
        };
        if (!paired) {
            const std::size_t end = s_.substr(0, limit).find(closer, at_);
            if (end == std::string_view::npos) return std::nullopt;
            return cut(end);
        }
        // Quoted: everything up to the quote in front of the closing bracket.
        std::size_t begin = at_;
        while (begin < s_.size() && blank(s_[begin])) ++begin;
        if (const std::size_t quoted = quote_end(begin); quoted != std::string_view::npos) {
            std::size_t at = quoted;
            while (at < s_.size() && blank(s_[at])) ++at;
            if (closes(at)) return cut(at);
        }
        constexpr std::size_t kLongest = 8000; // as far as a statement spans lines
        std::string open;
        const std::size_t end = std::min(s_.size(), at_ + kLongest);
        for (std::size_t at = at_; at < end; ++at) {
            if (open.empty() && closes(at)) return cut(at);
            const char c = s_[at];
            if (c == '[' || c == '(' || c == '{') {
                open.push_back(c == '[' ? ']' : c == '(' ? ')' : '}');
            } else if (c == ']' || c == ')' || c == '}') {
                if (open.empty() || open.back() != c) return std::nullopt;
                open.pop_back();
            }
        }
        return std::nullopt;
    }

    /// The properties in `{ … }`, the brace already taken: `key: value` pairs
    /// apart by commas or line ends. Nothing when the brace is never closed.
    std::optional<std::vector<Property>> properties() {
        std::vector<Property> found;
        while (true) {
            while (at_ < s_.size() && (blank(s_[at_]) || s_[at_] == ',')) ++at_;
            if (at_ >= s_.size()) return std::nullopt;
            if (take("}")) return found;
            Property property;
            const std::size_t begin = at_;
            while (at_ < s_.size() && s_[at_] != ':' && s_[at_] != ',' && s_[at_] != '}' && s_[at_] != '\n') ++at_;
            property.key = unquote(cworks::trim(std::string(s_.substr(begin, at_ - begin))));
            if (take(":")) {
                while (at_ < s_.size() && (s_[at_] == ' ' || s_[at_] == '\t')) ++at_;
                property.quoted = peek() == '"';
                property.value = property_value();
            }
            found.push_back(std::move(property));
        }
    }

private:
    std::string property_value() {
        const char quote = peek();
        if (quote == '"' || quote == '\'') {
            std::string value;
            for (std::size_t at = at_ + 1; at < s_.size(); ++at) {
                if (quote == '"' && s_[at] == '\\' && at + 1 < s_.size() &&
                    (s_[at + 1] == '"' || s_[at + 1] == '\\')) {
                    value.push_back(s_[++at]);
                } else if (s_[at] == quote) {
                    at_ = at + 1;
                    return value;
                } else {
                    value.push_back(s_[at]);
                }
            }
        }
        const std::size_t begin = at_;
        while (at_ < s_.size() && s_[at_] != ',' && s_[at_] != '}' && s_[at_] != '\n') ++at_;
        return cworks::trim(std::string(s_.substr(begin, at_ - begin)));
    }

    /// Past the quote that closes the one at `at`; npos when none opens there.
    std::size_t quote_end(std::size_t at) {
        if (at >= s_.size() || s_[at] != '"') return std::string_view::npos;
        // A Markdown string, "`…`", may hold quotes of its own.
        const bool markdown = at + 1 < s_.size() && s_[at + 1] == '`';
        if (no_quote_[markdown ? 1 : 0]) return std::string_view::npos;
        const std::string_view end = markdown ? "`\"" : "\"";
        const std::size_t close = s_.find(end, at + (markdown ? 2 : 1));
        if (close != std::string_view::npos) return close + end.size();
        no_quote_[markdown ? 1 : 0] = true;
        return close;
    }

    static Marker marker(char c) {
        return c == '>' ? Marker::Arrow : c == 'o' ? Marker::Circle : c == 'x' ? Marker::Cross : Marker::None;
    }

    std::optional<Link> link_at(std::size_t at, std::size_t& next) const {
        const auto run = [&](char c) {
            std::size_t n = 0;
            while (at + n < s_.size() && s_[at + n] == c) ++n;
            return n;
        };
        const auto here = [&](std::size_t i) { return i < s_.size() ? s_[i] : '\0'; };
        Link link;
        if (const char c = here(at); c == 'x' || c == 'o' || c == '<') {
            link.start = c == '<' ? Marker::Arrow : marker(c);
            ++at;
        }
        // The marker at the end, and whether it swallows the first letter of
        // what the author may have meant as a name.
        const auto finish = [&](std::size_t end) {
            const char c = here(end);
            link.end = marker(c);
            next = link.end == Marker::None ? end : end + 1;
            link.letter = (c == 'o' || c == 'x') && letter_or_digit(here(next));
            return link;
        };
        const auto spans = [](std::size_t n) {
            return static_cast<int>(std::min<std::size_t>(n, kLongestLink));
        };
        if (const std::size_t n = run('~'); n >= 3) {
            link.stroke = Stroke::Invisible;
            link.length = spans(n - 2);
            next = at + n;
            return link;
        }
        const std::size_t dots_at = here(at) == '-' && here(at + 1) == '.' ? at + 1 : at;
        if (here(dots_at) == '.') {
            std::size_t dots = 0;
            while (here(dots_at + dots) == '.') ++dots;
            link.stroke = Stroke::Dotted;
            link.length = spans(dots);
            if (here(dots_at + dots) == '-') return finish(dots_at + dots + 1);
            if (dots_at == at || dots != 1) return std::nullopt;
            link.opens_text = true;
            next = dots_at + 1;
            return link;
        }
        const char body = here(at);
        if (body != '-' && body != '=') return std::nullopt;
        const std::size_t n = run(body);
        if (n < 2) return std::nullopt;
        if (body == '=') link.stroke = Stroke::Thick;
        if (marker(here(at + n)) != Marker::None) {
            link.length = spans(n - 1);
            return finish(at + n);
        }
        link.opens_text = n == 2;
        link.length = spans(n == 2 ? 1 : n - 2);
        next = at + n;
        return link;
    }

    std::string_view s_;
    std::size_t line_ = 0;
    std::size_t at_ = 0;
    std::vector<std::size_t> line_ends_{};
    bool unclosed_[4] = {};  ///< by stroke: no link of this kind closes a text any more
    bool no_quote_[2] = {};  ///< no quote, plain or Markdown, closes any more
};

/// A node as one statement mentions it.
struct Mention {
    std::string id;
    std::optional<std::string> text{};
    std::optional<Shape> shape{};
    std::vector<std::string> classes{};
    std::vector<Property> properties{};
    std::size_t line = 0;
};

struct Written {
    Link link{};
    std::string id;
    std::string text;
    std::size_t line = 0;
    std::vector<Mention> to{};
};

std::optional<FlowDir> direction(std::string_view word) {
    if (word == "TB" || word == "TD" || word == "v") return FlowDir::Down;
    if (word == "BT" || word == "^") return FlowDir::Up;
    if (word == "LR" || word == ">") return FlowDir::Right;
    if (word == "RL" || word == "<") return FlowDir::Left;
    return std::nullopt;
}

/// Cut the first word off `text`.
std::string first_word(std::string& text) {
    const std::size_t end = std::min(text.find_first_of(" \t\n"), text.size());
    const std::string word = text.substr(0, end);
    text = cworks::trim(text.substr(end));
    return word;
}

class Parser {
public:
    Parser(const Document& document, const RenderOptions& options)
        : document_(document), options_(options) {}

    Model run() {
        static const std::vector<std::string> known{"subgraph", "end",   "direction", "classDef",
                                                    "class",    "style", "linkStyle", "click"};
        const std::vector<SourceLine>& statements = document_.statements();
        if (statements.empty()) return {};
        const SourceLine first = header(statements.front());
        find_names(first);
        for (std::size_t i = 1; i < statements.size(); ++i) find_names(statements[i]);
        if (!first.text.empty() && !statement(first))
            diagnose_unrecognized(options_, "flowchart", first.number, first.text, known);
        for_each_statement(document_, options_, known, [&](const SourceLine& s) { return statement(s); });
        while (!open_.empty()) {
            warn(clusters_[open_.back()].line, "unterminated 'subgraph' (missing 'end')");
            close_subgraph();
        }
        finish();
        return std::move(model_);
    }

private:
    using Severity = cworks::Diagnostic::Severity;

    struct ClusterData {
        std::string id;
        std::string text;
        std::size_t line = 0;
        int parent = -1;
        std::optional<FlowDir> dir{};
        bool collapsed = false;
        std::vector<int> mentioned{}; ///< nodes named directly inside
    };
    struct EdgeData {
        std::vector<Property> properties{};
        std::size_t line = 0;
    };
    struct LinkStyle {
        std::vector<int> edges{};
        StyleProps props{};
        std::optional<DagCurve> curve{};
        std::size_t line = 0;
    };

    void report(Severity severity, std::size_t line, std::string_view what) const {
        diagnose(options_, severity, at_line("flowchart", line, what));
    }
    void warn(std::size_t line, std::string_view what) const { report(Severity::Warning, line, what); }
    void note(std::size_t line, std::string_view what) const { report(Severity::Note, line, what); }

    /// The layout's own limits, checked while reading: a line of a few hundred
    /// names can ask for a million links.
    void check_size(std::size_t line) const {
        if (model_.nodes.size() > 1024 || model_.edges.size() > 4096 || clusters_.size() > 128)
            throw Error(cworks::validation_failed(
                at_line("flowchart", line, "graph exceeds 1024 nodes, 4096 edges, or 128 clusters")));
    }

    // -- before the statements ---------------------------------------------------

    /// A link may name a subgraph, and a statement may give an edge its
    /// properties, before either is declared; whether a name is one of these
    /// has to be known when it is met.
    void find_names(const SourceLine& s) {
        if (is_subgraph(s.text)) {
            const ClusterData cluster = read_subgraph(s, nullptr);
            if (!cluster.id.empty()) cluster_ids_.insert(cluster.id);
            return;
        }
        if (s.text.find('@') == std::string::npos) return;
        Cursor cursor(s.text, s.number);
        for (std::size_t at = 0; at < s.text.size();) {
            const std::size_t begin = s.text.find_first_not_of(" \t\n\"", at);
            if (begin == std::string::npos) break;
            cursor.move_to(begin);
            if (const std::optional<std::string> id = cursor.edge_id()) edge_ids_.insert(*id);
            at = std::min(s.text.find_first_of(" \t\n\"", begin), s.text.size());
        }
    }

    static bool is_subgraph(const std::string& text) {
        std::string rest = text;
        return first_word(rest) == "subgraph" && (rest.empty() || !link_begins(rest));
    }

    /// Read `flowchart LR` and return what follows it on the same line.
    SourceLine header(const SourceLine& s) {
        std::string rest = s.text;
        (void)first_word(rest);
        SourceLine left{rest, s.number, s.indent};
        const std::string word = first_word(rest);
        if (const std::optional<FlowDir> dir = direction(word)) {
            model_.dir = *dir;
            left.text = rest;
            if (!rest.empty())
                note(s.number, "a statement on the first line needs a ';' in front of it for other renderers");
        } else if (rest.empty() && word.size() == 2 && word[0] >= 'A' && word[0] <= 'Z' && word[1] >= 'A' &&
                   word[1] <= 'Z') {
            warn(s.number, "unknown direction '" + word + "' (TB, TD, BT, LR and RL are known): drawn top down");
            left.text.clear();
        }
        return left;
    }

    // -- statements --------------------------------------------------------------

    bool statement(const SourceLine& s) {
        // A keyword is one only where its statement can follow: `style --> B`
        // and `click[Text]` are about nodes.
        std::string rest = s.text;
        const std::string word = first_word(rest);
        const bool keyword = !rest.empty() && !link_begins(rest);
        if (is_subgraph(s.text)) return open_subgraph(s);
        if (word == "end" && (rest.empty() || keyword)) return end_of_subgraph(s, rest);
        if (word == "direction" && keyword) return own_direction(s, rest);
        if (word == "linkStyle" && keyword) return link_style(s, rest);
        if (word == "click" && keyword) return click(s);
        if ((word == "classDef" || word == "class" || word == "style") && keyword) return styling(s, word, rest);
        return vertices(s);
    }

    static bool link_begins(const std::string& text) {
        Cursor cursor(text, 0);
        return cursor.link().has_value() || cursor.edge_id().has_value() || text.front() == '&';
    }

    ClusterData read_subgraph(const SourceLine& s, std::vector<std::string>* classes) {
        ClusterData cluster;
        cluster.line = s.number;
        std::string rest = s.text;
        (void)first_word(rest);
        // `:::name` at the end styles it, as it does a node.
        if (const std::size_t mark = rest.rfind(":::");
            mark != std::string::npos && rest.find_first_of("\"]", mark) == std::string::npos) {
            if (classes != nullptr) *classes = split_commas(rest.substr(mark + 3));
            rest = cworks::trim(rest.substr(0, mark));
        }
        std::size_t bracket = 0;
        if (!rest.empty() && rest.front() == '"') {
            const std::size_t close = rest.find('"', 1);
            bracket = rest.find('[', close == std::string::npos ? 0 : close);
        } else {
            bracket = rest.find('[');
        }
        if (bracket != std::string::npos && bracket > 0 && rest.back() == ']') {
            cluster.id = unquote(cworks::trim(rest.substr(0, bracket)));
            cluster.text = cworks::trim(rest.substr(bracket + 1, rest.size() - bracket - 2));
            return cluster;
        }
        cluster.text = rest;
        const std::string plain = unquote(rest);
        // A title of several words is no id: nothing could name it.
        if (plain.find_first_of(" \t\n") == std::string::npos) cluster.id = plain;
        return cluster;
    }

    bool open_subgraph(const SourceLine& s) {
        std::vector<std::string> classes;
        ClusterData cluster = read_subgraph(s, &classes);
        cluster.parent = open_.empty() ? -1 : open_.back();
        if (!cluster.id.empty()) {
            if (const auto known = cluster_of_.find(cluster.id); known != cluster_of_.end())
                warn(s.number, "there is a subgraph '" + cluster.id + "' already (line " +
                                   std::to_string(clusters_[known->second].line) +
                                   "): links and styles go to that one");
            else
                cluster_of_.emplace(cluster.id, static_cast<int>(clusters_.size()));
            for (std::string& name : classes) model_.sheet.assign(cluster.id, std::move(name));
        }
        open_.push_back(static_cast<int>(clusters_.size()));
        clusters_.push_back(std::move(cluster));
        check_size(s.number);
        return true;
    }

    bool end_of_subgraph(const SourceLine& s, const std::string& rest) {
        if (!rest.empty()) warn(s.number, "'" + excerpt(rest) + "' after 'end' (ignored)");
        if (open_.empty()) warn(s.number, "'end' without a 'subgraph' (ignored)");
        else close_subgraph();
        return true;
    }

    /// A node belongs to the subgraph that names it, and to the one closed
    /// first when several do: that is how Mermaid decides, and it is why an
    /// inner subgraph keeps a node the outer one links to.
    void close_subgraph() {
        const int c = open_.back();
        open_.pop_back();
        for (const int i : clusters_[c].mentioned)
            if (model_.nodes[i].cluster < 0) model_.nodes[i].cluster = c;
    }

    bool own_direction(const SourceLine& s, const std::string& rest) {
        const std::optional<FlowDir> dir = direction(rest);
        if (!dir)
            warn(s.number, "unknown direction '" + excerpt(rest) + "' (TB, TD, BT, LR and RL are known; ignored)");
        else if (open_.empty())
            warn(s.number, "'direction' stands inside a subgraph; the direction of the whole flowchart is "
                           "part of its first line (ignored)");
        else
            clusters_[open_.back()].dir = dir;
        return true;
    }

    bool styling(const SourceLine& s, const std::string& word, const std::string& rest) {
        if (word == "style" || word == "class") {
            // Checked at the end, when every element is known.
            const std::size_t cut = word == "style" ? end_of_names(rest) : rest.find_last_of(" \t");
            if (cut != std::string::npos)
                for (const std::string& id : split_commas(unquote(cworks::trim(rest.substr(0, cut)))))
                    named_.push_back({id, word, s.number});
            if (word == "class" && cut != std::string::npos)
                used_classes_.push_back({cworks::trim(rest.substr(cut)), word, s.number});
        }
        if (word == "classDef")
            for (const std::string& name : split_commas(rest.substr(0, end_of_names(rest))))
                defined_classes_.insert(name);
        return parse_style_statement(s.text, model_.sheet, options_, "flowchart", s.number, "class",
                                     StyleVocabulary::WithFont);
    }

    bool link_style(const SourceLine& s, std::string rest) {
        // `linkStyle 0, 2 interpolate basis stroke:red`: the numbers may have
        // spaces around their commas.
        LinkStyle style;
        style.line = s.number;
        bool every = false;
        const std::size_t numbers = std::min(rest.find_first_not_of("0123456789 \t,"), rest.size());
        for (const std::string& number : split_commas(rest.substr(0, numbers))) {
            double value = 0.0;
            if (parse_number(number, value) && value < 1e6) style.edges.push_back(static_cast<int>(value));
            else warn(s.number, "'" + number + "' is not the number of a link (ignored)");
        }
        rest = rest.substr(numbers);
        if (style.edges.empty()) {
            if (first_word(rest) != "default") {
                warn(s.number, "linkStyle needs the numbers of the links it is for, or 'default' (ignored)");
                return true;
            }
            every = true;
        }
        if (starts_word(rest, "interpolate")) {
            (void)first_word(rest);
            const std::string name = first_word(rest);
            style.curve = curve_by_name(name);
            if (!style.curve) warn(s.number, "unknown curve '" + name + "' (ignored)");
        }
        style.props = parse_style_props(rest, options_, "flowchart", s.number, StyleVocabulary::WithFont);
        if (every) {
            every_link_.props.merge(style.props);
            if (style.curve) every_link_.curve = style.curve;
        } else {
            link_styles_.push_back(std::move(style));
        }
        return true;
    }

    bool click(const SourceLine& s) {
        std::string ref;
        LinkDirective link;
        if (!parse_click_statement(s.text, ref, link)) {
            warn(s.number, "click needs a node and what to do: click A href \"https://…\" (ignored)");
            return true;
        }
        for (const std::string& id : split_commas(ref)) named_.push_back({id, "click", s.number});
        if (link.callback) {
            diagnose_unsupported(options_, "flowchart", s.number, "click",
                                 "it calls a function of a web page, and a picture has none");
            return true;
        }
        for (const std::string& id : split_commas(ref)) model_.links[id] = link;
        return true;
    }

    // -- nodes and links ---------------------------------------------------------

    bool vertices(const SourceLine& s) {
        Cursor cursor(s.text, s.number);
        std::vector<Mention> first;
        std::vector<Written> written;
        if (!node_list(cursor, first)) return false;
        while (!cursor.done()) {
            Written w;
            const std::size_t before = cursor.place();
            w.line = cursor.line();
            if (const std::optional<std::string> id = cursor.edge_id()) w.id = *id;
            const std::optional<Link> link = cursor.link();
            if (!link) {
                cursor.move_to(before);
                break;
            }
            w.link = *link;
            if (w.link.opens_text) {
                const std::optional<std::string> text = cursor.link_text(w.link);
                if (text) {
                    w.text = *text;
                } else if (w.link.start == Marker::None) {
                    warn(w.line, "the text of this link is never closed: write A -- text --> B (ignored)");
                    cursor.move_to(s.text.size());
                    break;
                }
            }
            cursor.skip_blanks();
            if (const std::optional<std::string> text = cursor.pipe_text()) w.text = *text;
            if (w.link.letter)
                note(w.line, std::string("the '") + (w.link.end == Marker::Circle ? 'o' : 'x') +
                                 "' behind the link is the marker at its end; put a space in front of a name "
                                 "that begins with it");
            cursor.skip_blanks();
            if (!node_list(cursor, w.to)) {
                warn(w.line, "this link leads nowhere (ignored)");
                break;
            }
            written.push_back(std::move(w));
        }
        const std::string left = cworks::trim(cursor.rest());
        // Words behind a single name: not a node somebody forgot to link, but
        // a statement this grammar does not have.
        if (!left.empty() && written.empty() && first.size() == 1 && !first[0].text && !first[0].shape) return false;
        if (!left.empty()) warn(cursor.line(), "'" + excerpt(left) + "' cannot be read here (ignored)");

        std::vector<DagEnd> from = add(first);
        for (const Written& w : written) {
            const std::vector<DagEnd> to = add(w.to);
            for (const DagEnd& a : from)
                for (const DagEnd& b : to) {
                    Edge edge;
                    edge.id = w.id;
                    edge.from = a;
                    edge.to = b;
                    edge.stroke = w.link.stroke;
                    edge.start = w.link.start;
                    edge.end = w.link.end;
                    edge.length = w.link.length;
                    edge.text = w.text;
                    edge.line = w.line;
                    model_.edges.push_back(std::move(edge));
                    check_size(w.line);
                }
            from = to;
        }
        return true;
    }

    /// `A & B[Text] & C`.
    bool node_list(Cursor& cursor, std::vector<Mention>& out) {
        while (true) {
            cursor.skip_blanks();
            Mention mention;
            if (!node(cursor, mention)) return false;
            out.push_back(std::move(mention));
            const std::size_t after = cursor.place();
            cursor.skip_blanks();
            if (cursor.peek() != '&') {
                cursor.move_to(after);
                return true;
            }
            cursor.move_to(cursor.place() + 1);
        }
    }

    bool node(Cursor& cursor, Mention& out) {
        out.line = cursor.line();
        out.id = cursor.id();
        if (out.id.empty()) return false;
        if (out.id == "end")
            warn(out.line, "'end' closes a subgraph in Mermaid; name this node 'End' for other renderers");
        const std::size_t after = cursor.place();
        if (cursor.peek() == '>') {
            cursor.move_to(after + 1);
            if (const std::optional<std::string> text = cursor.bracket_text("]", true)) {
                out.text = *text;
                out.shape = Shape::Odd;
            } else {
                cursor.move_to(after);
            }
        } else {
            cursor.skip_blanks();
            const char c = cursor.peek();
            if (c == '[' || c == '(' || c == '{') bracket(cursor, out);
            else cursor.move_to(after);
        }
        while (true) {
            const std::size_t behind = cursor.place();
            cursor.skip_blanks();
            if (cursor.peek() != '@' || cursor.peek(1) != '{') cursor.move_to(behind);
            if (cursor.take(":::")) {
                const std::string names = cursor.id();
                if (names.empty()) warn(cursor.line(), "':::' without the name of a class (ignored)");
                for (std::string& name : split_commas(names)) out.classes.push_back(std::move(name));
            } else if (cursor.take("@{")) {
                const std::size_t line = cursor.line();
                std::optional<std::vector<Property>> properties = cursor.properties();
                if (!properties)
                    throw Error(cworks::validation_failed(
                        at_line("flowchart", line, "the properties of '" + out.id + "' are never closed with '}'")));
                out.properties.insert(out.properties.end(), properties->begin(), properties->end());
            } else {
                return true;
            }
        }
    }

    void bracket(Cursor& cursor, Mention& out) {
        struct Form {
            std::string_view open;
            std::string_view close;
            Shape shape;
        };
        // For every first character, the longer opening before the shorter.
        static constexpr Form kForms[] = {
            {"(((", ")))", Shape::DoubleCircle}, {"((", "))", Shape::Circle},
            {"([", "])", Shape::Stadium},        {"(-", "-)", Shape::Ellipse},
            {"[[", "]]", Shape::Subroutine},     {"[(", ")]", Shape::Cylinder},
            {"[/", "/]", Shape::LeanRight},      {"[/", "\\]", Shape::Trapezoid},
            {"[\\", "\\]", Shape::LeanLeft},     {"[\\", "/]", Shape::InvTrapezoid},
            {"{{", "}}", Shape::Hexagon},        {"[", "]", Shape::Rect},
            {"(", ")", Shape::Rounded},          {"{", "}", Shape::Diamond}};
        const std::size_t begin = cursor.place(), line = cursor.line();
        const Form* found = nullptr;
        std::size_t end = std::string_view::npos;
        // The form in which the brackets inside the text come in pairs.
        for (const Form& form : kForms) {
            cursor.move_to(begin);
            if (!cursor.take(form.open)) continue;
            std::optional<std::string> text = cursor.bracket_text(form.close, true);
            if (!text) continue;
            out.text = std::move(*text);
            found = &form;
            end = cursor.place();
            break;
        }
        // Failing that, the one whose closing bracket comes first, and of two
        // at the same place the longer.
        if (found == nullptr) {
            constexpr std::size_t kNone = std::string_view::npos;
            std::size_t first = kNone;
            for (std::size_t i = std::size(kForms); i-- > 0;) {
                cursor.move_to(begin);
                if (!cursor.take(kForms[i].open)) continue;
                const std::size_t limit = first == kNone ? kNone : first + kForms[i].close.size();
                std::optional<std::string> text = cursor.bracket_text(kForms[i].close, false, limit);
                if (!text) continue;
                out.text = std::move(*text);
                found = &kForms[i];
                end = cursor.place();
                first = end - kForms[i].close.size();
            }
        }
        if (found == nullptr)
            throw Error(cworks::validation_failed(
                at_line("flowchart", line, "the text of '" + out.id + "' is never closed with a bracket")));
        cursor.move_to(end);
        out.shape = found->shape;
        if (found->shape == Shape::Rect && !out.text->empty() && (out.text->front() == '/' || out.text->front() == '\\'))
            warn(line, "a text that begins with a slash needs quotes: " + out.id + "[\"" + excerpt(*out.text) + "\"]");
        // `[|borders:lt|Text]`, a form Mermaid keeps for itself.
        if (found->shape == Shape::Rect && !out.text->empty() && out.text->front() == '|')
            if (const std::size_t bar = out.text->find('|', 1); bar != std::string::npos) {
                warn(line, "'" + excerpt(out.text->substr(1, bar - 1)) + "' has no effect on a node (ignored)");
                out.text = cworks::trim(out.text->substr(bar + 1));
            }
    }

    // -- the model ---------------------------------------------------------------

    std::vector<DagEnd> add(const std::vector<Mention>& mentions) {
        std::vector<DagEnd> ends;
        for (const Mention& m : mentions) {
            for (const std::string& name : m.classes) {
                model_.sheet.assign(m.id, name);
                used_classes_.push_back({name, ":::", m.line});
            }
            if (edge_ids_.count(m.id) != 0 && !m.text && !(m.properties.empty() && m.classes.empty())) {
                edge_data_[m.id].push_back({m.properties, m.line});
                continue;
            }
            if (cluster_ids_.count(m.id) != 0) {
                if (m.text)
                    warn(m.line, "'" + m.id + "' is a subgraph, whose title stands in its first line (text ignored)");
                pending_clusters_.push_back(m);
                ends.push_back(DagEnd::on_cluster(name_index(m.id)));
                continue;
            }
            const auto [it, fresh] = node_of_.emplace(m.id, static_cast<int>(model_.nodes.size()));
            if (fresh) {
                Node node;
                node.id = m.id;
                node.text = m.id;
                node.line = m.line;
                model_.nodes.push_back(std::move(node));
                check_size(m.line);
            }
            Node& node = model_.nodes[it->second];
            if (m.text) {
                node.text = *m.text;
                node.titled = true;
            }
            if (m.shape) node.shape = *m.shape;
            apply_properties(node, m);
            if (!open_.empty()) clusters_[open_.back()].mentioned.push_back(it->second);
            ends.push_back(DagEnd(it->second));
        }
        return ends;
    }

    /// A stand-in for a cluster's index until all of them are known.
    int name_index(const std::string& id) {
        const auto [it, fresh] = cluster_name_.emplace(id, static_cast<int>(cluster_names_.size()));
        if (fresh) cluster_names_.push_back(id);
        return it->second;
    }

    void apply_properties(Node& node, const Mention& m) {
        const auto picture = [&]() -> Picture& {
            if (!node.picture) node.picture.emplace();
            return *node.picture;
        };
        const auto size = [&](const Property& p) {
            double value = 0.0;
            if (!parse_number(p.value, value) || value <= 0.0 || value > 4096.0) {
                warn(m.line, "'" + p.key + ": " + excerpt(p.value) + "' is not a size in pixels (ignored)");
                value = 0.0;
            }
            return value;
        };
        for (const Property& p : m.properties) {
            if (p.key == "shape") {
                const std::optional<Shape> shape = shape_by_name(p.value);
                if (shape) node.shape = *shape;
                else
                    warn(m.line, "unknown shape '" + excerpt(p.value) + "'" + suggestion(p.value) +
                                     " (drawn as a rectangle)");
            } else if (p.key == "label") {
                // With its quotes, inside of which a label may be Markdown.
                node.text = p.quoted ? "\"" + p.value + "\"" : p.value;
                node.titled = true;
            } else if (p.key == "icon" || p.key == "img") {
                picture().image = p.key == "img";
                picture().name = p.value;
                warn(m.line, p.key == "img"
                                 ? "the image is not loaded: a placeholder of its size is drawn"
                                 : "'" + excerpt(p.value) + "' is an icon of a web page: a placeholder is drawn");
            } else if (p.key == "form") {
                if (p.value != "square" && p.value != "circle" && p.value != "rounded")
                    warn(m.line, "unknown form '" + excerpt(p.value) + "' (square, circle and rounded are known; ignored)");
                else
                    picture().form = p.value;
            } else if (p.key == "pos") {
                if (p.value != "t" && p.value != "b") warn(m.line, "'pos' is t or b, not '" + excerpt(p.value) + "' (ignored)");
                else picture().label_above = p.value == "t";
            } else if (p.key == "w") {
                picture().w = size(p);
            } else if (p.key == "h") {
                picture().h = size(p);
            } else if (p.key == "constraint") {
                // Whether an image keeps its proportions: a placeholder has none.
            } else {
                warn(m.line, "'" + excerpt(p.key) + "' is not a property of a node (ignored)");
            }
        }
        // `form`, `w` and `h` alone make no picture.
        if (node.picture && node.picture->name.empty()) node.picture.reset();
    }

    static std::string suggestion(const std::string& name) {
        const std::string close = cworks::closest_match(name, shape_names());
        return close.empty() ? std::string() : " — did you mean '" + close + "'?";
    }

    /// Everything that needs the whole source: names resolved, styles handed
    /// out, subgraphs that are drawn as one node made into one.
    void finish() {
        for (Edge& e : model_.edges)
            for (DagEnd* end : {&e.from, &e.to})
                if (end->is_cluster) end->index = cluster_of_.at(cluster_names_[end->index]);
        for (const Mention& m : pending_clusters_) {
            ClusterData& cluster = clusters_[cluster_of_.at(m.id)];
            for (const Property& p : m.properties) {
                if (p.key == "view" && (p.value == "collapsed" || p.value == "expanded"))
                    cluster.collapsed = p.value == "collapsed";
                else
                    warn(m.line, "'" + excerpt(p.key + ": " + p.value) + "' has no effect on a subgraph (ignored)");
            }
        }
        std::map<std::string, std::vector<std::size_t>> edges_by_id;
        for (std::size_t k = 0; k < model_.edges.size(); ++k) {
            Edge& e = model_.edges[k];
            e.style = every_link_.props;
            e.curve = every_link_.curve;
            if (e.id.empty()) continue;
            edges_by_id[e.id].push_back(k);
            e.style.merge(model_.sheet.resolve(e.id, false));
        }
        for (const LinkStyle& style : link_styles_)
            for (const int k : style.edges) {
                if (static_cast<std::size_t>(k) >= model_.edges.size()) {
                    warn(style.line, "there is no link " + std::to_string(k) + ": they are counted from 0 and there " +
                                         (model_.edges.size() == 1 ? "is 1"
                                                                   : "are " + std::to_string(model_.edges.size())) +
                                         " (ignored)");
                    continue;
                }
                model_.edges[k].style.merge(style.props);
                if (style.curve) model_.edges[k].curve = style.curve;
            }
        for (const auto& [id, all] : edge_data_)
            for (const EdgeData& data : all) apply_edge_properties(edges_by_id[id], data);
        check_names(edges_by_id);
        make_clusters();
    }

    void apply_edge_properties(const std::vector<std::size_t>& edges, const EdgeData& data) {
        for (const Property& p : data.properties) {
            if (p.key == "curve") {
                const std::optional<DagCurve> curve = curve_by_name(p.value);
                if (!curve) warn(data.line, "unknown curve '" + excerpt(p.value) + "' (ignored)");
                else
                    for (const std::size_t k : edges) model_.edges[k].curve = curve;
            } else if (p.key == "animate" || p.key == "animation" || p.key == "step") {
                if (p.value == "false" || std::exchange(told_animation_, true)) continue;
                warn(data.line, "a picture stands still: '" + p.key + "' has no effect");
            } else {
                warn(data.line, "'" + excerpt(p.key) + "' is not a property of a link (ignored)");
            }
        }
    }

    /// Report styles and links for something that is not there, and classes
    /// nobody defined: both are typing errors an author wants to hear about.
    void check_names(const std::map<std::string, std::vector<std::size_t>>& edges) const {
        for (const Named& n : named_)
            if (node_of_.count(n.name) == 0 && cluster_of_.count(n.name) == 0 && edges.count(n.name) == 0)
                warn(n.line, "'" + excerpt(n.name) + "' in '" + n.where + "' is neither a node nor a subgraph nor a "
                                 "link of this flowchart (ignored)");
        for (const Named& n : used_classes_)
            if (defined_classes_.count(n.name) == 0 && n.name != "default")
                note(n.line, "the class '" + excerpt(n.name) + "' is not defined with classDef");
    }

    /// Turn the subgraphs into frames, or into nodes: one without contents is
    /// a box with its title, and so is one shown collapsed. What is inside a
    /// collapsed one is not drawn, and a link to any of it goes to the box.
    void make_clusters() {
        const std::size_t count = clusters_.size();
        std::vector<int> shut(count, -1);       // the outermost collapsed one around it, or itself
        std::vector<char> filled(count, 0);     // it holds a node or another subgraph
        for (std::size_t c = 0; c < count; ++c) {
            const int p = clusters_[c].parent;
            shut[c] = p >= 0 && shut[p] >= 0 ? shut[p] : clusters_[c].collapsed ? static_cast<int>(c) : -1;
            if (p >= 0) filled[p] = 1;
        }
        std::vector<int> cluster_of_node;
        for (const Node& node : model_.nodes) {
            cluster_of_node.push_back(node.cluster);
            if (node.cluster >= 0) filled[node.cluster] = 1;
        }
        std::vector<int> frame(count, -1); // its number among the frames
        for (std::size_t c = 0; c < count; ++c) {
            if (shut[c] >= 0 || filled[c] == 0) continue;
            frame[c] = static_cast<int>(model_.clusters.size());
            const ClusterData& data = clusters_[c];
            model_.clusters.push_back(
                {data.id, data.text, data.line, data.parent >= 0 ? frame[data.parent] : -1, data.dir});
        }

        // The nodes and the boxes, in the order the source names them.
        std::vector<Node> nodes = std::move(model_.nodes);
        std::vector<std::pair<std::size_t, int>> order; // line, and node or -1 - subgraph
        for (std::size_t i = 0; i < nodes.size(); ++i)
            if (cluster_of_node[i] < 0 || shut[cluster_of_node[i]] < 0)
                order.push_back({nodes[i].line, static_cast<int>(i)});
        for (std::size_t c = 0; c < count; ++c)
            if (shut[c] == static_cast<int>(c) || (shut[c] < 0 && filled[c] == 0))
                order.push_back({clusters_[c].line, -1 - static_cast<int>(c)});
        std::stable_sort(order.begin(), order.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<int> node_now(nodes.size(), -1), box_now(count, -1);
        model_.nodes.clear();
        for (const auto& [line, which] : order) {
            const int now = static_cast<int>(model_.nodes.size());
            const int around = which >= 0 ? cluster_of_node[which] : clusters_[-1 - which].parent;
            if (which >= 0) {
                node_now[which] = now;
                model_.nodes.push_back(std::move(nodes[which]));
            } else {
                box_now[-1 - which] = now;
                Node box;
                box.id = clusters_[-1 - which].id;
                box.text = clusters_[-1 - which].text;
                box.titled = true;
                box.line = line;
                model_.nodes.push_back(std::move(box));
            }
            model_.nodes.back().cluster = around >= 0 ? frame[around] : -1;
        }

        std::vector<Edge> edges;
        for (Edge& e : model_.edges) {
            // The collapsed subgraph an end disappears in, -1 for none.
            const auto hidden_in = [&](DagEnd end) {
                const int c = end.is_cluster ? clusters_[end.index].parent : cluster_of_node[end.index];
                return c >= 0 ? shut[c] : -1;
            };
            const auto drawn_at = [&](DagEnd end) {
                if (const int c = hidden_in(end); c >= 0) return DagEnd(box_now[c]);
                if (!end.is_cluster) return DagEnd(node_now[end.index]);
                return box_now[end.index] >= 0 ? DagEnd(box_now[end.index]) : DagEnd::on_cluster(frame[end.index]);
            };
            const DagEnd from = drawn_at(e.from), to = drawn_at(e.to);
            if (from == to && (hidden_in(e.from) >= 0 || hidden_in(e.to) >= 0)) continue;
            e.from = from;
            e.to = to;
            edges.push_back(std::move(e));
        }
        model_.edges = std::move(edges);
    }

    struct Named {
        std::string name;
        std::string where;
        std::size_t line = 0;
    };

    const Document& document_;
    const RenderOptions& options_;
    Model model_{};
    std::set<std::string> cluster_ids_{};
    std::set<std::string> edge_ids_{};
    std::map<std::string, int> node_of_{};
    std::map<std::string, int> cluster_of_{};
    std::map<std::string, int> cluster_name_{};
    std::vector<std::string> cluster_names_{};
    std::vector<ClusterData> clusters_{};
    std::vector<int> open_{};
    std::vector<Mention> pending_clusters_{};
    std::map<std::string, std::vector<EdgeData>> edge_data_{};
    std::vector<LinkStyle> link_styles_{};
    LinkStyle every_link_{};
    std::vector<Named> named_{};
    std::vector<Named> used_classes_{};
    std::set<std::string> defined_classes_{};
    bool told_animation_ = false;
};

} // namespace

Model parse(const Document& document, const RenderOptions& options) {
    return Parser(document, options).run();
}

std::optional<DagCurve> curve_by_name(std::string_view name) {
    if (name == "linear") return DagCurve::Linear;
    if (name == "step") return DagCurve::Step;
    if (name == "stepBefore") return DagCurve::StepBefore;
    if (name == "stepAfter") return DagCurve::StepAfter;
    for (const std::string_view smooth : {"basis", "bumpX", "bumpY", "cardinal", "catmullRom", "monotoneX",
                                          "monotoneY", "natural", "rounded"})
        if (name == smooth) return DagCurve::Smooth;
    return std::nullopt;
}

} // namespace cdiagram::detail::flow
