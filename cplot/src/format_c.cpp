// ckplots cplot — locale-independent number formatting
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "format_c.hpp"

#include <charconv>
#include <clocale>
#include <cmath>
#include <cstddef>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <string_view>
#include <system_error>

#if defined(__APPLE__)
#include <xlocale.h> // strtod_l / newlocale / uselocale on macOS
#endif

namespace cplot::detail {

namespace {

// A process-lifetime "C" locale handle, created once on first use. newlocale
// is thread-safe and the returned handle is immutable, so it is shared across
// threads without a lock. Deliberately never freed — it lives for the whole
// process (a single static handle, not a per-call allocation).
#ifdef _WIN32
::_locale_t c_locale() {
    static ::_locale_t loc = ::_create_locale(LC_ALL, "C");
    return loc;
}
#else
::locale_t c_locale() {
    static ::locale_t loc = ::newlocale(LC_ALL_MASK, "C", static_cast<::locale_t>(0));
    return loc;
}

#endif

} // namespace

namespace {

/// One conversion specification: %[flags][width][.precision][length]conv.
struct Spec {
    bool left = false, plus = false, space = false, alternate = false, zero = false;
    int width = 0;
    int precision = -1; ///< -1: not given
    char conversion = '\0';
};

/// `body` (digits, with any radix point and exponent) padded to the spec's
/// width with its sign and prefix in front: zero padding goes between the
/// prefix and the digits, space padding outside.
void pad(std::string& out, const Spec& spec, std::string_view sign, std::string_view body,
         bool zero_allowed) {
    const std::size_t length = sign.size() + body.size();
    const std::size_t fill =
        spec.width > 0 && static_cast<std::size_t>(spec.width) > length
            ? static_cast<std::size_t>(spec.width) - length
            : 0;
    if (spec.left) {
        out += sign;
        out += body;
        out.append(fill, ' ');
    } else if (spec.zero && zero_allowed) {
        out += sign;
        out.append(fill, '0');
        out += body;
    } else {
        out.append(fill, ' ');
        out += sign;
        out += body;
    }
}

/// `value` with `precision` digits in `format`, exactly rounded — the
/// standard library's shortest-exact conversion, which no C runtime's
/// rounding reaches.
std::string exact(double value, std::chars_format format, int precision) {
    std::string buffer(static_cast<std::size_t>(precision) + 400, '\0');
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value,
                                      format, precision);
    if (result.ec != std::errc{}) return {};
    buffer.resize(static_cast<std::size_t>(result.ptr - buffer.data()));
    return buffer;
}

/// Drop the zeros after a radix point (and the point itself when nothing
/// follows it), in front of an exponent if there is one.
std::string without_trailing_zeros(std::string digits) {
    const std::size_t point = digits.find('.');
    if (point == std::string::npos) return digits;
    std::size_t mantissa_end = digits.find_first_of("eE");
    if (mantissa_end == std::string::npos) mantissa_end = digits.size();
    std::size_t last = mantissa_end;
    while (last > point + 1 && digits[last - 1] == '0') --last;
    if (last == point + 1) last = point;
    return digits.substr(0, last) + digits.substr(mantissa_end);
}

void format_floating(std::string& out, const Spec& spec, double value) {
    const bool upper = spec.conversion == 'F' || spec.conversion == 'E' || spec.conversion == 'G';
    const bool negative = std::signbit(value);
    const std::string_view sign = negative ? "-" : spec.plus ? "+" : spec.space ? " " : "";
    const double magnitude = std::fabs(value);
    std::string body;
    if (std::isnan(magnitude) || std::isinf(magnitude)) {
        body = std::isnan(magnitude) ? (upper ? "NAN" : "nan") : (upper ? "INF" : "inf");
        pad(out, spec, sign, body, false);
        return;
    }
    const int precision = spec.precision < 0 ? 6 : spec.precision;
    const char conversion = static_cast<char>(std::tolower(static_cast<unsigned char>(spec.conversion)));
    if (conversion == 'f') {
        body = exact(magnitude, std::chars_format::fixed, precision);
        if (spec.alternate && precision == 0) body += '.';
    } else if (conversion == 'e') {
        body = exact(magnitude, std::chars_format::scientific, precision);
        if (spec.alternate && precision == 0) body.insert(1, ".");
    } else {
        // %g as C defines it: P significant digits; X the exponent %e would
        // print at P − 1 digits; fixed when P > X ≥ −4, else scientific;
        // trailing zeros dropped unless '#'.
        const int p = precision == 0 ? 1 : precision;
        const std::string scientific = exact(magnitude, std::chars_format::scientific, p - 1);
        const int x = std::atoi(scientific.c_str() + scientific.find('e') + 1);
        if (p > x && x >= -4) {
            body = exact(magnitude, std::chars_format::fixed, p - 1 - x);
            if (spec.alternate && body.find('.') == std::string::npos) body += '.';
        } else {
            body = scientific;
            if (spec.alternate && body.find('.') == std::string::npos) body.insert(1, ".");
        }
        if (!spec.alternate) body = without_trailing_zeros(std::move(body));
    }
    if (upper)
        for (char& c : body) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    pad(out, spec, sign, body, true);
}

template <class Unsigned>
void format_integer(std::string& out, const Spec& spec, bool negative, Unsigned magnitude) {
    int base = 10;
    if (spec.conversion == 'x' || spec.conversion == 'X') base = 16;
    if (spec.conversion == 'o') base = 8;
    char digits[72];
    const auto result = std::to_chars(digits, digits + sizeof digits, magnitude, base);
    std::string body(digits, result.ptr);
    if (spec.conversion == 'X')
        for (char& c : body) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    // A precision is the least number of digits, and a zero with precision 0
    // prints none.
    if (spec.precision >= 0) {
        if (spec.precision == 0 && magnitude == 0) body.clear();
        if (body.size() < static_cast<std::size_t>(spec.precision))
            body.insert(0, static_cast<std::size_t>(spec.precision) - body.size(), '0');
    }
    std::string prefix;
    const bool is_signed = spec.conversion == 'd' || spec.conversion == 'i';
    if (negative) prefix = "-";
    else if (is_signed && spec.plus) prefix = "+";
    else if (is_signed && spec.space) prefix = " ";
    if (spec.alternate && magnitude != 0) {
        if (spec.conversion == 'x') prefix += "0x";
        if (spec.conversion == 'X') prefix += "0X";
        if (spec.conversion == 'o' && (body.empty() || body.front() != '0')) body.insert(0, "0");
    }
    pad(out, spec, prefix, body, spec.precision < 0);
}

} // namespace

std::string format_c(const char* fmt, ...) {
    // Formatted here rather than by the C runtime: printf's rounding of a
    // halfway case differs between runtimes (1.125 to two places is 1.12 on
    // one and 1.13 on another), and its radix follows LC_NUMERIC. Every
    // floating conversion goes through std::to_chars, exactly rounded, and
    // every radix is '.'.
    std::string out;
    std::va_list ap;
    va_start(ap, fmt);
    for (const char* p = fmt; *p != '\0'; ++p) {
        if (*p != '%') {
            out += *p;
            continue;
        }
        ++p;
        if (*p == '%') {
            out += '%';
            continue;
        }
        Spec spec;
        for (;; ++p) {
            if (*p == '-') spec.left = true;
            else if (*p == '+') spec.plus = true;
            else if (*p == ' ') spec.space = true;
            else if (*p == '#') spec.alternate = true;
            else if (*p == '0') spec.zero = true;
            else break;
        }
        if (*p == '*') {
            spec.width = va_arg(ap, int);
            if (spec.width < 0) {
                spec.left = true;
                spec.width = -spec.width;
            }
            ++p;
        } else {
            while (*p >= '0' && *p <= '9') spec.width = spec.width * 10 + (*p++ - '0');
        }
        if (*p == '.') {
            ++p;
            spec.precision = 0;
            if (*p == '*') {
                spec.precision = va_arg(ap, int);
                if (spec.precision < 0) spec.precision = -1;
                ++p;
            } else {
                while (*p >= '0' && *p <= '9') spec.precision = spec.precision * 10 + (*p++ - '0');
            }
        }
        // Length modifiers: what the argument was passed as.
        int longs = 0;
        bool size = false;
        while (*p == 'l' || *p == 'h' || *p == 'z' || *p == 'j' || *p == 't') {
            if (*p == 'l') ++longs;
            if (*p == 'z' || *p == 'j' || *p == 't') size = true;
            ++p;
        }
        spec.conversion = *p;
        switch (*p) {
        case 'd':
        case 'i': {
            long long value = 0;
            if (size) value = static_cast<long long>(va_arg(ap, std::ptrdiff_t));
            else if (longs >= 2) value = va_arg(ap, long long);
            else if (longs == 1) value = va_arg(ap, long);
            else value = va_arg(ap, int);
            const unsigned long long magnitude =
                value < 0 ? 0ULL - static_cast<unsigned long long>(value)
                          : static_cast<unsigned long long>(value);
            format_integer(out, spec, value < 0, magnitude);
            break;
        }
        case 'u':
        case 'x':
        case 'X':
        case 'o': {
            unsigned long long value = 0;
            if (size) value = va_arg(ap, std::size_t);
            else if (longs >= 2) value = va_arg(ap, unsigned long long);
            else if (longs == 1) value = va_arg(ap, unsigned long);
            else value = va_arg(ap, unsigned int);
            format_integer(out, spec, false, value);
            break;
        }
        case 'f':
        case 'F':
        case 'e':
        case 'E':
        case 'g':
        case 'G':
            format_floating(out, spec, va_arg(ap, double));
            break;
        case 'c': {
            const std::string body(1, static_cast<char>(va_arg(ap, int)));
            pad(out, spec, "", body, false);
            break;
        }
        case 's': {
            const char* text = va_arg(ap, const char*);
            std::string body = text != nullptr ? text : "(null)";
            if (spec.precision >= 0 && body.size() > static_cast<std::size_t>(spec.precision))
                body.resize(static_cast<std::size_t>(spec.precision));
            pad(out, spec, "", body, false);
            break;
        }
        default:
            // Not a conversion this formatter knows: written as it stands,
            // so a mistake shows rather than consuming an argument.
            out += '%';
            if (*p == '\0') {
                va_end(ap);
                return out;
            }
            out += *p;
            break;
        }
    }
    va_end(ap);
    return out;
}

double strtod_c(const char* str, char** end) {
#ifdef _WIN32
    const ::_locale_t c = c_locale();
    if (!c) return std::strtod(str, end); // _create_locale failed: ambient fallback
    return ::_strtod_l(str, end, c);
#else
    const ::locale_t c = c_locale();
    if (!c) return std::strtod(str, end); // newlocale failed: ambient fallback
    return ::strtod_l(str, end, c);
#endif
}

} // namespace cplot::detail
