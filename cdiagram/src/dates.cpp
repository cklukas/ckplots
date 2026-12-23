// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "dates.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include <cworks/format.hpp>
#include <cworks/text.hpp>

namespace cdiagram::detail {

namespace {

constexpr std::array<std::string_view, 12> kMonths = {
    "January", "February", "March",     "April",   "May",      "June",
    "July",    "August",   "September", "October", "November", "December"};
constexpr std::array<std::string_view, 7> kWeekdays = {
    "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool is_blank(char c) { return c == ' ' || c == '\t'; }
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool same_letters(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](char x, char y) { return lower(x) == lower(y); });
}

std::int64_t floor_div(std::int64_t a, std::int64_t b) {
    return a / b - ((a % b != 0 && (a < 0) != (b < 0)) ? 1 : 0);
}

int days_in_month(int year, int month) {
    int day = 31;
    while (!cworks::is_valid_civil(year, month, day)) --day;
    return day;
}

bool is_leap(int year) { return days_in_month(year, 2) == 29; }

std::string quoted(std::string_view text) { return "'" + std::string(text) + "'"; }

/// `value` with at least `width` characters, filled from the left; a zero
/// `fill` character adds nothing.
std::string padded(std::int64_t value, std::size_t width, char fill) {
    std::string digits = std::to_string(value < 0 ? -value : value);
    if (fill != '\0' && digits.size() < width) digits.insert(0, width - digits.size(), fill);
    return value < 0 ? "-" + digits : digits;
}

/// Consumes text from the front; the number of characters read is what the
/// caller needs for a message.
struct Cursor {
    std::string_view text;
    std::size_t at = 0;

    bool done() const { return at >= text.size(); }
    char peek() const { return done() ? '\0' : text[at]; }
    bool take(char c) {
        if (peek() != c || done()) return false;
        ++at;
        return true;
    }
    bool take_blanks() {
        const std::size_t start = at;
        while (!done() && is_blank(text[at])) ++at;
        return at > start;
    }
    /// Between `least` and `most` digits, as many as there are.
    bool take_digits(std::size_t least, std::size_t most, std::int64_t& value) {
        std::size_t end = at;
        std::int64_t read = 0;
        while (end < text.size() && end - at < most && is_digit(text[end]))
            read = read * 10 + (text[end++] - '0');
        if (end - at < least) return false;
        at = end;
        value = read;
        return true;
    }
    /// The first of `names` (or its first `letters` letters) that comes next.
    template <std::size_t N>
    bool take_name(const std::array<std::string_view, N>& names, std::size_t letters, int& index) {
        for (std::size_t i = 0; i < N; ++i) {
            const std::string_view name = names[i].substr(0, letters);
            if (same_letters(text.substr(at, name.size()), name)) {
                at += name.size();
                index = static_cast<int>(i);
                return true;
            }
        }
        return false;
    }
    /// What is left, for a message.
    std::string rest() const { return done() ? "the end" : quoted(text.substr(at)); }
};

/// `Z`, `+02:00`, `+0200` or `-02`, in milliseconds east of UTC.
bool take_offset(Cursor& cursor, Millis& offset, std::string& range_problem) {
    if (cursor.peek() == 'Z' || cursor.peek() == 'z') {
        ++cursor.at;
        offset = 0;
        return true;
    }
    const char sign = cursor.peek();
    if (sign != '+' && sign != '-') return false;
    const std::size_t start = cursor.at++;
    std::int64_t hours = 0, minutes = 0;
    if (!cursor.take_digits(2, 2, hours)) {
        cursor.at = start;
        return false;
    }
    const bool colon = cursor.take(':');
    if (!cursor.take_digits(2, 2, minutes) && colon) {
        cursor.at = start;
        return false;
    }
    if ((hours > 23 || minutes > 59) && range_problem.empty())
        range_problem = "a UTC offset is at most 23:59";
    offset = (sign == '-' ? -1 : 1) * (hours * kHourMs + minutes * kMinuteMs);
    return true;
}

std::string plural_units(int count, std::string_view unit) {
    return std::to_string(count) + " " + std::string(unit) + (count == 1 ? "" : "s");
}

DateReading mismatch(std::string problem) {
    return {DateReading::Outcome::Mismatch, 0, std::move(problem)};
}
DateReading not_on_calendar(std::string problem) {
    return {DateReading::Outcome::NotOnCalendar, 0, std::move(problem)};
}

/// The month `year-month` has no day `day`, in words.
std::string no_such_day(int year, int month, std::int64_t day) {
    return std::string(kMonths[static_cast<std::size_t>(month - 1)]) + " " + padded(year, 4, '0') +
           " has " + plural_units(days_in_month(year, month), "day") + ", not " +
           std::to_string(day);
}

} // namespace

// -- calendar arithmetic ---------------------------------------------------------

Millis millis_of(const CivilTime& c) {
    return cworks::days_from_civil(c.year, c.month, c.day) * kDayMs + c.hour * kHourMs +
           c.minute * kMinuteMs + c.second * kSecondMs + c.milli;
}

std::int64_t day_of(Millis t) { return floor_div(t, kDayMs); }

CivilTime civil_of(Millis t) {
    CivilTime c;
    const std::int64_t day = day_of(t);
    cworks::civil_from_days(day, c.year, c.month, c.day);
    const Millis clock = t - day * kDayMs;
    c.hour = static_cast<int>(clock / kHourMs);
    c.minute = static_cast<int>(clock % kHourMs / kMinuteMs);
    c.second = static_cast<int>(clock % kMinuteMs / kSecondMs);
    c.milli = static_cast<int>(clock % kSecondMs);
    return c;
}

int weekday_of(std::int64_t day) {
    // 1970-01-01, day 0, was a Thursday.
    const std::int64_t shifted = day + 4;
    return static_cast<int>(shifted - floor_div(shifted, 7) * 7);
}

std::optional<int> weekday_named(std::string_view name) {
    for (std::size_t i = 0; i < kWeekdays.size(); ++i)
        if (same_letters(name, kWeekdays[i])) return static_cast<int>(i);
    return std::nullopt;
}

Millis add_months(Millis t, std::int64_t months) {
    CivilTime c = civil_of(t);
    const std::int64_t index = static_cast<std::int64_t>(c.year) * 12 + (c.month - 1) + months;
    const std::int64_t year = floor_div(index, 12);
    c.year = static_cast<int>(year);
    c.month = static_cast<int>(index - year * 12) + 1;
    c.day = std::min(c.day, days_in_month(c.year, c.month));
    return millis_of(c);
}

std::string readable_time(Millis t) {
    const CivilTime c = civil_of(t);
    if (c.milli != 0) return format_time(t, "%Y-%m-%d %H:%M:%S.%L");
    if (c.second != 0) return format_time(t, "%Y-%m-%d %H:%M:%S");
    if (c.hour != 0 || c.minute != 0) return format_time(t, "%Y-%m-%d %H:%M");
    return format_time(t, "%Y-%m-%d");
}

// -- durations and intervals --------------------------------------------------------

namespace {

/// A unit's length; months and years by their average over 400 years.
double unit_length(TimeUnit unit) {
    switch (unit) {
    case TimeUnit::Millisecond: return 1.0;
    case TimeUnit::Second: return static_cast<double>(kSecondMs);
    case TimeUnit::Minute: return static_cast<double>(kMinuteMs);
    case TimeUnit::Hour: return static_cast<double>(kHourMs);
    case TimeUnit::Day: return static_cast<double>(kDayMs);
    case TimeUnit::Week: return static_cast<double>(kWeekMs);
    case TimeUnit::Month: return 146097.0 / 4800.0 * static_cast<double>(kDayMs);
    case TimeUnit::Year: return 146097.0 / 400.0 * static_cast<double>(kDayMs);
    }
    return 1.0;
}

} // namespace

std::optional<Duration> read_duration(std::string_view text) {
    static constexpr std::pair<std::string_view, TimeUnit> kUnits[] = {
        {"ms", TimeUnit::Millisecond}, {"s", TimeUnit::Second}, {"m", TimeUnit::Minute},
        {"h", TimeUnit::Hour},         {"d", TimeUnit::Day},    {"w", TimeUnit::Week},
        {"M", TimeUnit::Month},        {"y", TimeUnit::Year}};
    std::size_t end = 0;
    while (end < text.size() && is_digit(text[end])) ++end;
    if (end == 0) return std::nullopt;
    if (end < text.size() && text[end] == '.') {
        const std::size_t point = end++;
        while (end < text.size() && is_digit(text[end])) ++end;
        if (end == point + 1) return std::nullopt;
    }
    Duration duration;
    if (!cworks::parse_double(text.substr(0, end), duration.count)) return std::nullopt;
    for (const auto& [name, unit] : kUnits) {
        if (text.substr(end) == name) {
            duration.unit = unit;
            return duration;
        }
    }
    return std::nullopt;
}

std::optional<Millis> add_duration(Millis t, const Duration& duration) {
    // Longer than the calendar in any unit: refused before the number is
    // turned into an integer it may not fit.
    constexpr double kWholeCalendar = static_cast<double>(kLastInstant - kFirstInstant);
    if (!(duration.count * unit_length(duration.unit) <= kWholeCalendar * 1.01))
        return std::nullopt;
    Millis end = 0;
    if (duration.unit == TimeUnit::Month || duration.unit == TimeUnit::Year) {
        const double months =
            duration.unit == TimeUnit::Year ? duration.count * 12.0 : duration.count;
        const double whole = std::floor(months);
        const Millis from = add_months(t, static_cast<std::int64_t>(whole));
        const Millis to = add_months(t, static_cast<std::int64_t>(whole) + 1);
        end = from + std::llround((months - whole) * static_cast<double>(to - from));
    } else {
        end = t + std::llround(duration.count * unit_length(duration.unit));
    }
    if (!in_calendar(end)) return std::nullopt;
    return end;
}

std::optional<TickInterval> read_tick_interval(std::string_view text) {
    static constexpr std::pair<std::string_view, TimeUnit> kUnits[] = {
        {"millisecond", TimeUnit::Millisecond}, {"second", TimeUnit::Second},
        {"minute", TimeUnit::Minute},           {"hour", TimeUnit::Hour},
        {"day", TimeUnit::Day},                 {"week", TimeUnit::Week},
        {"month", TimeUnit::Month}};
    Cursor cursor{text};
    std::int64_t count = 0;
    // Nine digits of the longest unit still fit the arithmetic; no axis needs
    // an interval of more than a billion of anything.
    if (!cursor.take_digits(1, 9, count) || count < 1) return std::nullopt;
    for (const auto& [name, unit] : kUnits)
        if (text.substr(cursor.at) == name) return TickInterval{count, unit};
    return std::nullopt;
}

double average_length(const TickInterval& interval) {
    return static_cast<double>(interval.count) * unit_length(interval.unit);
}

std::vector<Millis> ticks_between(Millis lo, Millis hi, const TickInterval& interval,
                                  int week_start, std::size_t limit) {
    std::vector<Millis> ticks;
    const std::int64_t n = std::max<std::int64_t>(1, interval.count);
    if (interval.unit == TimeUnit::Month || interval.unit == TimeUnit::Year) {
        // Months are counted from year 0, so that a divisor of 12 sits on
        // January and a number of years on its multiples.
        const bool years = interval.unit == TimeUnit::Year;
        const std::int64_t step = years ? n * 12 : n;
        const auto start_of = [](std::int64_t index) {
            const std::int64_t year = floor_div(index, 12);
            return cworks::days_from_civil(static_cast<int>(year),
                                           static_cast<int>(index - year * 12) + 1, 1) *
                   kDayMs;
        };
        const auto index_of = [](Millis t) {
            const CivilTime c = civil_of(t);
            return static_cast<std::int64_t>(c.year) * 12 + (c.month - 1);
        };
        std::int64_t index = index_of(lo);
        if (start_of(index) < lo) ++index;
        if (years || 12 % n == 0) index = -floor_div(-index, step) * step;
        for (const std::int64_t last = index_of(hi); index <= last && ticks.size() < limit;
             index += step)
            ticks.push_back(start_of(index));
        return ticks;
    }
    Millis unit = kDayMs;
    Millis origin = 0;
    switch (interval.unit) {
    case TimeUnit::Millisecond: unit = 1; break;
    case TimeUnit::Second: unit = kSecondMs; break;
    case TimeUnit::Minute: unit = kMinuteMs; break;
    case TimeUnit::Hour: unit = kHourMs; break;
    case TimeUnit::Week:
        unit = kWeekMs;
        origin = (week_start - weekday_of(0)) * kDayMs;
        break;
    default: break;
    }
    const auto ceil_to = [&](Millis step) { return origin - floor_div(origin - lo, step) * step; };
    // Whole fractions of a day line up with midnight, everything else with
    // the first whole unit.
    const Millis step = n * unit;
    const Millis first = unit < kDayMs && kDayMs % step == 0 ? ceil_to(step) : ceil_to(unit);
    for (Millis t = first; t <= hi && ticks.size() < limit; t += step) ticks.push_back(t);
    return ticks;
}

// -- reading dates ---------------------------------------------------------------------

std::optional<DateFormat::Field> DateFormat::field_named(std::string_view letters) {
    static constexpr std::pair<std::string_view, Field> kFields[] = {
        {"YYYY", Field::Year4},       {"YY", Field::Year2},
        {"Q", Field::Quarter},        {"M", Field::Month},
        {"MM", Field::Month2},        {"MMM", Field::MonthShort},
        {"MMMM", Field::MonthLong},   {"D", Field::Day},
        {"DD", Field::Day2},          {"Do", Field::DayOrdinal},
        {"DDD", Field::DayOfYear},    {"DDDD", Field::DayOfYear3},
        {"X", Field::Seconds},        {"x", Field::Milliseconds},
        {"H", Field::Hour24},         {"HH", Field::Hour24Two},
        {"h", Field::Hour12},         {"hh", Field::Hour12Two},
        {"a", Field::Meridiem},       {"A", Field::Meridiem},
        {"m", Field::Minute},         {"mm", Field::Minute2},
        {"s", Field::Second},         {"ss", Field::Second2},
        {"S", Field::Tenths},         {"SS", Field::Hundredths},
        {"SSS", Field::Thousandths},  {"Z", Field::Offset},
        {"ZZ", Field::Offset}};
    for (const auto& [name, field] : kFields)
        if (letters == name) return field;
    return std::nullopt;
}

void DateFormat::add_literal(std::string_view text) {
    if (tokens_.empty() || tokens_.back().field != Field::Literal)
        tokens_.push_back({Field::Literal, {}});
    tokens_.back().literal += text;
}

DateFormat::DateFormat(std::string_view format) : text_(cworks::trim(std::string(format))) {
    const std::string_view s = text_;
    for (std::size_t i = 0; i < s.size();) {
        if (s[i] == '[') {
            if (const std::size_t close = s.find(']', i); close != std::string_view::npos) {
                add_literal(s.substr(i + 1, close - i - 1));
                i = close + 1;
                continue;
            }
        }
        if (is_blank(s[i])) {
            while (i < s.size() && is_blank(s[i])) ++i;
            tokens_.push_back({Field::Blank, {}});
            continue;
        }
        if (!is_letter(s[i])) {
            add_literal(s.substr(i++, 1));
            continue;
        }
        // A token is a run of one letter; `Do` is the one exception.
        std::size_t end = i;
        while (end < s.size() && s[end] == s[i]) ++end;
        if (s[i] == 'D' && end == i + 1 && end < s.size() && s[end] == 'o') ++end;
        const std::string_view letters = s.substr(i, end - i);
        i = end;
        const std::optional<Field> field = field_named(letters);
        if (!field) {
            add_literal(letters);
            if (letters != "T") literal_letters_.emplace_back(letters);
            continue;
        }
        tokens_.push_back({*field, {}});
        switch (*field) {
        case Field::Year4:
        case Field::Year2:
            names_year_ = true;
            break;
        case Field::Seconds:
        case Field::Milliseconds:
            names_year_ = names_day_ = true;
            break;
        case Field::Quarter: case Field::Month: case Field::Month2:
        case Field::MonthShort: case Field::MonthLong: case Field::Day:
        case Field::Day2: case Field::DayOrdinal: case Field::DayOfYear:
        case Field::DayOfYear3:
            names_day_ = true;
            break;
        default: break;
        }
    }
    names_day_ = names_day_ || names_year_;
}

DateReading DateFormat::read(std::string_view text) const {
    Cursor cursor{text};
    std::optional<std::int64_t> year, quarter, month, day, day_of_year, hour, minute, second, milli;
    std::optional<Millis> absolute;
    std::optional<bool> afternoon;
    Millis offset = 0;
    std::string range_problem;  // the first one; a later mismatch outranks it

    const auto number = [&](std::optional<std::int64_t>& field, std::size_t least, std::size_t most,
                            std::int64_t lowest, std::int64_t highest, std::string_view name) {
        std::int64_t value = 0;
        if (!cursor.take_digits(least, most, value)) return false;
        if ((value < lowest || value > highest) && range_problem.empty())
            range_problem = std::string(name) + " " + std::to_string(value) + " is not between " +
                            std::to_string(lowest) + " and " + std::to_string(highest);
        field = value;
        return true;
    };
    const auto expected = [&](std::string_view what) {
        return mismatch("expected " + std::string(what) + " at " + cursor.rest());
    };

    for (const Token& token : tokens_) {
        switch (token.field) {
        case Field::Literal:
            if (text.substr(cursor.at, token.literal.size()) != token.literal)
                return expected(quoted(token.literal));
            cursor.at += token.literal.size();
            break;
        case Field::Blank:
            if (!cursor.take_blanks()) return expected("a space");
            break;
        case Field::Year4:
            if (!number(year, 4, 4, 1, 9999, "year")) return expected("a year of four digits");
            break;
        case Field::Year2:
            if (!number(year, 2, 2, 0, 99, "year")) return expected("a year of two digits");
            // The pivot Day.js uses: 68 is 2068, 69 is 1969.
            year = *year + (*year > 68 ? 1900 : 2000);
            break;
        case Field::Quarter:
            if (!number(quarter, 1, 1, 1, 4, "quarter")) return expected("a quarter, 1 to 4,");
            break;
        case Field::Month:
            if (!number(month, 1, 2, 1, 12, "month")) return expected("a month number");
            break;
        case Field::Month2:
            if (!number(month, 2, 2, 1, 12, "month")) return expected("a month of two digits");
            break;
        case Field::MonthShort:
        case Field::MonthLong: {
            const bool is_short = token.field == Field::MonthShort;
            int index = 0;
            if (!cursor.take_name(kMonths, is_short ? 3 : std::string_view::npos, index))
                return expected(is_short ? "a month such as 'Jan'" : "a month such as 'January'");
            month = index + 1;
            break;
        }
        case Field::Day:
            if (!number(day, 1, 2, 1, 31, "day")) return expected("a day of the month");
            break;
        case Field::Day2:
            if (!number(day, 2, 2, 1, 31, "day")) return expected("a day of two digits");
            break;
        case Field::DayOrdinal: {
            if (!number(day, 1, 2, 1, 31, "day")) return expected("a day such as '1st'");
            const std::int64_t d = *day;
            const bool teen = d >= 11 && d <= 13;
            const std::string_view suffix = teen            ? "th"
                                            : d % 10 == 1   ? "st"
                                            : d % 10 == 2   ? "nd"
                                            : d % 10 == 3   ? "rd"
                                                            : "th";
            if (!same_letters(text.substr(cursor.at, 2), suffix)) return expected(quoted(suffix));
            cursor.at += 2;
            break;
        }
        case Field::DayOfYear:
        case Field::DayOfYear3:
            if (!number(day_of_year, token.field == Field::DayOfYear ? 1 : 3, 3, 1, 366,
                        "day of the year"))
                return expected("a day of the year");
            break;
        case Field::Seconds:
        case Field::Milliseconds: {
            const bool seconds = token.field == Field::Seconds;
            const bool negative = cursor.take('-');
            if (!negative) cursor.take('+');
            std::int64_t value = 0;
            // Fifteen digits hold every millisecond of the calendar.
            if (!cursor.take_digits(1, 15, value)) return expected("a Unix timestamp");
            if (seconds) {
                std::int64_t fraction = 0;
                const std::size_t point = cursor.at;
                if (cursor.take('.')) {
                    if (!cursor.take_digits(1, 3, fraction)) return expected("a fraction");
                    for (std::size_t digits = cursor.at - point - 1; digits < 3; ++digits)
                        fraction *= 10;
                }
                value = value * kSecondMs + fraction;
            }
            absolute = negative ? -value : value;
            break;
        }
        case Field::Hour24:
        case Field::Hour24Two:
            if (!number(hour, token.field == Field::Hour24 ? 1 : 2, 2, 0, 23, "hour"))
                return expected("an hour");
            break;
        case Field::Hour12:
        case Field::Hour12Two:
            if (!number(hour, token.field == Field::Hour12 ? 1 : 2, 2, 1, 12, "hour"))
                return expected("an hour, 1 to 12,");
            break;
        case Field::Meridiem: {
            const std::string_view two = text.substr(cursor.at, 2);
            if (same_letters(two, "am")) afternoon = false;
            else if (same_letters(two, "pm")) afternoon = true;
            else return expected("AM or PM");
            cursor.at += 2;
            break;
        }
        case Field::Minute:
        case Field::Minute2:
            if (!number(minute, token.field == Field::Minute ? 1 : 2, 2, 0, 59, "minute"))
                return expected("minutes");
            break;
        case Field::Second:
        case Field::Second2:
            if (!number(second, token.field == Field::Second ? 1 : 2, 2, 0, 59, "second"))
                return expected("seconds");
            break;
        case Field::Tenths:
        case Field::Hundredths:
        case Field::Thousandths: {
            const std::size_t digits = token.field == Field::Tenths ? 1
                                       : token.field == Field::Hundredths ? 2 : 3;
            if (!number(milli, digits, digits, 0, 999, "fraction"))
                return expected("a fraction of a second");
            for (std::size_t i = digits; i < 3; ++i) *milli *= 10;
            break;
        }
        case Field::Offset:
            if (!take_offset(cursor, offset, range_problem))
                return expected("a UTC offset such as '+02:00'");
            break;
        }
    }
    if (!cursor.done()) return mismatch("nothing is expected after it at " + cursor.rest());
    if (tokens_.empty()) return mismatch("the format is empty");
    if (!range_problem.empty()) return not_on_calendar(range_problem);

    Millis time = 0;
    if (absolute) {
        if (*absolute < kFirstInstant || *absolute > kLastInstant)
            return not_on_calendar("the timestamp lies outside the years 1 to 9999");
        time = *absolute;
    } else {
        CivilTime c;
        c.year = static_cast<int>(year.value_or(2000));
        c.month = static_cast<int>(month.value_or(quarter ? (*quarter - 1) * 3 + 1 : 1));
        c.day = static_cast<int>(day.value_or(1));
        if (!cworks::is_valid_civil(c.year, c.month, c.day))
            return not_on_calendar(no_such_day(c.year, c.month, c.day));
        if (day_of_year && *day_of_year == 366 && !is_leap(c.year))
            return not_on_calendar(padded(c.year, 4, '0') + " has 365 days, not 366");
        c.hour = static_cast<int>(hour.value_or(0));
        // AM and PM say which half of the day; 12 AM is midnight.
        if (afternoon && *afternoon && c.hour < 12) c.hour += 12;
        else if (afternoon && !*afternoon && c.hour == 12) c.hour = 0;
        else if (afternoon && !*afternoon && c.hour > 12)
            return not_on_calendar("hour " + std::to_string(c.hour) + " is not AM");
        c.minute = static_cast<int>(minute.value_or(0));
        c.second = static_cast<int>(second.value_or(0));
        c.milli = static_cast<int>(milli.value_or(0));
        if (day_of_year) {
            c.month = 1;
            c.day = 1;
            time = millis_of(c) + (*day_of_year - 1) * kDayMs;
        } else {
            time = millis_of(c);
        }
        time -= offset;
        if (!in_calendar(time)) return not_on_calendar("it lies outside the years 1 to 9999");
    }
    return {DateReading::Outcome::Read, time, {}};
}

DateReading read_iso_date(std::string_view text) {
    // The same grammar as a dateFormat, one optional part after the other.
    // Which parts there are follows from the text's punctuation.
    std::string format = "YYYY-M-D";
    const std::size_t clock = text.find_first_of("T ");
    if (clock != std::string_view::npos) {
        const std::string_view rest = text.substr(clock + 1);
        format += text[clock] == 'T' ? "T" : " ";
        format += "H:mm";
        const std::size_t zone = rest.find_first_of("Zz+-");
        const std::string_view time = rest.substr(0, zone);
        if (std::count(time.begin(), time.end(), ':') >= 2) format += ":ss";
        if (const std::size_t point = time.find('.'); point != std::string_view::npos) {
            const std::size_t digits = time.size() - point - 1;
            format += digits <= 1 ? ".S" : digits == 2 ? ".SS" : ".SSS";
        }
        if (zone != std::string_view::npos) format += "Z";
    }
    return DateFormat(format).read(text);
}

// -- writing dates ---------------------------------------------------------------------

namespace {

constexpr std::string_view kDirectives = "aAbBcdefgGHIjLmMpqQsSuUVwWxXyYZ%";

struct Directive {
    std::size_t length = 0;     ///< characters of the format it takes up
    char letter = '\0';         ///< '\0' for one that is not known
    std::optional<char> fill{}; ///< the padding asked for; '\0' is none
};

/// The directive that begins with the '%' at `at`.
Directive directive_at(std::string_view format, std::size_t at) {
    Directive d;
    std::size_t i = at + 1;
    if (i < format.size() && (format[i] == '-' || format[i] == '_' || format[i] == '0')) {
        d.fill = format[i] == '-' ? '\0' : format[i] == '_' ? ' ' : '0';
        ++i;
    }
    if (i < format.size()) {
        if (kDirectives.find(format[i]) != std::string_view::npos) d.letter = format[i];
        ++i;
        // Keep a multi-byte character in one piece.
        while (i < format.size() && (static_cast<unsigned char>(format[i]) & 0xC0) == 0x80) ++i;
    }
    d.length = i - at;
    return d;
}

} // namespace

std::string format_time(Millis t, std::string_view format) {
    const CivilTime c = civil_of(t);
    const std::int64_t day = day_of(t);
    const int weekday = weekday_of(day);
    const std::int64_t day_of_year = day - cworks::days_from_civil(c.year, 1, 1);
    const int hour12 = c.hour % 12 == 0 ? 12 : c.hour % 12;
    // ISO 8601 weeks belong to the year their Thursday lies in.
    const std::int64_t thursday = day - (weekday + 6) % 7 + 3;
    int iso_year = 0, iso_month = 0, iso_day = 0;
    cworks::civil_from_days(thursday, iso_year, iso_month, iso_day);

    std::string out;
    for (std::size_t i = 0; i < format.size();) {
        if (format[i] != '%') {
            out += format[i++];
            continue;
        }
        const Directive d = directive_at(format, i);
        const auto number = [&](std::int64_t value, std::size_t width, char fill = '0') {
            out += padded(value, width, d.fill.value_or(fill));
        };
        switch (d.letter) {
        case 'a': out += kWeekdays[static_cast<std::size_t>(weekday)].substr(0, 3); break;
        case 'A': out += kWeekdays[static_cast<std::size_t>(weekday)]; break;
        case 'b': out += kMonths[static_cast<std::size_t>(c.month - 1)].substr(0, 3); break;
        case 'B': out += kMonths[static_cast<std::size_t>(c.month - 1)]; break;
        case 'c': out += format_time(t, "%a %b %e %H:%M:%S %Y"); break;
        case 'd': number(c.day, 2); break;
        case 'e': number(c.day, 2, ' '); break;
        case 'f': number(c.milli * 1000, 6); break;
        case 'g': number(iso_year % 100, 2); break;
        case 'G': number(iso_year, 4); break;
        case 'H': number(c.hour, 2); break;
        case 'I': number(hour12, 2); break;
        case 'j': number(day_of_year + 1, 3); break;
        case 'L': number(c.milli, 3); break;
        case 'm': number(c.month, 2); break;
        case 'M': number(c.minute, 2); break;
        case 'p': out += c.hour < 12 ? "AM" : "PM"; break;
        case 'q': number((c.month - 1) / 3 + 1, 1); break;
        case 'Q': number(t, 1); break;
        case 's': number(floor_div(t, kSecondMs), 1); break;
        case 'S': number(c.second, 2); break;
        case 'u': number(weekday == 0 ? 7 : weekday, 1); break;
        case 'U': number((day_of_year + 7 - weekday) / 7, 2); break;
        case 'V':
            number((thursday - cworks::days_from_civil(iso_year, 1, 1)) / 7 + 1, 2);
            break;
        case 'w': number(weekday, 1); break;
        case 'W': number((day_of_year + 7 - (weekday + 6) % 7) / 7, 2); break;
        case 'x': out += format_time(t, "%m/%d/%Y"); break;
        case 'X': out += format_time(t, "%H:%M:%S"); break;
        case 'y': number(c.year % 100, 2); break;
        case 'Y': number(c.year, 4); break;
        case 'Z': out += "+0000"; break;
        case '%': out += '%'; break;
        default: out += format.substr(i, d.length); break;
        }
        i += d.length;
    }
    return out;
}

std::vector<std::string> unknown_time_directives(std::string_view format) {
    std::vector<std::string> unknown;
    for (std::size_t i = 0; i < format.size();) {
        if (format[i] != '%') {
            ++i;
            continue;
        }
        const Directive d = directive_at(format, i);
        if (d.letter == '\0') unknown.emplace_back(format.substr(i, d.length));
        i += d.length;
    }
    return unknown;
}

} // namespace cdiagram::detail
