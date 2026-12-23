// ckplots cdiagram — reading a statement from left to right
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: the steps the architecture, block and C4 parsers are made of.
// Each of them follows its grammar token by token; none searches a statement
// for a symbol, because the symbol may stand inside a quoted label.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace cdiagram::detail {

/// A whole number of digits only. Nothing for any other text; one beyond a
/// million counts as a million, which is more than any limit it is held against.
inline std::optional<int> whole_number(std::string_view text) {
    if (text.empty()) return std::nullopt;
    int value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value >= 100000 ? 1000000 : 10 * value + (c - '0');
    }
    return value;
}

class Cursor {
public:
    explicit Cursor(std::string_view text) : text_(text) {}

    std::size_t position() const { return at_; }
    void go(std::size_t position) { at_ = position; }
    bool at_end() const { return at_ >= text_.size(); }
    /// The character `ahead` of the next one, 0 behind the end.
    char peek(std::size_t ahead = 0) const {
        return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0';
    }
    /// The one before the next, 0 at the beginning.
    char previous() const { return at_ > 0 ? text_[at_ - 1] : '\0'; }
    std::string_view rest() const { return at_end() ? std::string_view{} : text_.substr(at_); }
    std::string_view between(std::size_t from, std::size_t to) const {
        return text_.substr(from, to - from);
    }

    static bool blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
    /// A character of a name: a letter of any script, a digit or `_`.
    static bool name_char(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '_' || static_cast<unsigned char>(c) >= 0x80;
    }

    /// Skip white space; whether there was any.
    bool skip_blanks() {
        const std::size_t before = at_;
        while (!at_end() && blank(peek())) ++at_;
        return at_ > before;
    }
    void advance(std::size_t count = 1) { at_ += count; }
    bool sees(std::string_view token) const { return rest().substr(0, token.size()) == token; }
    bool take(std::string_view token) {
        if (!sees(token)) return false;
        at_ += token.size();
        return true;
    }
    /// Take `word` if it stands here as a whole word.
    bool take_word(std::string_view word) {
        if (!sees(word) || name_char(peek(word.size())) || peek(word.size()) == '-') return false;
        at_ += word.size();
        return true;
    }

    /// A name: name characters, with single hyphens between them. Empty when
    /// there is none here.
    std::string_view take_name() {
        const std::size_t from = at_;
        while (name_char(peek()) || (at_ > from && peek() == '-' && name_char(peek(1)))) ++at_;
        return between(from, at_);
    }

    /// The text between `open`, which has to stand here, and the first `close`
    /// behind it that is not inside double quotes. Nothing is taken when one
    /// of them is missing.
    std::optional<std::string_view> take_enclosed(std::string_view open, std::string_view close) {
        if (!sees(open)) return std::nullopt;
        const std::size_t from = at_ + open.size();
        bool quoted = false;
        for (std::size_t i = from; i < text_.size(); ++i) {
            if (!quoted && text_.compare(i, close.size(), close) == 0) {
                at_ = i + close.size();
                return between(from, i);
            }
            if (text_[i] == '"') quoted = !quoted;
        }
        return std::nullopt;
    }

    /// The text between the double quote that stands here and the next one.
    std::optional<std::string_view> take_quoted() {
        const std::size_t from = at_ + 1;
        const std::size_t end = text_.find('"', from);
        if (peek() != '"' || end == std::string_view::npos) return std::nullopt;
        at_ = end + 1;
        return between(from, end);
    }

private:
    std::string_view text_;
    std::size_t at_ = 0;
};

} // namespace cdiagram::detail
