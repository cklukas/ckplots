// ckplots cplot — calendar time for date axes, without the C library
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "calendar_time.hpp"

#include <array>
#include <cmath>
#include <cstdlib>

#include <cworks/app_error.hpp>
#include <cworks/format.hpp>

#include "cplot/error.hpp"
#include "number_format.hpp"

namespace cplot::detail {

namespace {

constexpr std::array<const char*, 7> kDays = {"Sunday",   "Monday", "Tuesday", "Wednesday",
                                              "Thursday", "Friday", "Saturday"};
constexpr std::array<const char*, 12> kMonths = {
    "January", "February", "March",     "April",   "May",      "June",
    "July",    "August",   "September", "October", "November", "December"};

[[noreturn]] void refuse(const std::string& format, const std::string& why) {
    const std::string shown = format.size() <= 40 ? format : format.substr(0, 37) + "...";
    throw Error(cworks::validation_failed("date format \"" + shown + "\": " + why));
}

/// `value` in at least `width` digits, padded with `fill` ('\0': none).
std::string padded(std::int64_t value, int width, char fill) {
    std::string digits = cworks::format_int(value < 0 ? -value : value);
    if (fill != '\0' && digits.size() < static_cast<std::size_t>(width))
        digits.insert(0, static_cast<std::size_t>(width) - digits.size(), fill);
    return value < 0 ? "-" + digits : digits;
}

/// ISO 8601 week number and the year that week belongs to.
struct IsoWeek {
    int year = 0;
    int week = 0;
};

int days_in_year(int year) {
    return cworks::is_valid_civil(year, 2, 29) ? 366 : 365;
}

IsoWeek iso_week(const CivilTime& t) {
    const int monday_based = (t.weekday + 6) % 7;
    // The week holding this date's Thursday names the year.
    const int thursday = t.day_of_year - monday_based + 3;
    if (thursday < 0) return {t.year - 1, (thursday + days_in_year(t.year - 1)) / 7 + 1};
    if (thursday >= days_in_year(t.year)) return {t.year + 1, 1};
    return {t.year, thursday / 7 + 1};
}

void append(std::string& out, const CivilTime& t, const std::string& format);

void append_conversion(std::string& out, const CivilTime& t, const std::string& format,
                       char conversion, char pad) {
    // `pad` is the flag as written: '-' none, '_' spaces, '0' zeros, or '\0'
    // for the conversion's own padding.
    const auto number = [&](std::int64_t value, int width, char own) {
        out += padded(value, width, pad == '-' ? '\0' : pad == '_' ? ' ' : pad == '0' ? '0' : own);
    };
    const auto weekday = static_cast<std::size_t>(t.weekday);
    const auto month = static_cast<std::size_t>(t.month - 1);
    const int hour12 = t.hour % 12 == 0 ? 12 : t.hour % 12;
    const int century = (t.year < 0 ? t.year - 99 : t.year) / 100;
    switch (conversion) {
    case '%': out += '%'; break;
    case 'n': out += '\n'; break;
    case 't': out += '\t'; break;
    case 'Y': number(t.year, 4, '0'); break;
    case 'C': number(century, 2, '0'); break;
    case 'y': number(t.year - century * 100, 2, '0'); break;
    case 'G': number(iso_week(t).year, 4, '0'); break;
    case 'g': {
        const int year = iso_week(t).year;
        number(((year % 100) + 100) % 100, 2, '0');
        break;
    }
    case 'V': number(iso_week(t).week, 2, '0'); break;
    case 'U': number((t.day_of_year + 7 - t.weekday) / 7, 2, '0'); break;
    case 'W': number((t.day_of_year + 7 - (t.weekday + 6) % 7) / 7, 2, '0'); break;
    case 'm': number(t.month, 2, '0'); break;
    case 'd': number(t.day, 2, '0'); break;
    case 'e': number(t.day, 2, ' '); break;
    case 'j': number(t.day_of_year + 1, 3, '0'); break;
    case 'H': number(t.hour, 2, '0'); break;
    case 'I': number(hour12, 2, '0'); break;
    case 'k': number(t.hour, 2, ' '); break;
    case 'l': number(hour12, 2, ' '); break;
    case 'M': number(t.minute, 2, '0'); break;
    case 'S': number(t.second, 2, '0'); break;
    case 's': number(t.seconds, 1, '\0'); break;
    case 'u': number(t.weekday == 0 ? 7 : t.weekday, 1, '\0'); break;
    case 'w': number(t.weekday, 1, '\0'); break;
    case 'p': out += t.hour < 12 ? "AM" : "PM"; break;
    case 'P': out += t.hour < 12 ? "am" : "pm"; break;
    case 'a': out += std::string(kDays[weekday]).substr(0, 3); break;
    case 'A': out += kDays[weekday]; break;
    case 'b':
    case 'h': out += std::string(kMonths[month]).substr(0, 3); break;
    case 'B': out += kMonths[month]; break;
    case 'z': out += "+0000"; break;
    case 'Z': out += "UTC"; break;
    case 'F': append(out, t, "%Y-%m-%d"); break;
    case 'T':
    case 'X': append(out, t, "%H:%M:%S"); break;
    case 'R': append(out, t, "%H:%M"); break;
    case 'r': append(out, t, "%I:%M:%S %p"); break;
    case 'D':
    case 'x': append(out, t, "%m/%d/%y"); break;
    case 'c': append(out, t, "%a %b %e %H:%M:%S %Y"); break;
    default:
        refuse(format, conversion > ' ' && conversion < '\x7f'
                           ? std::string("'%") + conversion + "' is not a date conversion"
                           : std::string("a '%' has no conversion letter; write %% for a percent "
                                         "sign"));
    }
}

void append(std::string& out, const CivilTime& t, const std::string& format) {
    for (std::size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%') {
            out += format[i];
            continue;
        }
        ++i;
        char pad = '\0';
        if (i < format.size() && (format[i] == '-' || format[i] == '_' || format[i] == '0'))
            pad = format[i++];
        // C's alternative forms (%Ey, %Od) are the plain ones in the C locale.
        if (i < format.size() && (format[i] == 'E' || format[i] == 'O')) ++i;
        append_conversion(out, t, format, i < format.size() ? format[i] : '\0', pad);
    }
}

} // namespace

CivilTime civil_time(double timestamp) {
    if (!(timestamp >= kMinTimestamp && timestamp < kMaxTimestamp + 1.0))
        throw Error(cworks::validation_failed(
            "a date axis reads values as seconds since 1970-01-01 UTC and shows the years -9999 "
            "to 9999; " + cworks::format_double(timestamp) +
            " lies outside (divide milliseconds by 1000)"));
    CivilTime t;
    const double whole = std::floor(timestamp);
    t.fraction = timestamp - whole;
    t.seconds = static_cast<std::int64_t>(whole); // in range by the check above
    std::int64_t days = t.seconds / 86400;
    std::int64_t rest = t.seconds % 86400;
    if (rest < 0) {
        rest += 86400;
        --days;
    }
    cworks::civil_from_days(days, t.year, t.month, t.day);
    t.hour = static_cast<int>(rest / 3600);
    t.minute = static_cast<int>(rest % 3600 / 60);
    t.second = static_cast<int>(rest % 60);
    // 1970-01-01 was a Thursday.
    t.weekday = static_cast<int>(((days + 4) % 7 + 7) % 7);
    t.day_of_year = static_cast<int>(days - cworks::days_from_civil(t.year, 1, 1));
    return t;
}

double civil_midnight(int year, int month, int day) {
    const int zero_based = month - 1;
    const int carry = zero_based >= 0 ? zero_based / 12 : -((11 - zero_based) / 12);
    return static_cast<double>(
               cworks::days_from_civil(year + carry, zero_based - carry * 12 + 1, day)) *
           86400.0;
}

std::string format_civil(const CivilTime& time, const std::string& format) {
    if (format.size() > kMaxFormatLength)
        refuse(format, "it is longer than " + std::to_string(kMaxFormatLength) + " characters");
    std::string out;
    append(out, time, format);
    return out;
}

} // namespace cplot::detail
