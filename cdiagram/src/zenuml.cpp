// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// ZenUML (`zenuml`): a sequence diagram written like a program. Calls nest in
// braces (`A.load() { B.read() }`), and who calls follows from where a call
// stands. This file reads the language into the model of a sequence diagram;
// sequence.cpp lays it out.

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"
#include "links.hpp"
#include "sequence_model.hpp"
#include "source.hpp"

namespace cdiagram::detail {

namespace {

using namespace sequence;

constexpr const char* kType = "zenuml";
/// Stands for the caller outside of the diagram until it is known whether
/// anybody needs one.
constexpr std::size_t kOutside = std::numeric_limits<std::size_t>::max();

/// A statement, a brace, or a comment, in the order of the source.
struct Token {
    enum class Kind { Statement, Open, Close, Comment };
    Kind kind = Kind::Statement;
    std::string text;
    std::size_t line = 0;
};

bool is_name_char(char c) {
    // Bytes above ASCII belong to the letters of other scripts.
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '$' ||
           static_cast<unsigned char>(c) >= 0x80;
}

/// Where the name that begins at `at` ends: a quoted text or a run of name
/// characters. Equal to `at` when there is none.
std::size_t name_end(std::string_view text, std::size_t at) {
    if (at < text.size() && text[at] == '"') {
        const std::size_t close = text.find('"', at + 1);
        return close == std::string_view::npos ? at : close + 1;
    }
    std::size_t end = at;
    while (end < text.size() && is_name_char(text[end]) &&
           // `A->B` and `A-B`: a dash before `>` begins the arrow.
           !(text[end] == '-' && end + 1 < text.size() && text[end + 1] == '>'))
        ++end;
    return end;
}

std::size_t skip_spaces(std::string_view text, std::size_t at) {
    while (at < text.size() && (text[at] == ' ' || text[at] == '\t')) ++at;
    return at;
}

/// `A->B: anything`: the text runs to the end of the line, braces and all.
bool is_async_message(std::string_view text) {
    std::size_t at = 0;
    if (text.starts_with('@')) at = skip_spaces(text, name_end(text, 1));
    const std::size_t from = name_end(text, at);
    if (from == at) return false;
    at = skip_spaces(text, from);
    if (text.compare(at, 2, "->") != 0) return false;
    at = skip_spaces(text, at + 2);
    const std::size_t to = name_end(text, at);
    if (to == at) return false;
    at = skip_spaces(text, to);
    return at < text.size() && text[at] == ':';
}

std::vector<Token> tokenize(const Document& source) {
    std::vector<Token> out;
    const std::vector<SourceLine>& lines = significant_lines(source);
    for (std::size_t li = 1; li < lines.size(); ++li) {
        const std::string& text = lines[li].text;
        std::size_t start = 0;
        const auto statement = [&](std::size_t end) {
            std::string one = cworks::trim(text.substr(start, end - start));
            if (!one.empty())
                out.push_back({Token::Kind::Statement, std::move(one), lines[li].number});
        };
        bool quoted = false;
        int parens = 0;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (i == start) {
                i = start = skip_spaces(text, i);
                const std::string_view rest = std::string_view(text).substr(start);
                if (rest.starts_with("//")) {
                    out.push_back({Token::Kind::Comment, cworks::trim(text.substr(start + 2)),
                                   lines[li].number});
                    start = text.size();
                    break;
                }
                if (is_async_message(rest) || is_click_statement(rest)) break;
                if (i >= text.size()) break;
            }
            const char c = text[i];
            if (c == '"') quoted = !quoted;
            if (quoted) continue;
            if (c == '(') ++parens;
            if (c == ')' && parens > 0) --parens;
            if (parens > 0) continue;
            if (c == '{' || c == '}' || c == ';') {
                statement(i);
                if (c != ';')
                    out.push_back({c == '{' ? Token::Kind::Open : Token::Kind::Close,
                                   std::string(1, c), lines[li].number});
                start = i + 1;
            } else if (c == '/' && text.compare(i, 2, "//") == 0) {
                // A comment after a statement is one to the reader of the
                // source only, as in Mermaid.
                statement(i);
                start = text.size();
                break;
            }
        }
        statement(text.size());
    }
    return out;
}

/// `( … )` at the start of `text`: what is inside; nothing when it is none.
std::string in_parens(const std::string& text) {
    const std::string trimmed = cworks::trim(text);
    if (trimmed.size() < 2 || trimmed.front() != '(' || trimmed.back() != ')') return trimmed;
    return cworks::trim(trimmed.substr(1, trimmed.size() - 2));
}

class Reader {
public:
    explicit Reader(const RenderOptions& options) : options_(options) {}

    Model read(const Document& source) {
        const std::vector<Token> tokens = tokenize(source);
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            const Token& token = tokens[i];
            line_ = token.line;
            switch (token.kind) {
            case Token::Kind::Comment:
                // Lines of comment follow each other above what they are about.
                if (!token.text.empty())
                    comment_ += (comment_.empty() ? "" : "<br>") + token.text;
                break;
            case Token::Kind::Close: close(); break;
            case Token::Kind::Open:
                // A brace that no statement opened. Its content still counts.
                warn("'{' follows no call or fragment (ignored)");
                frames_.push_back({});
                break;
            case Token::Kind::Statement: {
                const bool block = i + 1 < tokens.size() && tokens[i + 1].kind == Token::Kind::Open;
                if (!statement(token.text, block))
                    diagnose_unrecognized(options_, kType, token.line, token.text, kKnown);
                else if (block)
                    ++i; // its frame is open
                comment_.clear();
                break;
            }
            }
        }
        if (!frames_.empty()) {
            warn("a '{' is never closed (closed at the end)");
            while (!frames_.empty()) close();
        }
        end_fragment();
        if (model_.participants.empty())
            throw Error(cworks::validation_failed("zenuml: no interactions"));
        seat_outside_caller();
        return std::move(model_);
    }

private:
    /// An open brace.
    struct Frame {
        enum class Kind { Plain, Call, Fragment, Group };
        Kind kind = Kind::Plain;
        std::size_t callee = 0;  ///< Call
        std::size_t caller = 0;
        std::string result;      ///< Call: what its value is assigned to
        BlockType block = BlockType::Opt; ///< Fragment
        std::size_t children = 0; ///< of a `par`, each of which runs on its own
    };

    static inline const std::vector<std::string> kKnown = {
        "A.method()", "A->B: text", "new A()", "return", "if", "else", "while", "for",
        "forEach", "loop", "opt", "par", "try", "catch", "finally", "group", "click"};

    void warn(const std::string& message) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning, at_line(kType, line_, message));
    }

    // -- participants --------------------------------------------------------------

    /// The participant `id`, which comes into being when it is new, and
    /// whether it did.
    std::pair<std::size_t, bool> enter(const std::string& id, const std::string& label) {
        const auto [found, added] = index_.emplace(id, model_.participants.size());
        if (added)
            model_.participants.push_back({id, {label, std::nullopt, line_}, ActorKind::Box});
        return {found->second, added};
    }

    /// The participant called `name` in the source, with or without quotes.
    std::size_t participant(std::string_view name) {
        const std::string id = unquote(name);
        return enter(id, id).first;
    }

    /// Who acts at this point: whoever was called last and has not returned.
    std::size_t current() const {
        for (std::size_t i = frames_.size(); i-- > 0;)
            if (frames_[i].kind == Frame::Kind::Call) return frames_[i].callee;
        return starter_;
    }

    /// Everybody has a number except the caller outside, whose place is on the
    /// left of all others.
    void seat_outside_caller() {
        const bool needed = std::any_of(
            model_.steps.begin(), model_.steps.end(), [](const Step& step) {
                return step.kind == StepKind::Message &&
                       (step.from == kOutside || step.to == kOutside);
            });
        if (!needed) return;
        const auto move = [](std::size_t& index) { index = index == kOutside ? 0 : index + 1; };
        for (Step& step : model_.steps) {
            move(step.from);
            move(step.to);
            move(step.actor);
        }
        for (Group& group : model_.groups) {
            ++group.first;
            ++group.last;
        }
        model_.participants.insert(model_.participants.begin(),
                                   {"", {"", std::nullopt, 0}, ActorKind::Outside});
    }

    // -- statements ----------------------------------------------------------------

    Step& step(StepKind kind) {
        // In a `par` every statement runs beside the others.
        if (!frames_.empty() && frames_.back().kind == Frame::Kind::Fragment &&
            frames_.back().block == BlockType::Par && kind != StepKind::BlockEnd &&
            begins_ && frames_.back().children++ > 0) {
            Step divider;
            divider.kind = StepKind::BlockDivider;
            divider.line = line_;
            model_.steps.push_back(std::move(divider));
        }
        begins_ = false;
        Step out;
        out.kind = kind;
        out.line = line_;
        model_.steps.push_back(std::move(out));
        return model_.steps.back();
    }

    bool statement(const std::string& text, bool block) {
        begins_ = true;
        const std::size_t end = name_end(text, 0);
        const std::string word = text.substr(0, end);
        const std::string rest = cworks::trim(text.substr(end));
        if (continue_fragment(word, rest, block)) return true;
        end_fragment();
        if (is_click_statement(text))
            return read_click_statement({text, line_, 0}, options_, kType, model_.links);
        if (text.front() == '@') return annotated(text, block);
        if (begin_fragment(word, rest, block)) return true;
        if (word == "return") {
            answer(rest);
            return true;
        }
        if (word == "group" && block) {
            Group group;
            group.label = {unquote(rest), std::nullopt, line_};
            model_.groups.push_back(std::move(group));
            frames_.push_back({Frame::Kind::Group, 0, 0, "", BlockType::Opt, 0});
            return true;
        }
        if (is_async_message(text)) {
            async_message(text, false);
            return true;
        }
        return call(text, block) || (!block && declare(text, ActorKind::Box));
    }

    /// `@Actor A`, `@Starter(A)`, `@return A->B: x`, or `@return` alone, which
    /// is about the message after it.
    bool annotated(const std::string& text, bool block) {
        const std::size_t end = name_end(text, 1);
        const std::string word = text.substr(1, end - 1);
        const std::string rest = cworks::trim(text.substr(end));
        if (word.empty() || block) return false;
        if (word == "return" || word == "reply") {
            if (rest.empty()) {
                reply_next_ = true;
                return true;
            }
            if (is_async_message(rest)) {
                async_message(rest, true);
                return true;
            }
            if (rest.find("->") != std::string::npos) return false;
            answer(rest);
            return true;
        }
        if (word == "Starter" || word == "starter") {
            const std::string name = in_parens(rest);
            if (name.empty()) return false;
            starter_ = participant(name);
            return true;
        }
        static constexpr std::pair<std::string_view, ActorKind> kKinds[] = {
            {"Actor", ActorKind::Person},       {"Boundary", ActorKind::Boundary},
            {"Control", ActorKind::Control},    {"Entity", ActorKind::Entity},
            {"Database", ActorKind::Database},  {"Queue", ActorKind::Queue},
            {"Collections", ActorKind::Collections}};
        if (rest.empty()) return false;
        for (const auto& [name, kind] : kKinds)
            if (word == name) return declare(rest, kind);
        if (!declare(rest, ActorKind::Box)) return false;
        diagnose_unsupported(options_, kType, line_, "@" + word,
                             "there is no such picture; the participant is a box");
        return true;
    }

    /// `A`, `A as Label`, `<<stereotype>> A`, and several of them in a group.
    bool declare(const std::string& text, ActorKind kind) {
        std::string stereotype;
        std::size_t at = 0;
        if (text.starts_with("<<")) {
            const std::size_t close = text.find(">>");
            if (close == std::string::npos) return false;
            stereotype = "\xC2\xAB" + cworks::trim(text.substr(2, close - 2)) + "\xC2\xBB<br>";
            at = skip_spaces(text, close + 2);
        }
        struct Declared {
            std::string name, label;
        };
        std::vector<Declared> all;
        const bool grouped = !frames_.empty() && frames_.back().kind == Frame::Kind::Group;
        while (at < text.size()) {
            std::size_t end = name_end(text, at);
            if (end == at) return false;
            Declared one{text.substr(at, end - at), {}};
            at = skip_spaces(text, end);
            if (text.compare(at, 3, "as ") == 0) {
                const std::size_t from = skip_spaces(text, at + 3);
                end = name_end(text, from);
                if (end == from) return false;
                one.label = unquote(text.substr(from, end - from));
                at = skip_spaces(text, end);
            }
            all.push_back(std::move(one));
            if (!grouped && at < text.size()) return false;
        }
        if (all.empty()) return false;
        for (const Declared& one : all) {
            const std::size_t before = model_.participants.size();
            const std::size_t index = participant(one.name);
            Participant& who = model_.participants[index];
            if (!one.label.empty()) who.label.source = one.label;
            if (!stereotype.empty()) who.label.source = stereotype + who.label.source;
            if (kind != ActorKind::Box) who.kind = kind;
            if (!grouped) continue;
            Group& group = model_.groups.back();
            if (index < before) {
                warn("'" + excerpt(who.id) + "' is known already and stays outside of the group");
                continue;
            }
            if (!group.has_members) group.first = index;
            group.last = index;
            group.has_members = true;
        }
        return true;
    }

    /// `A->B: text`; `reply` for the answer to an earlier message.
    void async_message(const std::string& text, bool reply) {
        const std::size_t from_end = name_end(text, 0);
        const std::size_t to_begin = skip_spaces(text, text.find("->", from_end) + 2);
        const std::size_t to_end = name_end(text, to_begin);
        const std::size_t from = participant(std::string_view(text).substr(0, from_end));
        const std::size_t to =
            participant(std::string_view(text).substr(to_begin, to_end - to_begin));
        Step& message = step(StepKind::Message);
        message.from = from;
        message.to = to;
        message.arrow = {Head::None, Head::Open, reply || reply_next_};
        reply_next_ = false;
        message.text = {cworks::trim(text.substr(text.find(':', to_end) + 1)), std::nullopt, line_,
                        comment_};
    }

    /// What stands before the `=`: `x`, `Type x`, or the name in quotes.
    struct Assigned {
        std::string name;
        std::string type;
        /// `Type x` is written the other way round in a diagram.
        std::string text() const { return type.empty() ? name : name + ": " + type; }
    };
    static Assigned read_assigned(const std::string& left) {
        const std::size_t at = left.find_last_of(" \t");
        if (left.size() > 1 && left.back() == '"')
            if (const std::size_t open = left.rfind('"', left.size() - 2); open != std::string::npos)
                return {unquote(std::string_view(left).substr(open)),
                        cworks::trim(left.substr(0, open))};
        if (at == std::string::npos) return {left, {}};
        return {left.substr(at + 1), cworks::trim(left.substr(0, at))};
    }

    /// `[Type] [x =] [A->][B.]method(…)` or `[x =] new B(…)`, with what it
    /// causes in braces.
    bool call(const std::string& text, bool block) {
        std::string_view rest = text;
        Assigned assigned;
        if (const std::size_t equals = assignment(rest); equals != std::string_view::npos) {
            assigned = read_assigned(cworks::trim(std::string(rest.substr(0, equals))));
            rest = rest.substr(skip_spaces(rest, equals + 1));
        }
        if (rest.starts_with("await ")) rest = rest.substr(skip_spaces(rest, 6));
        if (starts_word(rest, "new")) return create(rest, assigned.name, block);

        std::size_t caller = current();
        std::size_t at = 0;
        std::size_t end = name_end(rest, 0);
        if (end == 0) return false;
        const std::size_t arrow = skip_spaces(rest, end);
        std::optional<std::string_view> from;
        if (rest.compare(arrow, 2, "->") == 0) {
            from = rest.substr(0, end);
            at = skip_spaces(rest, arrow + 2);
            end = name_end(rest, at);
            if (end == at) return false;
        }
        std::optional<std::string_view> to;
        std::string_view method;
        if (end < rest.size() && rest[end] == '.') {
            to = rest.substr(at, end - at);
            method = rest.substr(end + 1);
        } else if (from) {
            // `A->B`: a message that says nothing.
            if (end != rest.size()) return false;
            to = rest.substr(at, end - at);
        } else {
            // `method()` of whoever acts; without parentheses it is a name.
            if (end >= rest.size() || rest[end] != '(') return false;
            method = rest;
        }
        if (to && method.empty() && !from) return false;
        if (from) caller = participant(*from);
        const std::size_t callee = to ? participant(*to) : caller;
        message(caller, callee, std::string(method), assigned.text(), block, false);
        return true;
    }

    /// `new B(…)`. The object goes by the `name` it is assigned to, else by
    /// its type.
    bool create(std::string_view text, const std::string& name, bool block) {
        const std::size_t begin = skip_spaces(text, 3);
        const std::size_t end = name_end(text, begin);
        if (end == begin) return false;
        const std::string type = unquote(text.substr(begin, end - begin));
        const std::string arguments = in_parens(std::string(text.substr(end)));
        const auto [index, added] =
            name.empty() ? enter(type, type) : enter(name, name + ": " + type);
        if (added)
            step(StepKind::Create).actor = index;
        else
            warn("'" + excerpt(name.empty() ? type : name) +
                 "' exists already and is called instead of created");
        message(current(), index,
                "\xC2\xAB" "create" + (arguments.empty() ? "" : "(" + arguments + ")") + "\xC2\xBB",
                "", block, true);
        return true;
    }

    /// A call: the callee is active until its brace closes, or only for the
    /// moment when it has none.
    void message(std::size_t caller, std::size_t callee, std::string text, std::string result,
                 bool block, bool creates) {
        Step& call = step(StepKind::Message);
        call.from = caller;
        call.to = callee;
        call.arrow = {Head::None, creates ? Head::Open : Head::Filled, creates};
        call.activates = callee != kOutside;
        call.text = {std::move(text), std::nullopt, line_, comment_};
        Frame frame;
        frame.kind = Frame::Kind::Call;
        frame.callee = callee;
        frame.caller = caller;
        frame.result = std::move(result);
        frames_.push_back(std::move(frame));
        if (!block) close();
    }

    /// `return x`: a dashed message back to whoever called.
    void answer(const std::string& value) {
        const auto call = std::find_if(frames_.rbegin(), frames_.rend(), [](const Frame& frame) {
            return frame.kind == Frame::Kind::Call;
        });
        if (call == frames_.rend() && starter_ == kOutside) {
            warn("'return' outside of a call returns to nobody (ignored)");
            return;
        }
        if (call == frames_.rend()) {
            back(starter_, kOutside, value);
            return;
        }
        back(call->callee, call->caller, value);
    }

    void back(std::size_t from, std::size_t to, const std::string& value) {
        Step& message = step(StepKind::Message);
        message.from = from;
        message.to = to;
        message.arrow = {Head::None, Head::Open, true};
        message.text = {value, std::nullopt, line_, comment_};
    }

    // -- fragments -----------------------------------------------------------------

    void open_fragment(BlockType type, const std::string& label) {
        Step& start = step(StepKind::BlockStart);
        start.block = type;
        start.text = {label, std::nullopt, line_, comment_};
        Frame frame;
        frame.kind = Frame::Kind::Fragment;
        frame.block = type;
        frames_.push_back(std::move(frame));
    }

    bool begin_fragment(const std::string& word, const std::string& rest, bool block) {
        struct Word {
            std::string_view word;
            BlockType type;
        };
        static constexpr Word kWords[] = {
            {"if", BlockType::Alt},      {"while", BlockType::Loop},   {"for", BlockType::Loop},
            {"forEach", BlockType::Loop}, {"foreach", BlockType::Loop}, {"loop", BlockType::Loop},
            {"opt", BlockType::Opt},     {"par", BlockType::Par},      {"try", BlockType::Try},
            {"critical", BlockType::Critical}};
        if (!block) return false;
        for (const Word& known : kWords)
            if (word == known.word) {
                open_fragment(known.type, in_parens(rest));
                return true;
            }
        return false;
    }

    /// `else if (…)`, `else`, `catch (…)`, `finally`: the next part of the
    /// fragment whose brace closed just before.
    bool continue_fragment(const std::string& word, const std::string& rest, bool block) {
        if (!ending_ || !block) return false;
        const bool fits = (*ending_ == BlockType::Alt && word == "else") ||
                          (*ending_ == BlockType::Try && (word == "catch" || word == "finally"));
        if (!fits) return false;
        std::string label = rest;
        if (word == "else") {
            if (starts_word(rest, "if") || rest.starts_with("if(")) label = in_parens(rest.substr(2));
            if (label.empty()) label = "else";
        } else {
            label = word + (rest.empty() ? "" : " " + in_parens(rest));
        }
        Frame frame;
        frame.kind = Frame::Kind::Fragment;
        frame.block = *ending_;
        ending_.reset();
        begins_ = false;
        Step& divider = step(StepKind::BlockDivider);
        divider.text = {label, std::nullopt, line_, comment_};
        frames_.push_back(std::move(frame));
        return true;
    }

    /// A fragment ends when no `else` or `catch` follows its brace.
    void end_fragment() {
        if (!ending_) return;
        ending_.reset();
        const bool begins = begins_;
        begins_ = false;
        step(StepKind::BlockEnd);
        begins_ = begins;
    }

    void close() {
        end_fragment();
        if (frames_.empty()) {
            warn("'}' closes nothing (ignored)");
            return;
        }
        const Frame frame = std::move(frames_.back());
        frames_.pop_back();
        begins_ = false;
        switch (frame.kind) {
        case Frame::Kind::Plain:
        case Frame::Kind::Group: break;
        case Frame::Kind::Fragment: ending_ = frame.block; break;
        case Frame::Kind::Call:
            if (!frame.result.empty()) {
                comment_.clear();
                back(frame.callee, frame.caller, frame.result);
                if (frame.callee != kOutside) model_.steps.back().deactivates = true;
            } else if (frame.callee != kOutside) {
                step(StepKind::Deactivate).actor = frame.callee;
            }
            break;
        }
    }

    /// Where the `=` of an assignment stands: before any parenthesis.
    static std::size_t assignment(std::string_view text) {
        bool quoted = false;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '"') quoted = !quoted;
            if (quoted) continue;
            if (text[i] == '(') break;
            if (text[i] == '=') return i > 0 ? i : std::string_view::npos;
        }
        return std::string_view::npos;
    }

    const RenderOptions& options_;
    Model model_;
    std::map<std::string, std::size_t, std::less<>> index_;
    std::vector<Frame> frames_;
    std::optional<BlockType> ending_; ///< its brace is closed, its end not yet a step
    std::string comment_;             ///< waiting for what it is about
    std::size_t starter_ = kOutside;
    std::size_t line_ = 0;
    bool reply_next_ = false; ///< `@return` stood on the line before
    bool begins_ = false;     ///< the next step is the first of its statement
};

} // namespace

cplot::Scene build_zenuml(const Document& source, const RenderOptions& options) {
    const FrontMatter matter(source, options, kType);
    return sequence::draw(Reader(options).read(source), matter, options, kType);
}

} // namespace cdiagram::detail
