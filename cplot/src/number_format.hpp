// ckplots cplot — number formats a caller writes, checked before use (internal)
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A tick or value format is text from outside: a program's constant, a chart
// file's setting, a form field. It is parsed once into a fixed structure and
// only that structure reaches the formatter, so no text can name a conversion
// that reads an argument that is not there, or ask for a gigabyte of padding.
#pragma once

#include <string>

namespace cplot::detail {

/// The largest field width and precision a format may ask for. A double holds
/// 17 significant digits; more room than this only makes a label wider than
/// any chart.
inline constexpr int kMaxFormatWidth = 64;
inline constexpr int kMaxFormatPrecision = 32;
/// The longest format text accepted, literal text included.
inline constexpr std::size_t kMaxFormatLength = 256;

/// One printf-style conversion: %[flags][width][.precision]conversion.
struct ConversionSpec {
    bool left = false, plus = false, space = false, alternate = false, zero = false;
    int width = 0;
    int precision = -1; ///< -1: not given
    char conversion = '\0';
};

/// `value` written with `spec`; the conversion is one of f F e E g G. Exactly
/// rounded, '.' as radix whatever the process locale (see format_c.hpp).
std::string format_spec(const ConversionSpec& spec, double value);

/// A checked number format: literal text around exactly one number.
struct NumberFormat {
    enum class Style {
        Conversion, ///< `spec` writes the number
        Compact,    ///< 1200 as "1.2k" (cworks::format_compact)
        Plain,      ///< the library's own value label (format_value)
    };
    Style style = Style::Conversion;
    std::string before;
    std::string after;
    ConversionSpec spec;

    std::string operator()(double value) const;
};

/// Read a number format. Accepted are the word `compact`, printf formats with
/// one floating or integer conversion ("%.1f", "$%.2f", "%d", "%.0f%%"), and
/// the brace form of the same ("{:.1f}", "{:.1f} km", "{}"). Throws
/// cplot::Error naming the offending part otherwise.
NumberFormat parse_number_format(const std::string& text);

} // namespace cplot::detail
