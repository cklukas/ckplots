// ckplots cplot — calendar time for date axes, without the C library (internal)
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// gmtime, timegm and strftime differ between C runtimes: one refuses every
// instant before 1970, another pads "%Y" differently, and the day names
// follow the process locale. A chart must come out the same everywhere, so
// the calendar arithmetic (proleptic Gregorian, UTC) and the formatting are
// done here.
#pragma once

#include <cstdint>
#include <string>

namespace cplot::detail {

/// The instants a date axis can show: the start of year -9999 to the end of
/// year 9999, as Unix timestamps in seconds.
inline constexpr double kMinTimestamp = -377705116800.0;
inline constexpr double kMaxTimestamp = 253402300799.0;

/// One instant as calendar fields, UTC.
struct CivilTime {
    int year = 1970;
    int month = 1;       ///< 1..12
    int day = 1;         ///< 1..31
    int hour = 0;
    int minute = 0;
    int second = 0;
    double fraction = 0; ///< of the second, in [0, 1)
    int weekday = 4;     ///< 0 = Sunday .. 6 = Saturday
    int day_of_year = 0; ///< 0 = January 1
    std::int64_t seconds = 0; ///< the instant's whole seconds since 1970
};

/// Throws cplot::Error for an instant outside the range above, saying which
/// unit an axis expects: the usual cause is milliseconds.
CivilTime civil_time(double timestamp);

/// Midnight UTC of a civil date as a Unix timestamp. `month` may lie outside
/// 1..12 and carries into the year.
double civil_midnight(int year, int month, int day);

/// The fields written with a strftime format: every conversion of C's
/// strftime in the "C" locale (English names), plus the widespread "%-d" (no
/// padding) and "%_d" (space padding). Throws cplot::Error for a conversion
/// that does not exist.
std::string format_civil(const CivilTime& time, const std::string& format);

} // namespace cplot::detail
