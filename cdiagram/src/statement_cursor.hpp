// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: reading one statement from left to right. The class and the ER
// parser are written along Mermaid's grammars, token after token, and share
// the steps such a reader takes: skip blanks, take a symbol, a quoted text or
// a text in brackets, look at what is left. Nothing here searches the
// statement for a symbol: an arrow inside a quoted cardinality, or a colon in
// a label, is where the grammar has it and nowhere else.
#pragma once

#include <cctype>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace cdiagram::detail {

class StatementCursor {
public:
    explicit StatementCursor(std::string_view text) : text_(text) {}

    std::size_t position() const { return at_; }
    void go(std::size_t position) { at_ = position; }

    bool at_end() const { return at_ >= text_.size(); }
    /// The character `ahead` of the next one, or 0 behind the end.
    char peek(std::size_t ahead = 0) const {
        return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0';
    }
    bool sees(std::string_view token) const {
        return text_.compare(at_, token.size(), token) == 0;
    }
    std::string_view rest() const { return text_.substr(at_ < text_.size() ? at_ : text_.size()); }

    static bool blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
    /// A character of a word: a letter of any script, a digit or `_`.
    static bool word_byte(char c) {
        const auto byte = static_cast<unsigned char>(c);
        return std::isalnum(byte) != 0 || byte >= 0x80 || c == '_';
    }

    /// Skip blanks; returns whether there were any.
    bool skip_blanks() {
        const std::size_t before = at_;
        while (at_ < text_.size() && blank(text_[at_])) ++at_;
        return at_ > before;
    }
    void advance(std::size_t count = 1) { at_ += count; }

    /// Take `token` if it stands here.
    bool take(std::string_view token) {
        if (!sees(token)) return false;
        at_ += token.size();
        return true;
    }

    /// Take `phrase` if it stands here as whole words, whatever the case of
    /// its ASCII letters; one blank in it stands for any number of them.
    bool take_phrase(std::string_view phrase) {
        const std::size_t before = at_;
        for (const char c : phrase) {
            if (c == ' ') {
                if (!skip_blanks()) {
                    at_ = before;
                    return false;
                }
                continue;
            }
            const char here = peek();
            const char lower = here >= 'A' && here <= 'Z' ? static_cast<char>(here - 'A' + 'a') : here;
            if (at_end() || lower != c) {
                at_ = before;
                return false;
            }
            ++at_;
        }
        const bool goes_on = word_byte(peek()) || (peek() == '-' && word_byte(peek(1)));
        if (!phrase.empty() && word_byte(phrase.back()) && goes_on) {
            at_ = before;
            return false;
        }
        return true;
    }

    /// Take the text between two `mark` characters, the first of which stands
    /// here. Nothing is taken when it is never closed.
    std::optional<std::string> take_quoted(char mark = '"') {
        if (at_end() || text_[at_] != mark) return std::nullopt;
        const std::size_t close = text_.find(mark, at_ + 1);
        if (close == std::string_view::npos) return std::nullopt;
        std::string out(text_.substr(at_ + 1, close - at_ - 1));
        at_ = close + 1;
        return out;
    }

    /// Take the text in a pair of brackets, the opening one of which stands
    /// here. The same brackets inside it have to be closed first; those in
    /// quotes are text. Nothing is taken when the pair is not closed `within`
    /// so many characters: a reader that goes on after a failure, and may meet
    /// the next bracket right away, has to give a limit.
    std::optional<std::string> take_bracketed(char open, char close,
                                              std::size_t within = std::string_view::npos) {
        if (at_end() || text_[at_] != open) return std::nullopt;
        std::size_t depth = 0;
        bool quoted = false;
        const std::size_t left = text_.size() - at_;
        const std::size_t end = at_ + (within < left ? within : left);
        for (std::size_t i = at_; i < end; ++i) {
            const char c = text_[i];
            if (c == '"') quoted = !quoted;
            else if (quoted) continue;
            else if (c == open) ++depth;
            else if (c == close && --depth == 0) {
                std::string out(text_.substr(at_ + 1, i - at_ - 1));
                at_ = i + 1;
                return out;
            }
        }
        return std::nullopt;
    }

    /// Take the type parameters `~…~` that stand here, without the outer
    /// tildes. A tilde between two words opens another pair: `~K, List~V~~`.
    /// `within` is that of take_bracketed.
    std::optional<std::string> take_generic(std::size_t within = std::string_view::npos) {
        if (peek() != '~') return std::nullopt;
        std::size_t depth = 1;
        const std::size_t left = text_.size() - at_;
        const std::size_t end = at_ + (within < left ? within : left);
        for (std::size_t i = at_ + 1; i < end && text_[i] != '{' && text_[i] != '"'; ++i) {
            if (text_[i] != '~') continue;
            if (word_byte(text_[i - 1]) && i + 1 < text_.size() && word_byte(text_[i + 1])) {
                ++depth;
            } else if (--depth == 0) {
                std::string out(text_.substr(at_ + 1, i - at_ - 1));
                at_ = i + 1;
                return out;
            }
        }
        return std::nullopt;
    }

private:
    std::string_view text_;
    std::size_t at_ = 0;
};

} // namespace cdiagram::detail
