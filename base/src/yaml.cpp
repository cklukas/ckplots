// ckplots base — YAML-subset parser
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "cworks/yaml.hpp"

#include <cctype>
#include <cstdlib>
#include <set>
#include <sstream>
#include <string_view>

#include "cworks/app_error.hpp"
#include "cworks/error.hpp"
#include "cworks/format.hpp"

namespace cworks {

namespace {

void poll(const std::function<void()>& checkpoint) {
    if (checkpoint) checkpoint();
}


struct Line {
    int indent = 0;
    std::string content; // trimmed, comments removed
    int number = 0;      // 1-based source line
    std::size_t source_begin = 0; // first byte of content in the original document
    std::size_t source_end = 0;   // one past content in the original document
};

/// A document that will not parse as YAML. This parser knows only the
/// position; the caller knows the document kind, so the code claims exactly
/// the parser's knowledge: the text is not the format it was handed as
/// (InvalidFormat — the library's code for every won't-parse reader, matching
/// other readers). Content that parses but says something wrong
/// is the caller's schema check, and validation_failed, one layer up.
/// A refusal that still knows its line NUMBER. Thrown inside the reader
/// only: parse_yaml turns the number into the line's byte range in the text
/// it was given (AppError::source_span), which is where an editor puts its
/// underline, and rethrows the plain error.
class LineError : public Error {
public:
    LineError(AppError error, int line) : Error(std::move(error)), line_(line) {}
    int line() const noexcept { return line_; }

private:
    int line_;
};

[[noreturn]] void fail(const std::string& file, int line, const std::string& message) {
    AppError e = invalid_format(file);
    e.summary = "yaml error: " + message + "\n  " + file + ":" + std::to_string(line);
    throw LineError(std::move(e), line);
}

/// The byte range of 1-based line `line` of `text`, without its line break.
SourceSpan line_span(const std::string& text, int line) {
    std::size_t begin = 0;
    for (int at = 1; at < line && begin <= text.size(); ++at) {
        const std::size_t newline = text.find('\n', begin);
        if (newline == std::string::npos) return {text.size(), 0};
        begin = newline + 1;
    }
    std::size_t end = text.find('\n', begin);
    if (end == std::string::npos) end = text.size();
    if (end > begin && text[end - 1] == '\r') --end;
    return {begin, end - begin};
}

/// Tracks whether a character lies inside a quoted scalar, so the structural
/// characters of a line (a comment `#`, a flow `,`, a key's `:`) are only
/// recognized where they are structure and not where they are text.
///
/// It knows about escapes, which matters because the writer emits them: text
/// carrying both quote characters is written double-quoted with `\"` inside
/// (see emit_scalar). A scanner that treated that as a closing quote would
/// leave the string early and then read the rest of the value as structure —
/// trimming it at a `#`, or splitting a key at a `:` that is part of a
/// sentence. Backslash escapes apply only inside double quotes; YAML's
/// single-quoted style escapes by doubling the quote, which closes the text
/// and opens it again.
///
/// Quotes also protect text in the middle of an unquoted value, so that an
/// expression such as `name == "a, b"` needs no quotes of its own. An
/// apostrophe right behind a letter or a digit is the exception: it belongs
/// to the word (`it's`, `the 1960s' cars`) and opens nothing.
struct QuoteScan {
    bool in_single = false;
    bool in_double = false;
    bool escaped = false;
    char before = '\0'; // the character before the next one, outside quotes

    void consume(char c) {
        if (escaped) { escaped = false; return; }
        if (in_double) {
            if (c == '\\') escaped = true;
            else if (c == '"') { in_double = false; before = c; }
            return;
        }
        if (in_single) {
            if (c == '\'') { in_single = false; before = c; }
            return;
        }
        if (c == '"') in_double = true;
        else if (c == '\'' && !in_word(before)) in_single = true;
        before = c;
    }

    bool inside() const { return in_single || in_double; }

    /// A letter or a digit; every byte of a character beyond ASCII counts.
    static bool in_word(char c) {
        const auto byte = static_cast<unsigned char>(c);
        return byte >= 0x80 || std::isalnum(byte) != 0;
    }
};

/// YAML's double-quoted style, escaping what that style escapes. The reader
/// undoes it (parse_scalar_text) and the line scanners know about it
/// (QuoteScan), so such a scalar round-trips verbatim.
std::string escaped_double_quoted(const std::string& scalar) {
    std::string out = "\"";
    out.reserve(scalar.size() + 8);
    for (const char c : scalar) {
        switch (c) {
        // A newline inside a scalar is the dangerous one: written literally
        // it ends the line, and every following line of the value is read as
        // a fresh key — the file parses as garbage or not at all.
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\\': out += "\\\\"; break;
        case '"': out += "\\\""; break;
        default: out.push_back(c); break;
        }
    }
    out.push_back('"');
    return out;
}

std::string strip_comment(const std::string& s, const std::function<void()>& checkpoint) {
    QuoteScan scan;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (i % 1024 == 0) poll(checkpoint);
        const char c = s[i];
        scan.consume(c);
        if (c == '#' && !scan.inside() &&
            (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t'))
            return s.substr(0, i);
    }
    return s;
}

std::string trim(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}

YamlNode parse_scalar_text(std::string text, const std::string& file, int line,
                           std::size_t source_begin,
                           const std::function<void()>& checkpoint = {},
                           int depth = 0);
std::size_t find_key_colon(const std::string& s, const std::function<void()>& checkpoint);

struct FlowPart {
    std::string text;
    std::size_t begin = 0;
};

/// Split the inside of a flow list or mapping, "a, b, c", on top-level commas
/// (respecting quotes). `closer` is the bracket that ends it.
std::vector<FlowPart> split_flow(const std::string& s, char closer, const std::string& file, int line,
                                 const std::function<void()>& checkpoint) {
    std::vector<FlowPart> parts;
    std::string cur;
    std::size_t part_begin = 0;
    QuoteScan scan;
    int depth = 0;
    for (std::size_t at = 0; at < s.size(); ++at) {
        if (at % 1024 == 0) poll(checkpoint);
        const char c = s[at];
        scan.consume(c);
        if (!scan.inside()) {
            if (c == '[' || c == '{') ++depth;
            if (c == ']' || c == '}') --depth;
            if (depth < 0) {
                if (c != closer) fail(file, line, std::string("unexpected '") + c + "'");
                fail(file, line, std::string(c == ']' ? "the YAML list" : "the YAML mapping") +
                                     " ends at '" + c + "' and text goes on behind it; a text that begins with '" +
                                     (c == ']' ? '[' : '{') + "' is written in quotes");
            }
            if (c == ',' && depth == 0) {
                const std::string trimmed = trim(cur);
                if (!trimmed.empty()) {
                    const std::size_t leading = cur.find_first_not_of(" \t\r");
                    parts.push_back({trimmed, part_begin + leading});
                }
                cur.clear();
                part_begin = at + 1;
                continue;
            }
        }
        cur += c;
    }
    if (scan.inside()) fail(file, line, "unterminated quote");
    const std::string last = trim(cur);
    if (!last.empty()) {
        const std::size_t leading = cur.find_first_not_of(" \t\r");
        parts.push_back({last, part_begin + leading});
    }
    return parts;
}

/// The offset past the quoted scalar that `text` begins with, or npos.
std::size_t quoted_end(const std::string& text, const std::function<void()>& checkpoint) {
    if (text.empty() || (text.front() != '"' && text.front() != '\'')) return std::string::npos;
    const char quote = text.front();
    for (std::size_t i = 1; i < text.size(); ++i) {
        if (i % 1024 == 0) poll(checkpoint);
        if (quote == '"' && text[i] == '\\') {
            ++i;
        } else if (text[i] == quote) {
            if (quote == '"' || i + 1 == text.size() || text[i + 1] != quote) return i + 1;
            ++i; // '' is one apostrophe inside the text
        }
    }
    return std::string::npos;
}

/// The text of a scalar in single quotes, whose apostrophes are written twice.
std::string single_quoted_text(const std::string& written) {
    std::string out;
    out.reserve(written.size());
    for (std::size_t i = 0; i < written.size(); ++i) {
        out.push_back(written[i]);
        if (written[i] == '\'') ++i;
    }
    return out;
}

constexpr int kMaxYamlNestingDepth = 128;

YamlNode parse_scalar_text(std::string text, const std::string& file, int line,
                           std::size_t source_begin,
                           const std::function<void()>& checkpoint,
                           int depth) {
    poll(checkpoint);
    if (depth > kMaxYamlNestingDepth) {
        fail(file, line, "maximum YAML nesting depth exceeded");
    }
    YamlNode n;
    n.line = line;
    const std::size_t leading = text.find_first_not_of(" \t\r");
    if (leading != std::string::npos) source_begin += leading;
    text = trim(text);
    n.source_begin = source_begin;
    n.source_end = source_begin + text.size();
    if (text.empty() || text == "~" || text == "null") {
        n.type = YamlNode::Type::Null;
        return n;
    }
    if (text.front() == '[') {
        if (text.back() != ']') fail(file, line, "unterminated flow list");
        n.type = YamlNode::Type::List;
        for (const FlowPart& part : split_flow(text.substr(1, text.size() - 2), ']', file, line,
                                               checkpoint)) {
            n.list.push_back(parse_scalar_text(
                part.text, file, line, source_begin + 1 + part.begin, checkpoint, depth + 1));
        }
        return n;
    }
    if (text.front() == '{') {
        if (text.back() != '}') fail(file, line, "unterminated flow mapping");
        n.type = YamlNode::Type::Map;
        std::set<std::string, std::less<>> keys;
        for (const FlowPart& part : split_flow(text.substr(1, text.size() - 2), '}', file, line,
                                               checkpoint)) {
            // A quoted key of a flow mapping may have its value right behind
            // the colon, as JSON is written: {"width":300}.
            std::size_t colon = find_key_colon(part.text, checkpoint);
            if (const std::size_t end = quoted_end(part.text, checkpoint); end != std::string::npos) {
                const std::size_t next = part.text.find_first_not_of(" \t\r", end);
                if (next != std::string::npos && part.text[next] == ':') colon = next;
            }
            if (colon == std::string::npos)
                fail(file, line, "expected 'key: value' inside {...}, got '" + part.text + "'");
            std::string key = trim(part.text.substr(0, colon));
            if (key.size() >= 2 && ((key.front() == '"' && key.back() == '"') ||
                                    (key.front() == '\'' && key.back() == '\'')))
                key = parse_scalar_text(key, file, line,
                                        source_begin + 1 + part.begin, checkpoint, depth + 1).scalar;
            if (!keys.insert(key).second)
                fail(file, line, "duplicate key '" + key + "' in {...}");
            const std::size_t written = part.text.find_first_not_of(" \t");
            const std::size_t written_end = part.text.find_last_not_of(" \t", colon == 0 ? 0 : colon - 1);
            const std::size_t key_base = source_begin + 1 + part.begin;
            n.map.emplace_back(std::move(key),
                               parse_scalar_text(part.text.substr(colon + 1), file, line,
                                                 source_begin + 1 + part.begin + colon + 1,
                                                 checkpoint, depth + 1),
                               key_base + (written == std::string::npos ? 0 : written),
                               key_base + (written_end == std::string::npos ? 0 : written_end + 1));
        }
        return n;
    }
    n.type = YamlNode::Type::Scalar;
    // Text in quotes ends where its quote does. An expression may begin with
    // one and go on (`"north" == region`); it is unquoted text as a whole.
    const std::size_t end = quoted_end(text, checkpoint);
    if (end != std::string::npos && end < text.size() && QuoteScan::in_word(text[end]))
        fail(file, line, "text goes on behind its closing quote: " + text +
                             (text.front() == '\'' ? "; an apostrophe inside single quotes is written ''"
                                                   : "; a quote inside double quotes is written \\\""));
    if (end == text.size()) {
        n.scalar = text.substr(1, text.size() - 2);
        n.quoted = true;
        if (text.front() == '\'') n.scalar = single_quoted_text(n.scalar);
        // Undo the writer's escapes for the double-quoted style.
        if (text.front() == '"' && n.scalar.find('\\') != std::string::npos) {
            std::string out;
            out.reserve(n.scalar.size());
            for (std::size_t i = 0; i < n.scalar.size(); ++i) {
                if (i % 1024 == 0) poll(checkpoint);
                if (n.scalar[i] != '\\' || i + 1 >= n.scalar.size()) {
                    out.push_back(n.scalar[i]);
                    continue;
                }
                switch (n.scalar[++i]) {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                // Not an escape this writer emits: keep both characters, so
                // text that merely contains a backslash survives.
                default: out.push_back('\\'); out.push_back(n.scalar[i]); break;
                }
            }
            n.scalar = out;
        }
    } else {
        n.scalar = text;
    }
    return n;
}

/// Find "key: value" split point outside quotes; returns npos if none.
std::size_t find_key_colon(const std::string& s, const std::function<void()>& checkpoint) {
    QuoteScan scan;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (i % 1024 == 0) poll(checkpoint);
        const char c = s[i];
        scan.consume(c);
        if (c == ':' && !scan.inside()) {
            if (i + 1 >= s.size() || s[i + 1] == ' ' || s[i + 1] == '\t') return i;
        }
    }
    return std::string::npos;
}

class Parser {
public:
    Parser(std::vector<Line> lines, std::string file, const std::function<void()>& checkpoint)
        : lines_(std::move(lines)), file_(std::move(file)), checkpoint_(checkpoint) {}

    YamlNode parse_block(std::size_t& i, int min_indent) {
        poll(checkpoint_);
        if (i >= lines_.size() || lines_[i].indent < min_indent) return YamlNode{};
        if (depth_ >= kMaxYamlNestingDepth) {
            fail(file_, lines_[i].number, "maximum YAML nesting depth exceeded");
        }
        struct DepthGuard {
            int& d;
            explicit DepthGuard(int& v) : d(v) { ++d; }
            ~DepthGuard() { --d; }
        } guard{depth_};
        const int indent = lines_[i].indent;
        if (lines_[i].content.rfind("- ", 0) == 0 || lines_[i].content == "-") {
            return parse_list(i, indent);
        }
        return parse_map(i, indent);
    }

private:
    int depth_ = 0;
    YamlNode parse_map(std::size_t& i, int indent) {
        YamlNode node;
        node.type = YamlNode::Type::Map;
        node.line = lines_[i].number;
        node.source_begin = lines_[i].source_begin;
        std::set<std::string, std::less<>> keys;
        while (i < lines_.size() && lines_[i].indent == indent) {
            poll(checkpoint_);
            const Line& ln = lines_[i];
            if (ln.content.rfind("- ", 0) == 0)
                fail(file_, ln.number, "unexpected list item inside mapping");
            const std::size_t colon = find_key_colon(ln.content, checkpoint_);
            if (colon == std::string::npos)
                fail(file_, ln.number, "expected 'key: value', got '" + ln.content + "'");
            std::string key = trim(ln.content.substr(0, colon));
            if (key.size() >= 2 && ((key.front() == '"' && key.back() == '"') ||
                                    (key.front() == '\'' && key.back() == '\'')))
                key = parse_scalar_text(key, file_, ln.number, ln.source_begin,
                                        checkpoint_).scalar;
            const std::string raw_rest = ln.content.substr(colon + 1);
            const std::string rest = trim(raw_rest);
            ++i;
            YamlNode value;
            if (!rest.empty()) {
                value = parse_scalar_text(raw_rest, file_, ln.number,
                                          ln.source_begin + colon + 1, checkpoint_);
            } else if (i < lines_.size() && lines_[i].indent > indent) {
                value = parse_block(i, indent + 1);
            } else if (i < lines_.size() && lines_[i].indent == indent &&
                       (lines_[i].content.rfind("- ", 0) == 0 ||
                        lines_[i].content == "-")) {
                // Standard YAML: a block list may sit at the same
                // indentation as its mapping key —
                //   steps:
                //   - filter: amount > 0
                value = parse_list(i, indent);
            } // else null
            value.line = ln.number;
            if (!keys.insert(key).second)
                fail(file_, ln.number, "duplicate key '" + key + "'");
            const std::size_t written = ln.content.find_first_not_of(" \t");
            const std::size_t written_end = ln.content.find_last_not_of(" \t", colon == 0 ? 0 : colon - 1);
            node.map.emplace_back(std::move(key), std::move(value),
                                  ln.source_begin + (written == std::string::npos ? 0 : written),
                                  ln.source_begin + (written_end == std::string::npos ? 0 : written_end + 1));
            node.source_end = node.map.back().second.has_source_range()
                ? node.map.back().second.source_end
                : ln.source_end;
        }
        if (i < lines_.size() && lines_[i].indent > indent)
            fail(file_, lines_[i].number, "unexpected indentation");
        return node;
    }

    YamlNode parse_list(std::size_t& i, int indent) {
        YamlNode node;
        node.type = YamlNode::Type::List;
        node.line = lines_[i].number;
        node.source_begin = lines_[i].source_begin;
        while (i < lines_.size() && lines_[i].indent == indent &&
               (lines_[i].content.rfind("- ", 0) == 0 || lines_[i].content == "-")) {
            poll(checkpoint_);
            const Line& ln = lines_[i];
            const std::string raw_rest =
                ln.content == "-" ? std::string{} : ln.content.substr(2);
            const std::string rest = trim(raw_rest);
            const std::size_t rest_leading = raw_rest.find_first_not_of(" \t\r");
            const std::size_t rest_begin = ln.source_begin + 2 +
                (rest_leading == std::string::npos ? 0 : rest_leading);
            if (rest.empty()) {
                ++i;
                if (i < lines_.size() && lines_[i].indent > indent) {
                    node.list.push_back(parse_block(i, indent + 1));
                } else {
                    node.list.push_back(YamlNode{});
                }
                node.source_end = node.list.back().has_source_range()
                    ? node.list.back().source_end
                    : ln.source_end;
                continue;
            }
            const int rest_indent = indent + 2 + static_cast<int>(rest_leading);
            if (rest == "-" || rest.rfind("- ", 0) == 0) {
                // A list as the item: "- - a", its further items below the
                // second dash.
                lines_[i].indent = rest_indent;
                lines_[i].content = rest;
                lines_[i].source_begin = rest_begin;
                node.list.push_back(parse_block(i, rest_indent));
                node.source_end = node.list.back().source_end;
                continue;
            }
            if (rest.front() == '{' || rest.front() == '[') {
                // Flow item: "- {k: v}" / "- [a, b]" — the colon inside
                // belongs to the flow syntax, not to a block mapping.
                node.list.push_back(parse_scalar_text(raw_rest, file_, ln.number,
                                                      ln.source_begin + 2, checkpoint_));
                ++i;
                node.source_end = node.list.back().source_end;
                continue;
            }
            const std::size_t colon = find_key_colon(rest, checkpoint_);
            if (colon != std::string::npos) {
                // Map item: "- key: value" plus continuation lines below
                // its key. Rewrite this line as the first line of the item map.
                lines_[i].indent = rest_indent;
                lines_[i].content = rest;
                lines_[i].source_begin = rest_begin;
                YamlNode item = parse_map(i, rest_indent);
                node.list.push_back(std::move(item));
            } else {
                node.list.push_back(parse_scalar_text(raw_rest, file_, ln.number,
                                                      ln.source_begin + 2, checkpoint_));
                ++i;
            }
            node.source_end = node.list.back().has_source_range()
                ? node.list.back().source_end
                : ln.source_end;
        }
        return node;
    }

    std::vector<Line> lines_;
    std::string file_;
    const std::function<void()>& checkpoint_;
};

} // namespace

double YamlNode::as_double(bool* ok) const {
    if (ok) *ok = false;
    if (type != Type::Scalar) return 0.0;
    // Not strtod: it reads "1.5" as 1 in a program that has set a locale with a
    // decimal comma, and takes "nan" and "0x10" for numbers.
    std::string_view text = scalar;
    if (text.size() > 1 && text[0] == '+' && text[1] != '-') text.remove_prefix(1);
    double v = 0.0;
    if (!parse_double(text, v)) return 0.0;
    if (ok) *ok = true;
    return v;
}

bool YamlNode::as_bool(bool* ok) const {
    if (ok) *ok = true;
    if (scalar == "true" || scalar == "yes" || scalar == "on" || scalar == "1") return true;
    if (scalar == "false" || scalar == "no" || scalar == "off" || scalar == "0") return false;
    if (ok) *ok = false;
    return false;
}

namespace {
YamlNode parse_yaml_lines(const std::string& text, const std::string& filename,
                          const std::function<void()>& checkpoint);
} // namespace

YamlNode parse_yaml(const std::string& text, const std::string& filename,
                    const std::function<void()>& checkpoint) {
    try {
        return parse_yaml_lines(text, filename, checkpoint);
    } catch (const LineError& error) {
        AppError located = *error.structured();
        located.source_span = line_span(text, error.line());
        throw Error(std::move(located));
    }
}

namespace {

YamlNode parse_yaml_lines(const std::string& text, const std::string& filename,
                          const std::function<void()>& checkpoint) {
    poll(checkpoint);
    std::vector<Line> lines;
    std::istringstream in(text);
    std::string raw;
    int number = 0;
    std::size_t document_offset = 0;
    while (std::getline(in, raw)) {
        poll(checkpoint);
        ++number;
        if (raw.find('\t') != std::string::npos) {
            const std::string before_tab = raw.substr(0, raw.find('\t'));
            if (trim(before_tab).empty())
                fail(filename, number, "tabs are not allowed for indentation");
        }
        const std::string no_comment = strip_comment(raw, checkpoint);
        int indent = 0;
        while (indent < static_cast<int>(no_comment.size()) &&
               no_comment[static_cast<std::size_t>(indent)] == ' ')
            ++indent;
        const std::string content = trim(no_comment);
        if (!content.empty() && content != "---") {
            const std::size_t leading = no_comment.find_first_not_of(" \t\r");
            lines.push_back({indent, content, number, document_offset + leading,
                             document_offset + leading + content.size()});
        }
        document_offset += raw.size() + 1;
    }
    if (lines.empty()) return YamlNode{};
    // A single-line flow document ({k: v} or [a, b]) is valid YAML —
    // the form dump_yaml_flow produces and edit fields hand back.
    if (lines.size() == 1 &&
        (lines[0].content.front() == '{' || lines[0].content.front() == '['))
        return parse_scalar_text(lines[0].content, filename, lines[0].number,
                                 lines[0].source_begin, checkpoint);
    std::size_t i = 0;
    Parser parser(std::move(lines), filename, checkpoint);
    return parser.parse_block(i, 0);
}

} // namespace

namespace {

/// Where a scalar is written: inside `[...]` and `{...}`, or on a line of its
/// own.
enum class Place { Flow, Block };

/// Whether `text` without quotes reads back as itself. Quotes nobody asked for
/// are not harmless: a reader that keeps `quoted` apart, because `"&N"` is a text
/// and `&N` is an expression, would get another value. A sign that only other
/// YAML readers give a meaning (`&`, `*`, `!`) therefore needs none.
bool plain(const std::string& text, Place place) {
    if (text.empty() || text == "null" || text == "~") return false;
    // Blanks at the ends are trimmed on reading.
    if (text.front() == ' ' || text.back() == ' ') return false;
    // A flow mapping or a list item starts here.
    if (text.front() == '{') return false;
    if (text.front() == '-' && (text.size() == 1 || text[1] == ' ')) return false;
    const std::string_view structure = place == Place::Flow ? ":#[]{},\n\r\t" : ":#[]\n\r\t";
    if (text.find_first_of(structure) != std::string::npos) return false;
    // Quotes behind the first character belong to the text, as in
    // `region == "north"`, once every one of them is closed again.
    if (text.front() == '"' || text.front() == '\'') return false;
    QuoteScan scan;
    for (const char c : text) scan.consume(c);
    return !scan.inside();
}

/// `text` as it is written into a document. `quoted` asks for quotes where none
/// are needed: a TEXT scalar like "null" or "123" must not read back as null or
/// a number.
std::string scalar_text(const std::string& text, bool quoted, Place place) {
    if (!quoted && plain(text, place)) return text;
    // Text with double quotes is easier to read in single ones. Text with both
    // kinds, or with a line break or a tab, takes the double-quoted style WITH
    // escapes — the style that exists for exactly this. Refusing it instead
    // would make ordinary content (a page of recognized text quoting someone)
    // an error.
    const bool has_double = text.find('"') != std::string::npos;
    if (has_double && text.find_first_of("'\n\r\t") == std::string::npos) return "'" + text + "'";
    return escaped_double_quoted(text);
}

/// A key is written alike in a block and in a flow mapping.
std::string map_key(const std::string& key) {
    return scalar_text(key, false, Place::Flow);
}

} // namespace

std::string dump_yaml_flow(const YamlNode& node) {
    switch (node.type) {
    case YamlNode::Type::Null: return "null";
    case YamlNode::Type::Scalar: return scalar_text(node.scalar, node.quoted, Place::Flow);
    case YamlNode::Type::List: {
        std::string out = "[";
        for (std::size_t i = 0; i < node.list.size(); ++i) {
            if (i) out += ", ";
            out += dump_yaml_flow(node.list[i]);
        }
        return out + "]";
    }
    case YamlNode::Type::Map: {
        std::string out = "{";
        bool first = true;
        for (const auto& [key, value] : node.map) {
            if (!first) out += ", ";
            first = false;
            out += map_key(key) + ": " + dump_yaml_flow(value);
        }
        return out + "}";
    }
    }
    return "null";
}

std::string dump_yaml(const YamlNode& node, int indent) {
    const std::string pad(static_cast<std::size_t>(indent), ' ');
    std::string out;
    switch (node.type) {
    case YamlNode::Type::Null:
        out = "null";
        break;
    case YamlNode::Type::Scalar:
        out = scalar_text(node.scalar, node.quoted, Place::Block);
        break;
    case YamlNode::Type::Map: {
        if (node.map.empty()) {
            out = pad + "{}\n";
            break;
        }
        for (const auto& [k, v] : node.map) {
            out += pad + map_key(k) + ":";
            if (v.is_map() && v.map.empty()) {
                out += " {}\n";
            } else if (v.is_list() && v.list.empty()) {
                out += " []\n";
            } else if (v.is_map() ||
                       (v.is_list() && !v.list[0].is_scalar())) {
                out += "\n" + dump_yaml(v, indent + 2);
            } else if (v.is_list()) {
                out += " " + dump_yaml_flow(v) + "\n";
            } else {
                out += " " + dump_yaml(v, 0) + "\n";
            }
        }
        break;
    }
    case YamlNode::Type::List: {
        if (node.list.empty()) {
            out = pad + "[]\n";
            break;
        }
        for (const auto& item : node.list) {
            if (item.is_map() && item.map.empty()) {
                out += pad + "- {}\n";
            } else if (item.is_list() && item.list.empty()) {
                out += pad + "- []\n";
            } else if (item.is_map() || (item.is_list() && !item.list[0].is_scalar())) {
                // The first line starts behind the dash, the others below it.
                out += pad + "- " +
                       dump_yaml(item, indent + 2).substr(static_cast<std::size_t>(indent) + 2);
            } else if (item.is_list()) {
                out += pad + "- " + dump_yaml_flow(item) + "\n";
            } else {
                out += pad + "- " + dump_yaml(item, 0) + "\n";
            }
        }
        break;
    }
    }
    return out;
}

void set_path(YamlNode& root, const std::string& path, const std::string& value) {
    YamlNode* node = &root;
    std::size_t pos = 0;
    while (pos < path.size()) {
        std::size_t dot = path.find('.', pos);
        if (dot == std::string::npos) dot = path.size();
        const std::string seg = path.substr(pos, dot - pos);
        if (seg.empty())
            throw Error(validation_failed("set_path: empty path segment in '" + path + "'"));
        const bool is_index = std::isdigit(static_cast<unsigned char>(seg[0])) != 0;
        if (is_index) {
            const std::size_t idx = static_cast<std::size_t>(std::atol(seg.c_str()));
            if (!node->is_list()) {
                node->type = YamlNode::Type::List;
            }
            while (node->list.size() <= idx) node->list.emplace_back();
            node = &node->list[idx];
        } else {
            if (!node->is_map()) node->type = YamlNode::Type::Map;
            node = &node->insert(seg);
        }
        pos = dot + 1;
    }
    *node = parse_scalar_text(value, "--set", 0, 0);
}

std::optional<SourceSpan> source_span_of(const YamlNode& node) {
    if (!node.has_source_range()) return std::nullopt;
    return SourceSpan{node.source_begin, node.source_end - node.source_begin};
}

std::optional<SourceSpan> key_span_of(const YamlNode::Entry& entry) {
    if (!entry.has_key_range()) return std::nullopt;
    return SourceSpan{entry.key_begin, entry.key_end - entry.key_begin};
}

std::optional<AppError> located(const Error& error, std::optional<SourceSpan> span) {
    const AppError* structured = error.structured();
    if (!span || structured == nullptr || structured->source_span || structured->code == ErrorCode::Cancelled)
        return std::nullopt;
    AppError out = *structured;
    out.source_span = span;
    return out;
}

} // namespace cworks
