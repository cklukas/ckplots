// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: calendar time for diagrams that carry dates. Instants are
// milliseconds since 1970-01-01T00:00 on the proleptic Gregorian calendar,
// every day is 24 hours long, and there is no time zone, locale or clock:
// the same source gives the same instants on every machine and on every day.
//
// The vocabularies are the ones Mermaid documents: Day.js tokens for reading
// dates (`YYYY-MM-DD`), d3 time directives for writing them (`%Y-%m-%d`),
// `1.5d` for a duration and `2week` for a tick interval.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cdiagram::detail {

/// Milliseconds since 1970-01-01T00:00; negative before it.
using Millis = std::int64_t;

inline constexpr Millis kSecondMs = 1000;
inline constexpr Millis kMinuteMs = 60 * kSecondMs;
inline constexpr Millis kHourMs = 60 * kMinuteMs;
inline constexpr Millis kDayMs = 24 * kHourMs;
inline constexpr Millis kWeekMs = 7 * kDayMs;

/// The first and last instant this module handles: 0001-01-01T00:00:00.000
/// and 9999-12-31T23:59:59.999, the years four digits can write.
inline constexpr Millis kFirstInstant = -719162 * kDayMs;
inline constexpr Millis kLastInstant = 2932897 * kDayMs - 1;

constexpr bool in_calendar(Millis t) { return t >= kFirstInstant && t <= kLastInstant; }

/// An instant taken apart into its calendar and clock fields.
struct CivilTime {
    int year = 1970;
    int month = 1;  ///< 1 to 12
    int day = 1;    ///< 1 to 31
    int hour = 0;
    int minute = 0;
    int second = 0;
    int milli = 0;
};

Millis millis_of(const CivilTime& civil);
CivilTime civil_of(Millis t);

/// The day an instant lies in, in days since 1970-01-01 (rounded down, also
/// before 1970).
std::int64_t day_of(Millis t);

/// The weekday of a day number: 0 is Sunday, 6 is Saturday.
int weekday_of(std::int64_t day);

/// The weekday (0 is Sunday) an English name such as `monday` names, any case.
std::optional<int> weekday_named(std::string_view name);

/// `t` moved by whole calendar months. A day the target month does not have
/// becomes its last day: 31 January and one month is 28 or 29 February.
Millis add_months(Millis t, std::int64_t months);

/// An instant as people read it in a message: `2026-01-31`, with the time of
/// day only when it is not midnight.
std::string readable_time(Millis t);

// -- durations and intervals --------------------------------------------------

enum class TimeUnit { Millisecond, Second, Minute, Hour, Day, Week, Month, Year };

/// A length of time as it was written: `1.5d` is 1.5 days. Months and years
/// have no fixed length, so the unit is kept until there is a start date.
struct Duration {
    double count = 0.0;
    TimeUnit unit = TimeUnit::Day;
};

/// Read `<number><unit>` with the units `ms`, `s`, `m` (minutes), `h`, `d`,
/// `w`, `M` (months) and `y`; decimals are allowed, a sign is not.
std::optional<Duration> read_duration(std::string_view text);

/// `t` plus a duration. Months and years follow the calendar; the fraction of
/// a month is that fraction of the month it falls in. Nothing when the result
/// leaves the calendar.
std::optional<Millis> add_duration(Millis t, const Duration& duration);

/// The distance between two axis ticks.
struct TickInterval {
    std::int64_t count = 1;
    TimeUnit unit = TimeUnit::Day;
};

/// Read Mermaid's `tickInterval`: a positive whole number and one of
/// `millisecond`, `second`, `minute`, `hour`, `day`, `week` and `month`.
std::optional<TickInterval> read_tick_interval(std::string_view text);

/// The length of an interval, exact below a month and an average from there on.
double average_length(const TickInterval& interval);

/// Every tick of `interval` in [lo, hi], in order.
///
/// An interval that divides the next larger unit evenly sits on it: 6 hours
/// count from midnight, 3 months from January, 10 years from year 0. Weeks
/// begin on `week_start` (0 is Sunday). Any other interval counts from the
/// first whole unit at or after `lo`, which keeps the distances equal.
/// Stops after `limit` ticks.
std::vector<Millis> ticks_between(Millis lo, Millis hi, const TickInterval& interval,
                                  int week_start, std::size_t limit);

// -- reading dates --------------------------------------------------------------

/// What came of reading a date.
struct DateReading {
    enum class Outcome {
        Read,        ///< `time` is the instant
        Mismatch,    ///< the text is not written in this format
        NotOnCalendar ///< it is, but names no date: 31 February, 25:00
    };
    Outcome outcome = Outcome::Mismatch;
    Millis time = 0;
    std::string problem;  ///< for the last two: what is wrong, for a message

    bool ok() const { return outcome == Outcome::Read; }
};

/// A `dateFormat`: Day.js tokens with literal text between them.
///
/// Reading is strict. The whole text has to match, numbers have the digits
/// their token asks for (`MM` two, `M` one or two), and the result has to
/// exist on the calendar. Fields the format leaves out are the beginning of
/// what it does name; without a year that is the year 2000, a leap year, so
/// that `MM-DD` can name 29 February.
class DateFormat {
public:
    explicit DateFormat(std::string_view format);

    const std::string& text() const { return text_; }
    DateReading read(std::string_view text) const;

    /// Whether the format names a day at all (`HH:mm` does not), and whether
    /// it names the year. What it does not name was filled in and must not be
    /// shown as if the author had written it.
    bool names_day() const { return names_day_; }
    bool names_year() const { return names_year_; }

    /// Runs of letters that are no token and therefore stand for themselves
    /// (`yyyy`). Text in [brackets] and the `T` of ISO 8601 are meant that
    /// way and are not listed.
    const std::vector<std::string>& literal_letters() const { return literal_letters_; }

private:
    enum class Field {
        Literal, Blank, Year4, Year2, Quarter, Month, Month2, MonthShort, MonthLong,
        Day, Day2, DayOrdinal, DayOfYear, DayOfYear3, Seconds, Milliseconds, Hour24, Hour24Two,
        Hour12, Hour12Two, Meridiem, Minute, Minute2, Second, Second2, Tenths, Hundredths,
        Thousandths, Offset
    };
    struct Token {
        Field field = Field::Literal;
        std::string literal;
    };
    static std::optional<Field> field_named(std::string_view letters);
    void add_literal(std::string_view text);

    std::string text_;
    std::vector<Token> tokens_;
    std::vector<std::string> literal_letters_;
    bool names_day_ = false;
    bool names_year_ = false;
};

/// Read an ISO 8601 date whatever the document's own format is: `2026-1-31`,
/// `2026-01-31 14:30`, `2026-01-31T14:30:15.250Z`.
DateReading read_iso_date(std::string_view text);

// -- writing dates --------------------------------------------------------------

/// `t` written with d3 time directives (`%Y-%m-%d`), in English. A `-`, `_` or
/// `0` after the percent sign drops the padding or sets it to spaces or
/// zeros. An unknown directive is written as it stands.
std::string format_time(Millis t, std::string_view format);

/// The directives in `format` that format_time() does not know, as written.
std::vector<std::string> unknown_time_directives(std::string_view format);

} // namespace cdiagram::detail
