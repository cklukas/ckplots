// ckplots base — shared utilities
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "cworks/text.hpp"

#include <algorithm>

namespace cworks {

bool valid_utf8(std::string_view text) noexcept {
    const auto continuation = [](unsigned char byte) {
        return (byte & 0xC0U) == 0x80U;
    };
    std::size_t index = 0;
    while (index < text.size()) {
        const unsigned char first =
            static_cast<unsigned char>(text[index]);
        if (first <= 0x7FU) {
            ++index;
            continue;
        }
        if (first >= 0xC2U && first <= 0xDFU) {
            if (index + 1 >= text.size() ||
                !continuation(
                    static_cast<unsigned char>(text[index + 1])))
                return false;
            index += 2;
            continue;
        }
        if (first >= 0xE0U && first <= 0xEFU) {
            if (index + 2 >= text.size()) return false;
            const unsigned char second =
                static_cast<unsigned char>(text[index + 1]);
            const unsigned char third =
                static_cast<unsigned char>(text[index + 2]);
            if (!continuation(third)) return false;
            if (first == 0xE0U) {
                if (second < 0xA0U || second > 0xBFU) return false;
            } else if (first == 0xEDU) {
                if (second < 0x80U || second > 0x9FU) return false;
            } else if (!continuation(second)) {
                return false;
            }
            index += 3;
            continue;
        }
        if (first >= 0xF0U && first <= 0xF4U) {
            if (index + 3 >= text.size()) return false;
            const unsigned char second =
                static_cast<unsigned char>(text[index + 1]);
            const unsigned char third =
                static_cast<unsigned char>(text[index + 2]);
            const unsigned char fourth =
                static_cast<unsigned char>(text[index + 3]);
            if (!continuation(third) || !continuation(fourth))
                return false;
            if (first == 0xF0U) {
                if (second < 0x90U || second > 0xBFU) return false;
            } else if (first == 0xF4U) {
                if (second < 0x80U || second > 0x8FU) return false;
            } else if (!continuation(second)) {
                return false;
            }
            index += 4;
            continue;
        }
        return false;
    }
    return true;
}

std::string xml_safe_text(std::string_view text, std::size_t* replaced) {
    constexpr std::string_view kReplacement = "\xEF\xBF\xBD";
    std::string out;
    out.reserve(text.size());
    std::size_t count = 0;
    std::size_t index = 0;
    while (index < text.size()) {
        const unsigned char first = static_cast<unsigned char>(text[index]);
        if (first < 0x80U) {
            if (first >= 0x20U || first == '\t' || first == '\n' || first == '\r') {
                out.push_back(text[index]);
            } else {
                out += kReplacement;
                ++count;
            }
            ++index;
            continue;
        }
        // The length a lead byte announces and the range its second byte may
        // take: the range excludes overlong forms, surrogates and what lies
        // beyond U+10FFFF, so every sequence that passes is one character.
        std::size_t length = 0;
        unsigned char low = 0x80U;
        unsigned char high = 0xBFU;
        if (first >= 0xC2U && first <= 0xDFU) length = 2;
        else if (first >= 0xE0U && first <= 0xEFU) length = 3;
        else if (first >= 0xF0U && first <= 0xF4U) length = 4;
        if (first == 0xE0U) low = 0xA0U;
        if (first == 0xEDU) high = 0x9FU;
        if (first == 0xF0U) low = 0x90U;
        if (first == 0xF4U) high = 0x8FU;
        std::size_t good = 1;
        while (length != 0 && good < length && index + good < text.size()) {
            const unsigned char byte = static_cast<unsigned char>(text[index + good]);
            if (byte < low || byte > high) break;
            low = 0x80U;
            high = 0xBFU;
            ++good;
        }
        const std::string_view sequence = text.substr(index, good);
        const bool noncharacter = sequence == "\xEF\xBF\xBE" || sequence == "\xEF\xBF\xBF";
        if (length != 0 && good == length && !noncharacter) {
            out += sequence;
        } else {
            out += kReplacement;
            ++count;
        }
        index += good;
    }
    if (replaced != nullptr) *replaced = count;
    return out;
}

std::string closest_match(const std::string& needle,
                          const std::vector<std::string>& candidates) {
    // Two DP rows, reused for every candidate: a suggestion is computed on
    // an error path that may run once per offending cell of a large sheet.
    std::vector<std::size_t> prev, cur;
    const auto distance = [&](const std::string& b) {
        prev.resize(b.size() + 1);
        cur.resize(b.size() + 1);
        for (std::size_t j = 0; j <= b.size(); ++j) prev[j] = j;
        for (std::size_t i = 1; i <= needle.size(); ++i) {
            cur[0] = i;
            for (std::size_t j = 1; j <= b.size(); ++j) {
                const std::size_t cost = needle[i - 1] == b[j - 1] ? 0 : 1;
                cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
            }
            std::swap(prev, cur);
        }
        return prev[b.size()];
    };
    const auto common_prefix = [&](const std::string& b) {
        std::size_t n = 0;
        while (n < needle.size() && n < b.size() && needle[n] == b[n]) ++n;
        return n;
    };
    const std::size_t threshold = std::max<std::size_t>(2, needle.size() / 3);
    const std::string* best = nullptr;
    std::size_t best_distance = threshold;
    std::size_t best_prefix = 0;
    for (const auto& candidate : candidates) {
        // The edit distance is at least the length difference, so a
        // candidate that cannot reach the best so far is skipped unmeasured.
        const std::size_t gap = candidate.size() > needle.size()
                                    ? candidate.size() - needle.size()
                                    : needle.size() - candidate.size();
        if (gap > best_distance) continue;
        const std::size_t d = distance(candidate);
        if (d > best_distance) continue;
        // Equally distant candidates are told apart by how much of the
        // needle's start they keep: a typo rarely hits the first letters,
        // so `sn` suggests `sin` rather than `ln`. A remaining tie keeps
        // the earlier candidate, so the answer depends on nothing but the
        // arguments.
        const std::size_t prefix = common_prefix(candidate);
        if (!best || d < best_distance || prefix > best_prefix) {
            best = &candidate;
            best_distance = d;
            best_prefix = prefix;
        }
    }
    return best ? *best : std::string{};
}

std::string joined(const std::vector<std::string>& names, std::string_view separator) {
    std::string out;
    for (const std::string& name : names) {
        if (!out.empty()) out += separator;
        out += name;
    }
    return out;
}

std::string trim(const std::string& text) {
    std::size_t a = 0, b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\t' || text[a] == '\r')) ++a;
    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\r')) --b;
    return text.substr(a, b - a);
}

std::size_t code_points(std::string_view text) {
    std::size_t count = 0;
    for (const char c : text) {
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++count;
    }
    return count;
}

std::string sanitize_terminal(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F) continue;  // C0 controls + DEL
        out += ch;                            // printable ASCII and UTF-8 bytes
    }
    return out;
}

std::string percent_encode(std::string_view value) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size());
    for (const char ch : value) {
        const unsigned char c = static_cast<unsigned char>(ch);
        const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                                (c >= '0' && c <= '9') || c == '-' || c == '.' ||
                                c == '_' || c == '~';
        if (unreserved) {
            out += ch;
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 0x0F];
        }
    }
    return out;
}

// -- places in a source ---------------------------------------------------------

namespace {

/// Widest excerpt a caret line is allowed to be, in code points. Chosen to
/// fit an 80-column terminal after the two-space indent.
constexpr std::size_t kMaxExcerpt = 72;

/// The horizontal ellipsis marking a side of the excerpt that was cut.
constexpr std::string_view kEllipsis = "…";

bool is_continuation(char byte) {
    return (static_cast<unsigned char>(byte) & 0xc0u) == 0x80u;
}

} // namespace

std::string source_caret(std::string_view source, std::size_t offset) {
    if (source.empty()) return {};
    offset = std::min(offset, source.size());

    // The line containing `offset`. A caret pointing just past the end of the
    // text belongs on the last line, not on a phantom empty one.
    const std::size_t begin = source.rfind('\n', offset == 0 ? 0 : offset - 1);
    const std::size_t line_begin = (begin == std::string_view::npos || offset == 0) ? 0 : begin + 1;
    const std::size_t found_end = source.find('\n', line_begin);
    const std::size_t line_end = found_end == std::string_view::npos ? source.size() : found_end;
    const std::string_view line = source.substr(line_begin, line_end - line_begin);

    // Byte offset of the start of every code point on the line, so a column
    // is an index into this table rather than a byte count.
    std::vector<std::size_t> starts;
    starts.reserve(line.size() + 1);
    for (std::size_t i = 0; i < line.size(); ++i)
        if (!is_continuation(line[i])) starts.push_back(i);
    starts.push_back(line.size());

    const std::size_t target = std::min(offset, line_end) - line_begin;
    std::size_t column = 0;
    while (column + 1 < starts.size() && starts[column + 1] <= target) ++column;

    const std::size_t points = starts.size() - 1;
    std::size_t first = 0;
    std::size_t last = points;
    if (points > kMaxExcerpt) {
        first = column > kMaxExcerpt / 2 ? column - kMaxExcerpt / 2 : 0;
        first = std::min(first, points - kMaxExcerpt);
        last = first + kMaxExcerpt;
    }

    std::string excerpt;
    std::size_t caret = column - first;
    if (first > 0) {
        excerpt += kEllipsis;
        ++caret;
    }
    excerpt.append(line.substr(starts[first], starts[last] - starts[first]));
    if (last < points) excerpt += kEllipsis;

    std::string out = "\n  ";
    out += excerpt;
    out += "\n  ";
    out.append(caret, ' ');
    out += '^';
    return out;
}

std::string did_you_mean(const std::string& needle, const std::vector<std::string>& candidates) {
    const std::string best = cworks::closest_match(needle, candidates);
    if (best.empty()) return {};
    return " — did you mean '" + best + "'?";
}

} // namespace cworks
