// ckplots cplot — number formats a caller writes, checked before use
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "number_format.hpp"

#include <cmath>
#include <string_view>

#include <cworks/app_error.hpp>
#include <cworks/format.hpp>

#include "cplot/error.hpp"
#include "cplot/ticks.hpp"

namespace cplot::detail {

namespace {

[[noreturn]] void refuse(const std::string& text, const std::string& why) {
    // The text is quoted back only as far as it is short enough to read.
    const std::string shown = text.size() <= 40 ? text : text.substr(0, 37) + "...";
    throw Error(cworks::validation_failed("number format \"" + shown + "\": " + why +
                                          " (write one conversion such as %.1f, %g or %d, "
                                          "or the word compact)"));
}

/// Digits at `at`, at most `limit`; `what` names them in the refusal.
int bounded_number(const std::string& text, std::size_t& at, int limit, const char* what) {
    int value = 0;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
        value = value * 10 + (text[at++] - '0');
        if (value > limit)
            refuse(text, std::string("the ") + what + " is above the limit of " +
                             std::to_string(limit));
    }
    return value;
}

/// The conversion that starts at `at` (just past the '%' or the ':'), read up
/// to and including its letter.
ConversionSpec read_conversion(const std::string& text, std::size_t& at) {
    ConversionSpec spec;
    for (; at < text.size(); ++at) {
        const char c = text[at];
        if (c == '-') spec.left = true;
        else if (c == '+') spec.plus = true;
        else if (c == ' ') spec.space = true;
        else if (c == '#') spec.alternate = true;
        else if (c == '0') spec.zero = true;
        else break;
    }
    const auto no_star = [&] {
        if (at < text.size() && text[at] == '*')
            refuse(text, "'*' takes a width or precision from an argument, and there is none");
    };
    no_star();
    spec.width = bounded_number(text, at, kMaxFormatWidth, "width");
    if (at < text.size() && text[at] == '.') {
        ++at;
        no_star();
        spec.precision = bounded_number(text, at, kMaxFormatPrecision, "precision");
    }
    // C's length modifiers say how an argument was passed; the value is
    // always a double here, so "%lf" means what "%f" does.
    while (at < text.size() && (text[at] == 'l' || text[at] == 'L' || text[at] == 'h')) ++at;
    if (at >= text.size()) refuse(text, "the conversion has no letter");
    const char letter = text[at++];
    switch (letter) {
    case 'f': case 'F': case 'e': case 'E': case 'g': case 'G':
        spec.conversion = letter;
        break;
    case 'd': case 'i': case 'u':
        // An integer conversion of a number that is one, or nearly: whole
        // digits, no fraction.
        spec.conversion = 'f';
        spec.precision = 0;
        spec.alternate = false;
        break;
    default: {
        const bool printable = letter > ' ' && letter < '\x7f';
        refuse(text, printable ? std::string("'") + letter + "' does not write a number"
                               : std::string("a conversion letter is missing"));
    }
    }
    return spec;
}

NumberFormat parse_printf(const std::string& text) {
    NumberFormat out;
    bool seen = false;
    for (std::size_t at = 0; at < text.size();) {
        std::string& literal = seen ? out.after : out.before;
        if (text[at] != '%') {
            literal += text[at++];
            continue;
        }
        ++at;
        if (at < text.size() && text[at] == '%') {
            literal += '%';
            ++at;
            continue;
        }
        if (seen) refuse(text, "it has more than one conversion, and there is one number");
        out.spec = read_conversion(text, at);
        seen = true;
    }
    if (!seen) refuse(text, "it has no place for the number");
    return out;
}

/// "{:.1f}" and "{}" with text around them; '%' is literal here, so a percent
/// sign needs no doubling: "{:.1f}%". A doubled brace writes one brace.
NumberFormat parse_braces(const std::string& text) {
    NumberFormat out;
    bool seen = false;
    for (std::size_t at = 0; at < text.size();) {
        std::string& literal = seen ? out.after : out.before;
        const char c = text[at];
        if ((c == '{' || c == '}') && at + 1 < text.size() && text[at + 1] == c) {
            literal += c;
            at += 2;
            continue;
        }
        if (c == '}') refuse(text, "'}' closes nothing");
        if (c != '{') {
            literal += c;
            ++at;
            continue;
        }
        if (seen) refuse(text, "it has more than one field, and there is one number");
        seen = true;
        ++at;
        if (at < text.size() && text[at] == '}') {
            out.style = NumberFormat::Style::Plain;
            ++at;
            continue;
        }
        if (at >= text.size() || text[at] != ':') refuse(text, "a field is written {} or {:.1f}");
        ++at;
        out.spec = read_conversion(text, at);
        if (at >= text.size() || text[at] != '}') refuse(text, "the field is never closed with '}'");
        ++at;
    }
    if (!seen) refuse(text, "it has no place for the number");
    return out;
}

} // namespace

NumberFormat parse_number_format(const std::string& text) {
    if (text.size() > kMaxFormatLength)
        refuse(text, "it is longer than " + std::to_string(kMaxFormatLength) + " characters");
    if (text == "compact") {
        NumberFormat out;
        out.style = NumberFormat::Style::Compact;
        return out;
    }
    // Which of the two notations it is shows at its first special character.
    const std::size_t first = text.find_first_of("%{");
    if (first != std::string::npos && text[first] == '{') return parse_braces(text);
    return parse_printf(text);
}

std::string NumberFormat::operator()(double value) const {
    std::string number;
    switch (style) {
    case Style::Compact: number = cworks::format_compact(value); break;
    case Style::Plain: number = format_value(value); break;
    case Style::Conversion:
        number = format_spec(spec, value);
        // A value that rounds to zero is written as zero, never "-0.0".
        if (std::isfinite(value) && std::signbit(value) &&
            number.find_first_of("123456789") == std::string::npos) {
            number = format_spec(spec, 0.0);
        }
        break;
    }
    return before + number + after;
}

} // namespace cplot::detail
