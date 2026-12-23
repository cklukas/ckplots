// ckplots cdiagram — calendar time: reading, writing and counting dates
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Every expected value here was worked out by hand or read off a calendar,
// not produced by the code under test.
#include <string>
#include <vector>

#include <cworks/format.hpp>
#include <cworks/microtest.hpp>

#include "dates.hpp"

using namespace cdiagram::detail;

namespace {

/// The instant of a civil date and time, by the library's day count.
Millis at(int year, int month, int day, int hour = 0, int minute = 0, int second = 0,
          int milli = 0) {
    return cworks::days_from_civil(year, month, day) * kDayMs + hour * kHourMs +
           minute * kMinuteMs + second * kSecondMs + milli;
}

void check_reads(const char* format, const char* text, Millis expected) {
    const DateReading date = DateFormat(format).read(text);
    if (!date.ok() || date.time != expected)
        microtest::report_failure(__FILE__, __LINE__, std::string(format) + " reads " + text,
                                  date.ok() ? readable_time(date.time) : date.problem);
    CHECK(date.ok());
}

void check_refuses(const char* format, const char* text, DateReading::Outcome outcome,
                   const std::string& needle) {
    const DateReading date = DateFormat(format).read(text);
    if (date.outcome != outcome || date.problem.find(needle) == std::string::npos)
        microtest::report_failure(__FILE__, __LINE__, std::string(format) + " refuses " + text,
                                  date.ok() ? readable_time(date.time) : date.problem);
    CHECK(!date.ok());
}

std::vector<std::string> ticks(Millis lo, Millis hi, TickInterval interval, int week_start = 0) {
    std::vector<std::string> out;
    for (const Millis t : ticks_between(lo, hi, interval, week_start, 100))
        out.push_back(readable_time(t));
    return out;
}

using Texts = std::vector<std::string>;

} // namespace

TEST_CASE("dates: the calendar's limits are the years 1 and 9999") {
    CHECK_EQ(kFirstInstant, at(1, 1, 1));
    CHECK_EQ(kLastInstant, at(9999, 12, 31, 23, 59, 59, 999));
    CHECK_EQ(at(1970, 1, 1), Millis{0});
    // 2000-03-01 is 11017 days after 1970-01-01: 30 years, 7 leap days
    // (1972 to 1996), then 31 + 29 days.
    CHECK_EQ(at(2000, 3, 1), Millis{(30 * 365 + 7 + 31 + 29) * kDayMs});
}

TEST_CASE("dates: an instant taken apart and put together again") {
    for (const Millis t : {kFirstInstant, Millis{-1}, Millis{0}, at(1969, 12, 31, 23, 59, 59, 999),
                           at(1900, 2, 28, 12), at(2024, 2, 29, 6, 7, 8, 9), kLastInstant})
        CHECK_EQ(millis_of(civil_of(t)), t);
    const CivilTime before = civil_of(-1);
    CHECK_EQ(before.year, 1969);
    CHECK_EQ(before.month, 12);
    CHECK_EQ(before.day, 31);
    CHECK_EQ(before.hour, 23);
    CHECK_EQ(before.milli, 999);
}

TEST_CASE("dates: days of the week") {
    CHECK_EQ(weekday_of(0), 4);                           // 1 January 1970, a Thursday
    CHECK_EQ(weekday_of(day_of(at(2026, 12, 25))), 5);    // a Friday
    CHECK_EQ(weekday_of(day_of(at(2000, 2, 29))), 2);     // a Tuesday
    CHECK_EQ(weekday_of(day_of(at(1969, 7, 20))), 0);     // a Sunday
    CHECK_EQ(weekday_of(day_of(at(1900, 1, 1))), 1);      // a Monday
    CHECK_EQ(weekday_named("Monday").value_or(-1), 1);
    CHECK_EQ(weekday_named("SUNDAY").value_or(-1), 0);
    CHECK(!weekday_named("mon"));
}

TEST_CASE("dates: months are added on the calendar") {
    CHECK_EQ(add_months(at(2026, 1, 31), 1), at(2026, 2, 28));
    CHECK_EQ(add_months(at(2024, 1, 31), 1), at(2024, 2, 29));
    CHECK_EQ(add_months(at(2026, 11, 15, 8), 3), at(2027, 2, 15, 8));
    CHECK_EQ(add_months(at(2026, 3, 31), -1), at(2026, 2, 28));
    CHECK_EQ(add_months(at(2024, 2, 29), 12), at(2025, 2, 28));
}

TEST_CASE("dates: every documented token") {
    check_reads("YYYY-MM-DD", "2014-01-06", at(2014, 1, 6));
    check_reads("YY-MM-DD", "14-01-06", at(2014, 1, 6));
    check_reads("YY", "68", at(2068, 1, 1));
    check_reads("YY", "69", at(1969, 1, 1));
    check_reads("YYYY Q", "2014 3", at(2014, 7, 1));
    check_reads("YYYY-[Q]Q", "2014-Q4", at(2014, 10, 1));
    check_reads("D.M.YYYY", "6.1.2014", at(2014, 1, 6));
    check_reads("D.M.YYYY", "31.12.2014", at(2014, 12, 31));
    check_reads("D MMM YYYY", "6 Sep 2014", at(2014, 9, 6));
    check_reads("MMMM D YYYY", "September 6 2014", at(2014, 9, 6));
    check_reads("MMM Do YYYY", "Mar 1st 2014", at(2014, 3, 1));
    check_reads("MMM Do YYYY", "Mar 22nd 2014", at(2014, 3, 22));
    check_reads("MMM Do YYYY", "Mar 13th 2014", at(2014, 3, 13));
    check_reads("YYYY DDD", "2024 60", at(2024, 2, 29));
    check_reads("YYYY-DDDD", "2023-060", at(2023, 3, 1));
    check_reads("X", "1410715640.579", Millis{1410715640579});
    check_reads("X", "-86400", at(1969, 12, 31));
    check_reads("X", "71", Millis{71000});
    check_reads("x", "1410715640579", Millis{1410715640579});
    check_reads("YYYY-MM-DD HH:mm", "2026-01-01 08:05", at(2026, 1, 1, 8, 5));
    check_reads("YYYY-MM-DD H:m:s", "2026-01-01 8:5:9", at(2026, 1, 1, 8, 5, 9));
    check_reads("YYYY-MM-DDTHH:mm:ss.SSSZ", "2026-01-01T08:05:09.007Z", at(2026, 1, 1, 8, 5, 9, 7));
    check_reads("YYYY-MM-DD hh:mm A", "2026-01-01 12:30 AM", at(2026, 1, 1, 0, 30));
    check_reads("YYYY-MM-DD hh:mm A", "2026-01-01 12:30 PM", at(2026, 1, 1, 12, 30));
    check_reads("YYYY-MM-DD h:mm a", "2026-01-01 3:30 pm", at(2026, 1, 1, 15, 30));
    check_reads("ss.S", "07.4", at(2000, 1, 1, 0, 0, 7, 400));
    check_reads("ss.SS", "07.42", at(2000, 1, 1, 0, 0, 7, 420));
    check_reads("ss.SSS", "07.042", at(2000, 1, 1, 0, 0, 7, 42));
    // An offset is taken off: 12:00 two hours east of Greenwich is 10:00 UTC.
    check_reads("YYYY-MM-DD HH:mm Z", "2026-07-01 12:00 +02:00", at(2026, 7, 1, 10));
    check_reads("YYYY-MM-DD HH:mm ZZ", "2026-07-01 12:00 -0330", at(2026, 7, 1, 15, 30));
    check_reads("YYYYMMDD", "20260131", at(2026, 1, 31));
}

TEST_CASE("dates: what a format leaves out") {
    check_reads("HH:mm", "17:49", at(2000, 1, 1, 17, 49));
    check_reads("MM-DD", "02-29", at(2000, 2, 29));
    check_reads("YYYY", "1906", at(1906, 1, 1));
    CHECK(!DateFormat("HH:mm").names_day());
    CHECK(!DateFormat("MM-DD").names_year());
    CHECK(DateFormat("MM-DD").names_day());
    CHECK(DateFormat("X").names_year());
}

TEST_CASE("dates: a format matches the whole text or not at all") {
    using enum DateReading::Outcome;
    check_refuses("YYYY-MM-DD", "2026/01/15", Mismatch, "expected '-' at '/01/15'");
    check_refuses("YYYY-MM-DD", "2026-1-5", Mismatch, "two digits at '1-5'");
    check_refuses("YYYY-MM-DD", "2026-01-15 10:00", Mismatch, "nothing is expected after it");
    check_refuses("YYYY-MM-DD", "2026-01", Mismatch, "expected '-' at the end");
    check_refuses("YYYY-MM-DD", "12026-01-01", Mismatch, "expected '-'");
    check_refuses("YYYY-MM-DD", "", Mismatch, "at the end");
    check_refuses("yyyy-mm-dd", "2026-01-01", Mismatch, "expected 'yyyy-'");
    check_refuses("MMM Do", "Mar 2th", Mismatch, "expected 'nd'");
    CHECK_EQ(DateFormat("yyyy-MM-dd[T]").literal_letters(), (Texts{"yyyy", "dd"}));
    CHECK(DateFormat("YYYY-MM-DDTHH:mm:ssZ").literal_letters().empty());
}

TEST_CASE("dates: a date that is on no calendar is named as such") {
    using enum DateReading::Outcome;
    check_refuses("YYYY-MM-DD", "2026-02-31", NotOnCalendar, "February 2026 has 28 days, not 31");
    check_refuses("YYYY-MM-DD", "2026-13-01", NotOnCalendar, "month 13 is not between 1 and 12");
    check_refuses("YYYY-MM-DD", "0000-01-01", NotOnCalendar, "year 0 is not between 1 and 9999");
    check_refuses("YYYY-MM-DD", "1900-02-29", NotOnCalendar, "February 1900 has 28 days");
    check_refuses("HH:mm", "25:00", NotOnCalendar, "hour 25");
    check_refuses("h:mm a", "13:00 pm", NotOnCalendar, "hour 13 is not between 1 and 12");
    check_refuses("YYYY DDD", "2025 366", NotOnCalendar, "365 days");
    check_refuses("x", "999999999999999", NotOnCalendar, "outside the years");
}

TEST_CASE("dates: ISO 8601 in its usual spellings") {
    CHECK_EQ(read_iso_date("2026-1-5").time, at(2026, 1, 5));
    CHECK_EQ(read_iso_date("2026-01-05 14:30").time, at(2026, 1, 5, 14, 30));
    CHECK_EQ(read_iso_date("2026-01-05T14:30:15").time, at(2026, 1, 5, 14, 30, 15));
    CHECK_EQ(read_iso_date("2026-01-05T14:30:15.25+01:00").time, at(2026, 1, 5, 13, 30, 15, 250));
    CHECK_EQ(read_iso_date("2026-01-05T14:30Z").time, at(2026, 1, 5, 14, 30));
    CHECK(!read_iso_date("05.01.2026").ok());
    CHECK(!read_iso_date("tomorrow").ok());
}

TEST_CASE("dates: durations") {
    const auto after = [](const char* text, Millis from) {
        const std::optional<Duration> duration = read_duration(text);
        return duration ? add_duration(from, *duration).value_or(-1) : Millis{-2};
    };
    const Millis start = at(2026, 1, 31);
    CHECK_EQ(after("250ms", start), start + 250);
    CHECK_EQ(after("90s", start), start + 90'000);
    CHECK_EQ(after("90m", start), at(2026, 1, 31, 1, 30));
    CHECK_EQ(after("20h", start), at(2026, 1, 31, 20));
    CHECK_EQ(after("1.5d", start), at(2026, 2, 1, 12));
    CHECK_EQ(after("2w", start), at(2026, 2, 14));
    CHECK_EQ(after("1M", start), at(2026, 2, 28));
    CHECK_EQ(after("1y", at(2024, 2, 29)), at(2025, 2, 28));
    CHECK_EQ(after("1.5y", at(2026, 1, 1)), at(2027, 7, 1));
    // February 2026 has 28 days, so half of it is 14.
    CHECK_EQ(after("1.5M", at(2026, 1, 1)), at(2026, 2, 15));
    CHECK_EQ(after("0d", start), start);
    CHECK_EQ(after("9000y", start), Millis{-1});
    CHECK_EQ(after("99999999999999999999999d", start), Millis{-1});
    for (const char* text : {"", "d", "3", "3dX", "3 d", "-4d", "1.d", ".5d", "3D", "1e3d", "3min"})
        CHECK(!read_duration(text));
}

TEST_CASE("dates: tick intervals") {
    CHECK_EQ(read_tick_interval("2week")->count, 2);
    CHECK(read_tick_interval("2week")->unit == TimeUnit::Week);
    CHECK(read_tick_interval("1millisecond").has_value());
    for (const char* text : {"", "week", "0day", "1decade", "1year", "1 day", "-1day", "1days",
                             "1234567890day"})
        CHECK(!read_tick_interval(text));

    CHECK_EQ(ticks(at(2026, 1, 1, 6), at(2026, 1, 4), {1, TimeUnit::Day}),
             (Texts{"2026-01-02", "2026-01-03", "2026-01-04"}));
    // 1 January 2026 is a Thursday.
    CHECK_EQ(ticks(at(2026, 1, 1), at(2026, 1, 20), {1, TimeUnit::Week}, 1),
             (Texts{"2026-01-05", "2026-01-12", "2026-01-19"}));
    CHECK_EQ(ticks(at(2026, 1, 1), at(2026, 1, 20), {1, TimeUnit::Week}, 0),
             (Texts{"2026-01-04", "2026-01-11", "2026-01-18"}));
    CHECK_EQ(ticks(at(2026, 1, 5), at(2026, 2, 10), {2, TimeUnit::Week}, 1),
             (Texts{"2026-01-05", "2026-01-19", "2026-02-02"}));
    CHECK_EQ(ticks(at(2026, 1, 15), at(2026, 12, 1), {3, TimeUnit::Month}),
             (Texts{"2026-04-01", "2026-07-01", "2026-10-01"}));
    CHECK_EQ(ticks(at(2026, 2, 1), at(2027, 3, 1), {5, TimeUnit::Month}),
             (Texts{"2026-02-01", "2026-07-01", "2026-12-01"}));
    CHECK_EQ(ticks(at(1895, 6, 1), at(1935, 1, 1), {10, TimeUnit::Year}),
             (Texts{"1900-01-01", "1910-01-01", "1920-01-01", "1930-01-01"}));
    CHECK_EQ(ticks(at(1969, 12, 31, 13), at(1970, 1, 1, 7), {6, TimeUnit::Hour}),
             (Texts{"1969-12-31 18:00", "1970-01-01", "1970-01-01 06:00"}));
    CHECK_EQ(ticks(at(2026, 1, 30), at(2026, 2, 3), {2, TimeUnit::Day}),
             (Texts{"2026-01-30", "2026-02-01", "2026-02-03"}));
    CHECK_EQ(ticks_between(kFirstInstant, kLastInstant, {1, TimeUnit::Millisecond}, 0, 7).size(),
             std::size_t{7});
    CHECK_EQ(ticks_between(kFirstInstant, kLastInstant, {999'999'999, TimeUnit::Month}, 0, 7).size(),
             std::size_t{1});
}

TEST_CASE("dates: every documented time directive") {
    // Thursday, 6 February 2014, 15:04:05.078; day 37 of the year.
    const Millis t = at(2014, 2, 6, 15, 4, 5, 78);
    const auto check = [&](const char* format, const char* expected) {
        const std::string got = format_time(t, format);
        if (got != expected)
            microtest::report_failure(__FILE__, __LINE__, format, got + " is not " + expected);
        CHECK(got == expected);
    };
    check("%a %A", "Thu Thursday");
    check("%b %B", "Feb February");
    check("%c", "Thu Feb  6 15:04:05 2014");
    check("%d|%e", "06| 6");
    check("%H %I %p", "15 03 PM");
    check("%j", "037");
    check("%m/%M", "02/04");
    check("%L", "078");
    check("%S", "05");
    check("%U %W %V", "05 05 06");
    check("%w %u", "4 4");
    check("%x", "02/06/2014");
    check("%X", "15:04:05");
    check("%y %Y", "14 2014");
    check("%Z", "+0000");
    check("%%", "%");
    check("%-d.%-m.", "6.2.");
    check("%_H|%_d|%0e", "15| 6|06");
    check("%q", "1");
    check("%s", "1391699045");
    check("%Q", "1391699045078");
    check("%f", "078000");
    check("%G-W%V", "2014-W06");
    check("%N %", "%N %");
    CHECK_EQ(unknown_time_directives("%Y %N %-k %%N %"), (Texts{"%N", "%-k", "%"}));
    // Weeks at the turn of the year: 1 January 2023 is a Sunday.
    CHECK_EQ(format_time(at(2023, 1, 1), "%U %W %G %V"), std::string("01 00 2022 52"));
    CHECK_EQ(format_time(at(2024, 12, 30), "%G-W%V-%u"), std::string("2025-W01-1"));
    CHECK_EQ(format_time(-1, "%s %H"), std::string("-1 23"));
}
