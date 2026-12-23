// ckplots cdiagram — Gantt charts: the schedule and the picture of it
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The first half checks what a chart says: when each task starts and ends.
// Every date there was worked out by hand on a calendar. The second half
// checks that the picture says the same — bars where those dates are, names
// that can be read, nothing on top of anything else.
#include <algorithm>
#include <cmath>
#include <string>
#include <variant>
#include <vector>

#include <cplot/scene.hpp>
#include <cplot/svg.hpp>
#include <cworks/app_error.hpp>
#include <cworks/microtest.hpp>

#include "canvas.hpp"
#include "cdiagram/render.hpp"
#include "gantt_model.hpp"
#include "golden_check.hpp"
#include "source.hpp"
#include "style.hpp"

using namespace cdiagram::detail;
using cdiagram::RenderOptions;

namespace {

// -- the schedule --

GanttModel read(const std::string& source, cworks::Diagnostics* diagnostics = nullptr) {
    RenderOptions options;
    options.diagnostics = diagnostics;
    const Document document(source, cdiagram::DiagramType::Gantt, options);
    return read_gantt(document, options);
}

using Lines = std::vector<std::string>;

/// `<name>: <start> > <end>`, with `| <drawn end>` where that differs.
Lines schedule(const std::string& source) {
    Lines lines;
    for (const GanttTask& task : read(source).tasks) {
        std::string line = task.name + ": " + readable_time(task.start) + " > " + readable_time(task.end);
        if (task.drawn_end != task.end) line += " | " + readable_time(task.drawn_end);
        lines.push_back(std::move(line));
    }
    return lines;
}

void check_schedule(const std::string& source, const Lines& expected, int line) {
    const Lines got = schedule(source);
    if (got == expected) {
        CHECK(true);
        return;
    }
    std::string detail;
    for (std::size_t i = 0; i < std::max(got.size(), expected.size()); ++i)
        if (i >= got.size() || i >= expected.size() || got[i] != expected[i])
            detail += "\n    got      " + (i < got.size() ? got[i] : "nothing") + "\n    expected " +
                      (i < expected.size() ? expected[i] : "nothing");
    microtest::report_failure(__FILE__, line, "schedule", detail);
}
#define CHECK_SCHEDULE(source, ...) check_schedule((source), Lines{__VA_ARGS__}, __LINE__)

/// The refusal of `source`, or "" when it is drawn.
std::string refusal(const std::string& source) {
    try {
        (void)cdiagram::render(source);
    } catch (const cdiagram::Error& error) {
        CHECK(error.structured() != nullptr);
        if (error.structured() != nullptr)
            CHECK(error.structured()->is(cworks::ErrorCode::ValidationFailed));
        return error.what();
    }
    return "";
}

void check_refused(const std::string& source, const std::string& needle, int line) {
    const std::string got = refusal(source);
    if (got.find(needle) == std::string::npos)
        microtest::report_failure(__FILE__, line, "refused with: " + needle, "got: " + got);
    else
        CHECK(true);
}
#define CHECK_REFUSED(source, needle) check_refused((source), (needle), __LINE__)

/// The warnings `source` gives while it is drawn.
Lines warnings(const std::string& source) {
    cworks::Diagnostics diagnostics;
    RenderOptions options;
    options.diagnostics = &diagnostics;
    (void)cdiagram::render(source, options);
    Lines lines;
    for (const cworks::Diagnostic& diagnostic : diagnostics) lines.push_back(diagnostic.message);
    return lines;
}

/// Exactly one warning, and it contains `needle`.
void check_warns(const std::string& source, const std::string& needle, int line) {
    const Lines got = warnings(source);
    if (got.size() == 1 && got[0].find(needle) != std::string::npos) {
        CHECK(true);
        return;
    }
    std::string detail;
    for (const std::string& warning : got) detail += "\n    " + warning;
    microtest::report_failure(__FILE__, line, "one warning with: " + needle, "got:" + detail);
}
#define CHECK_WARNS(source, needle) check_warns((source), (needle), __LINE__)

// -- the picture --

#define CHECK_NEAR(a, b, eps) microtest::check_approx((a), (b), (eps), __FILE__, __LINE__, #a " ~= " #b)

struct DrawnText {
    RectF box;
    std::string text;
    Color colour;
};

struct Picture {
    double width = 0.0;
    double height = 0.0;
    std::vector<RectF> boxes;  ///< of each task, in source order
    std::vector<Color> fills;  ///< of each task's box
    std::vector<DrawnText> texts;
};

bool same_box(RectF a, RectF b) {
    return std::abs(a.x - b.x) < 1e-6 && std::abs(a.y - b.y) < 1e-6 && std::abs(a.w - b.w) < 1e-6 &&
           std::abs(a.h - b.h) < 1e-6;
}

RectF bounds_of(const std::vector<Point>& points) {
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const Point p : points) {
        x0 = std::min(x0, p.x);
        x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y);
        y1 = std::max(y1, p.y);
    }
    return {x0, y0, x1 - x0, y1 - y0};
}

/// Draw `source`, which must not have a title: a title moves the drawing down
/// but not the reported regions.
Picture draw(const std::string& source, RenderOptions options = {}) {
    std::vector<cdiagram::DrawnRegion> regions;
    options.regions = &regions;
    const cplot::Scene scene = cdiagram::render(source, options);
    Picture picture;
    picture.width = scene.width;
    picture.height = scene.height;
    for (std::size_t i = 0; i < regions.size(); ++i) {
        CHECK_EQ(regions[i].key, "#" + std::to_string(i));
        picture.boxes.push_back(regions[i].bounds);
    }
    picture.fills.resize(regions.size());
    for (const cplot::PlacedItem& placed : cplot::collect_items(scene.root)) {
        RectF shape;
        const cplot::ShapeStyle* style = nullptr;
        if (const auto* path = std::get_if<cplot::PathItem>(placed.item)) {
            std::vector<Point> points;
            for (const cplot::SubPath& sub : path->subpaths) {
                points.push_back(sub.start);
                for (const cplot::PathSegment& segment : sub.segments) points.push_back(segment.to);
            }
            shape = bounds_of(points);
            style = &path->style;
        } else if (const auto* polygon = std::get_if<cplot::PolygonItem>(placed.item)) {
            shape = bounds_of(polygon->points);
            style = &polygon->style;
        } else if (const auto* text = std::get_if<cplot::TextItem>(placed.item)) {
            const double width = text_width(text->text, text->font);
            const double size = text->font.size;
            const double left = text->halign == HAlign::Left     ? 0.0
                                : text->halign == HAlign::Center ? width / 2.0
                                                                 : width;
            const double up = text->valign == VAlign::Baseline ? 0.74 * size
                              : text->valign == VAlign::Top    ? 0.0
                              : text->valign == VAlign::Middle ? 0.5 * size
                                                               : size;
            picture.texts.push_back(
                {{text->pos.x - left, text->pos.y - up, width, size}, text->text, text->color});
        }
        if (style == nullptr || !style->fill) continue;
        for (std::size_t i = 0; i < picture.boxes.size(); ++i)
            if (same_box(shape, picture.boxes[i])) picture.fills[i] = *style->fill;
    }
    return picture;
}

const DrawnText& text_named(const Picture& picture, const std::string& text) {
    for (const DrawnText& drawn : picture.texts)
        if (drawn.text == text) return drawn;
    microtest::report_failure(__FILE__, __LINE__, "the picture shows '" + text + "'");
    static const DrawnText none;
    return none;
}

bool overlap(RectF a, RectF b) {
    constexpr double kTouch = 0.05;
    return a.x + a.w > b.x + kTouch && b.x + b.w > a.x + kTouch && a.y + a.h > b.y + kTouch &&
           b.y + b.h > a.y + kTouch;
}

bool within(RectF a, RectF b) {
    return a.x >= b.x && a.x + a.w <= b.x + b.w && a.y >= b.y && a.y + a.h <= b.y + b.h;
}

/// What must hold for every picture, whatever is in it: nothing leaves it,
/// no two texts meet, and a text that meets a task's box lies inside it and
/// can be read there.
void check_readable(const std::string& source, const RenderOptions& options, const std::string& name) {
    const Picture picture = draw(source, options);
    const auto fail = [&](const std::string& what, const std::string& text) {
        microtest::report_failure(__FILE__, __LINE__, name + ": " + what, "'" + text + "'");
    };
    CHECK(true);
    const RectF canvas{0.0, 0.0, picture.width, picture.height};
    const std::vector<GanttTask> tasks = read(source).tasks;
    for (std::size_t i = 0; i < picture.texts.size(); ++i) {
        const DrawnText& text = picture.texts[i];
        if (!within(text.box, canvas)) fail("text leaves the picture", text.text);
        for (std::size_t j = i + 1; j < picture.texts.size(); ++j)
            if (overlap(text.box, picture.texts[j].box))
                fail("texts meet", text.text + "' and '" + picture.texts[j].text);
        for (std::size_t j = 0; j < picture.boxes.size(); ++j) {
            if (tasks[j].vert || !overlap(text.box, picture.boxes[j])) continue;
            if (!within(text.box, picture.boxes[j])) fail("text crosses the edge of a bar", text.text);
            if (cplot::contrast_ratio(text.colour, picture.fills[j]) < cplot::kReadableContrast) fail("text is hard to read", text.text);
        }
    }
    for (std::size_t i = 0; i < picture.boxes.size(); ++i) {
        if (tasks[i].vert) continue;
        if (!within(picture.boxes[i], canvas)) fail("bar leaves the picture", tasks[i].name);
        for (std::size_t j = i + 1; j < picture.boxes.size(); ++j)
            if (!tasks[j].vert && overlap(picture.boxes[i], picture.boxes[j]))
                fail("bars meet", tasks[i].name + "' and '" + tasks[j].name);
    }
}

/// Every theme and mode a chart can be drawn in.
std::vector<std::pair<std::string, RenderOptions>> looks() {
    std::vector<std::pair<std::string, RenderOptions>> all;
    for (const auto mode : {cdiagram::ThemeMode::Light, cdiagram::ThemeMode::Dark,
                            cdiagram::ThemeMode::Grayscale}) {
        RenderOptions options;
        options.mode = mode;
        all.emplace_back("mode " + std::to_string(static_cast<int>(mode)), options);
        options.theme = cplot::Theme::high_contrast();
        all.emplace_back("high contrast " + std::to_string(static_cast<int>(mode)), options);
    }
    return all;
}

// -- sources --

/// The examples of Mermaid's documentation of the Gantt syntax.
struct Example {
    const char* name;
    const char* source;
};
const std::vector<Example>& examples() {
    static const std::vector<Example> all = {
        {"basic", R"(gantt
    title A Gantt Diagram
    dateFormat YYYY-MM-DD
    section Section
        A task          :a1, 2014-01-01, 30d
        Another task    :after a1, 20d
    section Another
        Task in Another :2014-01-12, 12d
        another task    :24d
)"},
        {"syntax", R"(gantt
    dateFormat  YYYY-MM-DD
    title       Adding GANTT diagram functionality to mermaid
    excludes    weekends
    %% (`excludes` accepts specific dates in YYYY-MM-DD format, days of the week ("sunday") or "weekends", but not the word "weekdays".)

    section A section
    Completed task            :done,    des1, 2014-01-06,2014-01-08
    Active task               :active,  des2, 2014-01-09, 3d
    Future task               :         des3, after des2, 5d
    Future task2              :         des4, after des3, 5d

    section Critical tasks
    Completed task in the critical line :crit, done, 2014-01-06,24h
    Implement parser and jison          :crit, done, after des1, 2d
    Create tests for parser             :crit, active, 3d
    Future task in critical line        :crit, 5d
    Create tests for renderer           :2d
    Add to mermaid                      :until isadded
    Functionality added                 :milestone, isadded, 2014-01-25, 0d

    section Documentation
    Describe gantt syntax               :active, a1, after des1, 3d
    Add gantt diagram to demo page      :after a1  , 20h
    Add another diagram to demo page    :doc1, after a1  , 48h

    section Last section
    Describe gantt syntax               :after doc1, 3d
    Add gantt diagram to demo page      :20h
    Add another diagram to demo page    :48h
)"},
        {"fruit", R"(gantt
    apple :a, 2017-07-20, 1w
    banana :crit, b, 2017-07-23, 1d
    cherry :active, c, after b a, 1d
    kiwi   :d, 2017-07-20, until b c
)"},
        {"weekend friday", R"(gantt
    title A Gantt Diagram Excluding Fri - Sat weekends
    dateFormat YYYY-MM-DD
    excludes weekends
    weekend friday
    section Section
        A task          :a1, 2024-01-01, 30d
        Another task    :after a1, 20d
)"},
        {"holidays", R"(gantt
    title Winter break
    dateFormat DD-MM-YYYY
    excludes weekends
    %% week 7 is winter break
    excludes 10-02-2025 11-02-2025 12-02-2025 13-02-2025 14-02-2025
    %% workers holiday 1 maj
    excludes 01-05-2025
    Before and after the break :03-02-2025, 10d
)"},
        {"milestones", R"(gantt
    dateFormat HH:mm
    axisFormat %H:%M
    Initial milestone : milestone, m1, 17:49, 2m
    Task A : 10m
    Task B : 5m
    Final milestone : milestone, m2, 18:08, 4m
)"},
        {"markers", R"(gantt
    dateFormat HH:mm
    axisFormat %H:%M
    Initial vert : vert, v1, 17:30, 2m
    Task A : 3m
    Task B : 8m
    Final vert : vert, v2, 17:58, 4m
)"},
        {"ticks", R"(gantt
  title A Gantt Diagram
  dateFormat   YYYY-MM-DD
  axisFormat   %m-%d
  tickInterval 1week
  weekday      monday
  excludes     weekends

  section Section
  A task           : a1, 2022-10-01, 30d
  Another task     : after a1, 20d
  section Another
  Task in sec      : 2022-10-20, 12d
  another task     : 24d
)"},
        {"compact", R"(---
displayMode: compact
---
gantt
    title A Gantt Diagram
    dateFormat  YYYY-MM-DD

    section Section
    A task           :a1, 2014-01-01, 30d
    Another task     :a2, 2014-01-20, 25d
    Another one      :a3, 2014-02-10, 20d
)"},
        {"bars", R"(gantt
    title Git Issues - days since last update
    dateFormat X
    axisFormat %s
    section Issue19062
    71   : 0, 71
    section Issue19401
    36   : 0, 36
    section Issue193
    34   : 0, 34
    section Issue7441
    9    : 0, 9
    section Issue1300
    5    : 0, 5
)"},
    };
    return all;
}

const char* const kClickExample = R"(gantt
  dateFormat  YYYY-MM-DD

  section Clickable
  Visit mermaidjs         :active, cl1, 2014-01-07, 3d
  Print arguments         :cl2, after cl1, 3d
  Print task              :cl3, after cl2, 3d

  click cl1 href "https://mermaidjs.github.io/"
  click cl2 call printArguments("test1", "test2", test3)
  click cl3 call printTask()
)";

const char* const kTimelineExample = R"(---
# Frontmatter config, YAML comments
title: Ignored if specified in chart
displayMode: compact # gantt specific setting but works at this level too
config:
  # theme: forest
  themeVariables:
    activeTaskBkgColor: CadetBlue # the `active` task (item36)
    activeTaskBorderColor: CadetBlue
    vertLineColor: red # the `vert` markers
  gantt:
    useWidth: 400
    rightPadding: 0
    topAxis: true # false
    numberSectionStyles: 2
---
gantt
    title Timeline - Gantt Sampler
    dateFormat YYYY
    axisFormat %y
    %% this next line doesn't recognise 'decade' or 'year', but will silently ignore
    tickInterval 1decade

    section Issue19062
    71   :            item71, 1900, 1930
    section Issue19401
    36   : active,    item36, 1913, 1935
    section Issue1300
    94   :            item94, 1910, 1915
    5    :            item5,  1920, 1925
    0    : milestone, item0,  1918, 1s
    9    : vert,              1906, 1s
    64   : vert,              1923, 1s
)";

/// `source` without its title statement.
std::string untitled(std::string source) {
    const std::size_t at = source.find("  title ");
    if (at != std::string::npos) source.erase(at, source.find('\n', at) + 1 - at);
    return source;
}

/// A chart in YYYY-MM-DD with `lines` below the header.
std::string chart(const std::string& lines) { return "gantt\ndateFormat YYYY-MM-DD\n" + lines; }

} // namespace

// == the schedule ==================================================================

TEST_CASE("gantt documentation: the basic example") {
    CHECK_SCHEDULE(examples()[0].source, "A task: 2014-01-01 > 2014-01-31",
                   "Another task: 2014-01-31 > 2014-02-20", "Task in Another: 2014-01-12 > 2014-01-24",
                   "another task: 2014-01-24 > 2014-02-17");
}

TEST_CASE("gantt documentation: the syntax example, without weekends") {
    // 6 January 2014 is a Monday. "Active task" has 3 working days from
    // Thursday the 9th: Thursday, Friday, Monday. What ends on a Friday
    // evening is drawn up to Saturday, and what follows begins on Monday.
    CHECK_SCHEDULE(examples()[1].source, "Completed task: 2014-01-06 > 2014-01-08",
                   "Active task: 2014-01-09 > 2014-01-14", "Future task: 2014-01-14 > 2014-01-21",
                   "Future task2: 2014-01-21 > 2014-01-28",
                   "Completed task in the critical line: 2014-01-06 > 2014-01-07",
                   "Implement parser and jison: 2014-01-08 > 2014-01-10",
                   "Create tests for parser: 2014-01-10 > 2014-01-15",
                   "Future task in critical line: 2014-01-15 > 2014-01-22",
                   "Create tests for renderer: 2014-01-22 > 2014-01-24",
                   "Add to mermaid: 2014-01-24 > 2014-01-25",
                   "Functionality added: 2014-01-25 > 2014-01-25",
                   "Describe gantt syntax: 2014-01-08 > 2014-01-13 | 2014-01-11",
                   "Add gantt diagram to demo page: 2014-01-13 > 2014-01-13 20:00",
                   "Add another diagram to demo page: 2014-01-13 > 2014-01-15",
                   "Describe gantt syntax: 2014-01-15 > 2014-01-20 | 2014-01-18",
                   "Add gantt diagram to demo page: 2014-01-20 > 2014-01-20 20:00",
                   "Add another diagram to demo page: 2014-01-20 20:00 > 2014-01-22 20:00");
}

TEST_CASE("gantt documentation: after several, until several") {
    // cherry waits for the later of two ends, kiwi for the earlier of two starts.
    CHECK_SCHEDULE(examples()[2].source, "apple: 2017-07-20 > 2017-07-27", "banana: 2017-07-23 > 2017-07-24",
                   "cherry: 2017-07-27 > 2017-07-28", "kiwi: 2017-07-20 > 2017-07-23");
}

TEST_CASE("gantt documentation: a weekend of Friday and Saturday") {
    // Five open days a week, Sunday to Thursday. The 30th after Monday
    // 1 January 2024 is Monday 12 February, the 20th after that 11 March.
    CHECK_SCHEDULE(examples()[3].source, "A task: 2024-01-01 > 2024-02-12",
                   "Another task: 2024-02-12 > 2024-03-11");
}

TEST_CASE("gantt documentation: a week off and dates in another format") {
    // Monday 3 February 2025, 10 working days: 3 to 7 and, after the week
    // off, 17 to 21 February.
    CHECK_SCHEDULE(examples()[4].source, "Before and after the break: 2025-02-03 > 2025-02-24 | 2025-02-22");
}

TEST_CASE("gantt documentation: milestones and markers in times of day") {
    const GanttModel milestones = read(examples()[5].source);
    CHECK_EQ(format_time(milestones.tasks[0].instant(), "%H:%M"), std::string("17:50"));
    CHECK_EQ(format_time(milestones.tasks[1].start, "%H:%M"), std::string("17:51"));
    CHECK_EQ(format_time(milestones.tasks[2].end, "%H:%M"), std::string("18:06"));
    CHECK_EQ(format_time(milestones.tasks[3].instant(), "%H:%M"), std::string("18:10"));
    const GanttModel markers = read(examples()[6].source);
    CHECK_EQ(format_time(markers.tasks[0].instant(), "%H:%M"), std::string("17:30"));
    CHECK_EQ(format_time(markers.tasks[2].end, "%H:%M"), std::string("17:43"));
}

TEST_CASE("gantt documentation: a task that starts on a day off") {
    // 1 October 2022 is a Saturday. Its own day counts, as in Mermaid; the
    // 30th working day after it is Friday 11 November.
    CHECK_SCHEDULE(examples()[7].source, "A task: 2022-10-01 > 2022-11-11",
                   "Another task: 2022-11-11 > 2022-12-09",
                   "Task in sec: 2022-10-20 > 2022-11-07 | 2022-11-05",
                   "another task: 2022-11-07 > 2022-12-09");
}

TEST_CASE("gantt documentation: timestamps and years") {
    CHECK_SCHEDULE(examples()[9].source, "71: 1970-01-01 > 1970-01-01 00:01:11",
                   "36: 1970-01-01 > 1970-01-01 00:00:36", "34: 1970-01-01 > 1970-01-01 00:00:34",
                   "9: 1970-01-01 > 1970-01-01 00:00:09", "5: 1970-01-01 > 1970-01-01 00:00:05");
    CHECK_SCHEDULE(kTimelineExample, "71: 1900-01-01 > 1930-01-01", "36: 1913-01-01 > 1935-01-01",
                   "94: 1910-01-01 > 1915-01-01", "5: 1920-01-01 > 1925-01-01",
                   "0: 1918-01-01 > 1918-01-01 00:00:01", "9: 1906-01-01 > 1906-01-01 00:00:01",
                   "64: 1923-01-01 > 1923-01-01 00:00:01");
}

TEST_CASE("gantt documentation: every example is drawn without a warning") {
    for (const Example& example : examples()) CHECK(warnings(example.source).empty());
}

TEST_CASE("gantt: an end date is an end date") {
    CHECK_SCHEDULE(chart("A :a1, 2026-01-01, 2026-01-15\nB :after a1, 7d\n"),
                   "A: 2026-01-01 > 2026-01-15", "B: 2026-01-15 > 2026-01-22");
    // Excluded days do not move it, in whatever format it is written.
    CHECK_SCHEDULE(chart("excludes weekends\nA :2026-01-01, 2026-01-15\n"), "A: 2026-01-01 > 2026-01-15");
    CHECK_SCHEDULE("gantt\ndateFormat DD.MM.YYYY\nexcludes weekends\nA :01.01.2026, 15.01.2026\n",
                   "A: 2026-01-01 > 2026-01-15");
    CHECK_SCHEDULE(chart("inclusiveEndDates\nA :2026-01-01, 2026-01-15\nB :3d\n"),
                   "A: 2026-01-01 > 2026-01-16", "B: 2026-01-16 > 2026-01-19");
}

TEST_CASE("gantt: every unit of a duration") {
    CHECK_SCHEDULE(chart("a :2024-01-31, 1M\nb :2024-02-29, 1y\nc :2024-02-28, 2d\nd :2023-02-28, 2d\n"
                         "e :2026-01-01, 1.5w\nf :2026-01-01, 90m\ng :2026-01-01, 45s\nh :2026-01-01, 1500ms\n"
                         "i :2025-12-31, 24h\nj :2026-03-28, 36h\n"),
                   "a: 2024-01-31 > 2024-02-29", "b: 2024-02-29 > 2025-02-28",
                   "c: 2024-02-28 > 2024-03-01", "d: 2023-02-28 > 2023-03-02",
                   "e: 2026-01-01 > 2026-01-11 12:00", "f: 2026-01-01 > 2026-01-01 01:30",
                   "g: 2026-01-01 > 2026-01-01 00:00:45", "h: 2026-01-01 > 2026-01-01 00:00:01.500",
                   // The night in which clocks change in Europe is as long as any other.
                   "i: 2025-12-31 > 2026-01-01", "j: 2026-03-28 > 2026-03-29 12:00");
    CHECK_SCHEDULE(chart("Old :1899-12-30, 3d\nOlder :1600-02-28, 2d\n"), "Old: 1899-12-30 > 1900-01-02",
                   "Older: 1600-02-28 > 1600-03-01");
}

TEST_CASE("gantt: excluded days over a long holiday") {
    // 21 December 2026 is a Monday. Off are Christmas (Thursday and Friday),
    // the weekend, the days to New Year's Eve and New Year, and the weekend
    // after it. Working days from the 21st: 21, 22, 23 December, 4, 5 January.
    const std::string days = "excludes weekends, 2026-12-24 2026-12-25,2026-12-28 2026-12-29\n"
                             "excludes 2026-12-30 2026-12-31 2027-01-01\n";
    CHECK_SCHEDULE(chart(days + "Work :w, 2026-12-21, 5d\nThree days :2026-12-21, 3d\nNext :1d\n"),
                   "Work: 2026-12-21 > 2027-01-06", "Three days: 2026-12-21 > 2027-01-04 | 2026-12-24",
                   "Next: 2027-01-04 > 2027-01-05");
    // Two of the days are worked after all.
    CHECK_SCHEDULE(chart(days + "includes 2026-12-28 2026-12-26\nWork :2026-12-21, 5d\n"),
                   "Work: 2026-12-21 > 2027-01-04 | 2026-12-29");
}

TEST_CASE("gantt: single weekdays, in any case, before the dateFormat") {
    // Mondays off: Friday 2 January 2026 and four days more.
    CHECK_SCHEDULE("gantt\nexcludes Monday\ndateFormat YYYY-MM-DD\nA :2026-01-02, 5d\n",
                   "A: 2026-01-02 > 2026-01-08");
    // Hours do not make a day: 20 hours from Friday noon end on Saturday.
    CHECK_SCHEDULE("gantt\ndateFormat YYYY-MM-DD HH:mm\nexcludes weekends\nA :2026-01-02 12:00, 20h\n"
                   "B :2026-01-02 12:00, 1d\n",
                   "A: 2026-01-02 12:00 > 2026-01-03 08:00", "B: 2026-01-02 12:00 > 2026-01-05 12:00");
}

TEST_CASE("gantt: a year of working days") {
    // 2026 has 261 days from Monday to Friday; the first is Thursday
    // 1 January, so 261 days of work end with 31 December.
    CHECK_SCHEDULE(chart("excludes weekends\nA :2026-01-01, 261d\n"), "A: 2026-01-01 > 2027-01-01");
    // Only Wednesdays: the 1000th after Wednesday 7 January 2026 is 7000 days on.
    CHECK_SCHEDULE(chart("excludes weekends monday tuesday thursday friday\nA :2026-01-07, 1000d\n"),
                   "A: 2026-01-07 > 2045-03-08 | 2045-03-02");
}

TEST_CASE("gantt: tasks that name later ones") {
    CHECK_SCHEDULE(chart("Test :t, after build, 2d\nBuild :build, after plan, 5d\nPlan :plan, 2026-01-05, 3d\n"
                         "Watch :2026-01-05, until t\n"),
                   "Test: 2026-01-13 > 2026-01-15", "Build: 2026-01-08 > 2026-01-13",
                   "Plan: 2026-01-05 > 2026-01-08", "Watch: 2026-01-05 > 2026-01-13");
}

TEST_CASE("gantt: tags in any combination, an id or none, a start or none") {
    const GanttModel model = read(chart("a :crit, done, x1, 2026-01-01, 1d\nb :done,crit,2026-01-02,1d\n"
                                        "c :active, 1d\nd :milestone, crit, x-2, after x1, 0d\ne :vert, 2026-01-03, 0d\n"
                                        "f : , , 2d\n"));
    CHECK(model.tasks[0].crit && model.tasks[0].done && !model.tasks[0].active);
    CHECK_EQ(model.tasks[0].id, std::string("x1"));
    CHECK(model.tasks[1].crit && model.tasks[1].done);
    CHECK(model.tasks[1].id.empty());
    CHECK(model.tasks[2].active);
    CHECK_EQ(readable_time(model.tasks[2].start), std::string("2026-01-03"));
    CHECK(model.tasks[3].milestone && model.tasks[3].crit);
    CHECK_EQ(model.tasks[3].id, std::string("x-2"));
    CHECK(model.tasks[4].vert);
    CHECK_EQ(readable_time(model.tasks[5].end), std::string("2026-01-05"));
}

TEST_CASE("gantt: what cannot be scheduled is refused with the task and its line") {
    CHECK_REFUSED(chart("A :a, 2026-02-31, 4d\n"),
                  "gantt (line 3): task 'A' has the start '2026-02-31', which is not a date: "
                  "February 2026 has 28 days, not 31");
    CHECK_REFUSED(chart("A :a, 31.01.2026, 4d\n"), "date in the format 'YYYY-MM-DD'");
    CHECK_REFUSED(chart("A :a, 2026-01-01, soon\n"), "has the end 'soon', which is neither a duration");
    CHECK_REFUSED(chart("A :a, 2026-01-01, -4d\n"), "has the end '-4d'");
    CHECK_REFUSED(chart("A :a, 2026-01-10, 2026-01-01\n"),
                  "ends (2026-01-01) before it starts (2026-01-10)");
    CHECK_REFUSED(chart("A :3d\n"), "task 'A' needs a start date, because no task comes before it");
    CHECK_REFUSED(chart("A :2026-01-01, 1d\nB :after alpha, 3d\n"),
                  "(line 4): task 'B' waits for 'alpha' (after), but no task has that id");
    CHECK_REFUSED(chart("A :alpha, 2026-01-01, 1d\nB :after alhpa, 3d\n"), "did you mean 'alpha'?");
    CHECK_REFUSED(chart("A :2026-01-01, until b\n"), "runs until 'b', but no task has that id");
    CHECK_REFUSED(chart("A :after, 3d\nB :b, 2026-01-01, 1d\n"), "names no task behind 'after'");
    CHECK_REFUSED(chart("A :a, x, 2026-01-01, 1d\n"), "more items than an id, a start and an end");
    CHECK_REFUSED(chart("A :2026-01-01, 9000y\n"), "ends after the year 9999");
    CHECK_REFUSED(chart("A :9999-12-31, 5d\n"), "ends after the year 9999");
}

TEST_CASE("gantt: tasks that wait for each other are refused by name") {
    CHECK_REFUSED(chart("A :a, after a, 1d\n"), "(line 3): task 'A' waits for itself");
    CHECK_REFUSED(chart("Start :2026-01-01, 1d\nA :a, after c, 1d\nB :b, after a, 1d\nC :c, after b, 1d\nD :after c, 1d\n"),
                  "'A' (line 4), 'C' (line 6), 'B' (line 5)");
    CHECK_REFUSED(chart("A :a, 2026-01-01, until b\nB :b, after a, 1d\n"), "'A' (line 3), 'B' (line 4)");
}

TEST_CASE("gantt: a chart in which no day is worked") {
    CHECK_REFUSED(chart("excludes weekends monday tuesday wednesday thursday friday\nA :2026-01-01, 1d\n"),
                  "never ends, because too few days are not excluded");
    // Shorter than a day needs no working day, and one included day is one.
    CHECK_SCHEDULE(chart("excludes weekends monday tuesday wednesday thursday friday\nincludes 2026-02-01\n"
                         "A :2026-01-01, 6h\nB :2026-01-01, 1d\n"),
                   "A: 2026-01-01 > 2026-01-01 06:00", "B: 2026-01-01 > 2026-02-01 | 2026-01-02");
}

TEST_CASE("gantt: what is ignored is said, with its line") {
    const std::string task = "A :a1, 2026-01-01, 3d\n";
    CHECK_WARNS(chart("excludes weekdays\n" + task), "(line 3): 'weekdays' in excludes is neither a date");
    CHECK_WARNS(chart("excludes 2026-02-30\n" + task), "February 2026 has 28 days");
    CHECK_WARNS(chart("tickInterval 1decade\n" + task), "(line 3): 'tickInterval 1decade'");
    CHECK_WARNS(chart("tickInterval 1millisecond\n" + task), "closer than two pixels");
    CHECK_WARNS(chart("tickInterval 1month\nB :2026-01-05, 3d\n"), "no tick falls into");
    CHECK_WARNS(chart("axisFormat %Y %N\n" + task), "'%N' in the axisFormat is not a time directive");
    CHECK_WARNS(chart("todayMarker stroke-width:5px,stroke:#0f0\n" + task), "today is not marked");
    CHECK(warnings(chart("todayMarker off\n" + task)).empty());
    CHECK_WARNS(chart("weekend monday\n" + task), "a weekend begins on friday or saturday");
    CHECK_WARNS(chart("weekday mon\n" + task), "'mon' is not a day of the week");
    CHECK_WARNS(chart("section Empty\nsection Full\n" + task), "section 'Empty' has no tasks");
    CHECK_WARNS(chart("section: Design\n" + task), "(line 3): 'section'");
    CHECK_WARNS(chart("dateFormat YYYY-MM-DD\n" + task), "replaces the one in line 2");
    CHECK_WARNS(chart("nonsense\n" + task), "nonsense");
    CHECK_WARNS(chart("B :2026-01-01, 3dX\n"), "'3dX' is not a duration");
    CHECK_WARNS(chart("B :2026-01-01, 3\n"), "'3' is not a duration");
    CHECK_WARNS(chart("B :active, x1, done, 2026-01-01, 3d\n"), "'done' belongs in front");
    CHECK_WARNS(chart(task + "B :b1, 3d\n"), "has an id but no start");
    CHECK_WARNS(chart(task + "B :after a1\n"), "has no end or duration");
    CHECK_WARNS(chart(task + "B :a1, 2026-01-05, 3d\n"), "the id 'a1' is already used in line 3");
    CHECK_WARNS(chart(task + "Release :milestone, 2026-01-09\n"), "'2026-01-09, 0d'");
    CHECK_WARNS(chart("B :2026-1-5 08:30, 2h\n"), "it was read as 2026-01-05 08:30");
    CHECK_WARNS("gantt\ndateFormat yyyy-MM-DD\nB :yyyy-01-05, 2h\n", "'yyyy' in the dateFormat is not a date token");
    CHECK_WARNS("gantt\ndateFormat MM-DD\nexcludes weekends\nB :01-05, 2h\n", "the year 2000");
    CHECK_WARNS(chart(task + "click a1 call f()\n"), "callbacks are not rendered");
    CHECK_WARNS(chart(task + "click zz href \"https://example.org\"\n"), "no task has the id 'zz'");
}

TEST_CASE("gantt: a statement needs a line of its own") {
    CHECK(warnings(chart("A :2026-01-02, 2d;\nexcludes weekends;\ntodayMarker off;\n")).empty());
    CHECK_WARNS(chart("A :2026-01-02, 2d; B :3d\n"), "'B :3d' behind the ';' was ignored");
    CHECK_WARNS("gantt dateFormat DD.MM.YYYY\nA :2026-01-02, 2d\n", "'dateFormat DD.MM.YYYY' behind 'gantt'");
    CHECK(warnings("gantt;\nA :2026-01-02, 2d\n").empty());
}

TEST_CASE("gantt: comments and keywords in any case") {
    CHECK(warnings(chart("# a comment\nTODAYMARKER off\nExcludes weekends # and holidays\n"
                         "Section One\nA :2026-01-02, 2d # until Tuesday\nB :2d %% two more\n")).empty());
    CHECK_SCHEDULE(chart("Excludes weekends # and holidays\nA :2026-01-02, 2d # until Tuesday\n"),
                   "A: 2026-01-02 > 2026-01-06");
}

// == the picture ====================================================================

TEST_CASE("gantt: bars lie where their dates are") {
    // Eight days, 20 to 28 July, on 700 px between the first and last date.
    const Picture picture = draw(examples()[2].source);
    const double day = 700.0 / 8.0;
    const double left = picture.boxes[0].x;
    const auto check_bar = [&](std::size_t task, double from, double days) {
        CHECK_NEAR(picture.boxes[task].x, left + from * day, 1e-9);
        CHECK_NEAR(picture.boxes[task].w, days * day, 1e-9);
    };
    check_bar(0, 0, 7);
    check_bar(1, 3, 1);
    check_bar(2, 7, 1);
    check_bar(3, 0, 3);
    for (std::size_t i = 1; i < 4; ++i) CHECK(picture.boxes[i].y > picture.boxes[i - 1].y);
    // The label of a day stands below its instant.
    const DrawnText& tick = text_named(picture, "2017-07-23");
    CHECK_NEAR(tick.box.x + tick.box.w / 2.0, left + 3 * day, 1e-9);
}

TEST_CASE("gantt: a milestone is centred on its time") {
    const Picture picture = draw(examples()[5].source);
    // 17:49 to 18:10 are 21 minutes; the milestones stand at 17:50 and 18:10.
    const auto centre = [&](std::size_t i) { return picture.boxes[i].x + picture.boxes[i].w / 2.0; };
    const double minute = (centre(3) - centre(0)) / 20.0;
    CHECK_NEAR(picture.boxes[1].x, centre(0) + minute, 1e-9);
    CHECK_NEAR(picture.boxes[1].w, 10.0 * minute, 1e-9);
    CHECK_NEAR(picture.boxes[2].w, 5.0 * minute, 1e-9);
}

TEST_CASE("gantt: pictures are readable in every theme") {
    std::vector<std::pair<std::string, std::string>> sources;
    for (const Example& example : examples()) sources.emplace_back(example.name, untitled(example.source));
    sources.emplace_back("click", kClickExample);
    std::string crowded = "---\ndisplayMode: compact\n---\n" + chart("");
    std::string plain = chart("excludes weekends\n");
    std::uint32_t state = 7;
    const auto next = [&](std::uint32_t below) {
        state = state * 1664525U + 1013904223U;
        return (state >> 16) % below;
    };
    for (int i = 0; i < 120; ++i) {
        if (i % 12 == 0) {
            const std::string section = "section Part " + std::to_string(i / 12) + " of the work with a long name\n";
            crowded += section;
            plain += section;
        }
        static const char* const kTags[] = {"", "done, ", "active, ", "crit, ", "crit, done, ", "crit, active, ",
                                            "milestone, "};
        const std::string line = "Task " + std::string(next(40), 'n') + std::to_string(i) + " : " +
                                 kTags[next(7)] + "2026-0" + std::to_string(1 + next(9)) + "-1" +
                                 std::to_string(next(10)) + ", " + std::to_string(next(60)) + "d\n";
        crowded += line;
        plain += line;
    }
    sources.emplace_back("crowded", crowded + "Freeze : vert, 2026-05-01, 0d\nFreeze two : vert, 2026-05-02, 0d\n");
    sources.emplace_back("plain", plain);
    for (const auto& [name, source] : sources)
        for (const auto& [look, options] : looks()) check_readable(source, options, name + ", " + look);
}

TEST_CASE("gantt: an author's colours keep the names readable") {
    const auto with = [](const std::string& variables) {
        return "%%{init: {\"themeVariables\": {" + variables + "}}}%%\n" +
               chart("section One\nA :2026-01-01, 30d\nB :active, 2026-01-01, 30d\nC :crit, 2026-01-01, 30d\n"
                     "D :done, 2026-01-01, 30d\n");
    };
    for (const char* colour : {"black", "white", "#777", "yellow", "navy", "red"}) {
        const std::string c = std::string("\"") + colour + "\"";
        const std::string source = with("\"taskBkgColor\": " + c + ", \"activeTaskBkgColor\": " + c +
                                        ", \"critBkgColor\": " + c + ", \"doneTaskBkgColor\": " + c);
        for (const auto& [look, options] : looks()) check_readable(source, options, colour + (", " + look));
    }
    // A black band stays a hint of black under dark text.
    for (const auto& [look, options] : looks()) {
        cworks::Diagnostics diagnostics;
        RenderOptions reported = options;
        reported.diagnostics = &diagnostics;
        const cplot::Scene scene =
            cdiagram::render(with("\"sectionBkgColor\": \"black\", \"excludeBkgColor\": \"white\""), reported);
        CHECK(diagnostics.empty());
        const std::vector<cplot::PlacedItem> items = cplot::collect_items(scene.root);
        const auto* band = std::get_if<cplot::PathItem>(items.front().item);
        const auto* rect = std::get_if<cplot::RectItem>(items.front().item);
        const cplot::ShapeStyle* shape = band ? &band->style : rect ? &rect->style : nullptr;
        REQUIRE(shape != nullptr && shape->fill.has_value());
        const DiagramStyle style = style_for(options);
        CHECK(cplot::contrast_ratio(cplot::composite(*shape->fill, style.label_mask), style.text) >=
              cplot::kReadableContrast);
    }
}

TEST_CASE("gantt: ticks never run into each other, from milliseconds to millennia") {
    for (const char* length : {"3ms", "40ms", "900ms", "7s", "50s", "4m", "50m", "5h", "20h", "2d", "9d", "40d",
                               "5M", "20M", "7y", "60y", "400y", "7000y"}) {
        const std::string source = chart("A :1900-01-31, " + std::string(length) + "\n");
        check_readable(source, {}, length);
        CHECK(warnings(source).empty());
        // The name of the task and at least two labels on the axis.
        const Picture picture = draw(source);
        CHECK(picture.texts.size() >= 3);
        CHECK(picture.texts.size() <= 20);
        check_readable("gantt\ndateFormat YYYY-MM-DD\naxisFormat %A, %e %B %Y\nA :1900-01-31, " +
                           std::string(length) + "\n",
                       {}, std::string("long labels, ") + length);
    }
}

TEST_CASE("gantt: a tickInterval has all its lines and only the labels that fit") {
    const std::string source = chart("tickInterval 1day\nA :2026-01-01, 60d\n");
    const Picture picture = draw(source);
    std::vector<double> centres;
    for (const DrawnText& text : picture.texts)
        if (text.text != "A") centres.push_back(text.box.x + text.box.w / 2.0);
    REQUIRE(centres.size() >= 5);
    for (std::size_t i = 2; i < centres.size(); ++i)
        CHECK_NEAR(centres[i] - centres[i - 1], centres[1] - centres[0], 1e-6);
    std::size_t lines = 0;
    const cplot::Scene scene = cdiagram::render(source);
    for (const cplot::PlacedItem& item : cplot::collect_items(scene.root))
        if (const auto* line = std::get_if<cplot::LineItem>(item.item)) lines += line->a.x == line->b.x ? 1 : 0;
    CHECK_EQ(lines, std::size_t{61});
}

TEST_CASE("gantt: dates the author did not write are not shown") {
    for (const char* source : {"gantt\ndateFormat HH:mm\nA :08:00, 3h\n", "gantt\ndateFormat HH:mm\nA :20:00, 3d\n",
                               "gantt\ndateFormat MM-DD\nA :02-20, 30d\n"})
        for (const DrawnText& text : draw(source).texts) CHECK(text.text.find("2000") == std::string::npos);
}

TEST_CASE("gantt: compact mode shares rows, but only where there is room") {
    const std::string body = chart("a :2026-01-01, 10d\nb :2026-01-11, 10d\nc :2026-01-05, 3d\n"
                                   "a name longer than its bar :2026-01-09, 1d\n");
    const Picture compact = draw("---\ndisplayMode: compact\n---\n" + body);
    CHECK_NEAR(compact.boxes[0].y, compact.boxes[1].y, 1e-9);
    CHECK(compact.boxes[2].y > compact.boxes[0].y);
    CHECK_NEAR(compact.boxes[2].y, compact.boxes[3].y, 1e-9);
    const Picture spread = draw(body);
    CHECK(spread.boxes[1].y > spread.boxes[0].y);
    CHECK(spread.height > compact.height);
    CHECK_EQ(draw("---\nconfig:\n  gantt:\n    displayMode: compact\n---\n" + body).height, compact.height);
}

TEST_CASE("gantt: the configuration that has an effect") {
    const std::string body = chart("section One\nA :2026-01-01, 10d\nB :5d\n");
    const auto with = [&](const std::string& setting) {
        return "---\nconfig:\n  gantt:\n    " + setting + "\n---\n" + body;
    };
    const Picture plain = draw(body);
    const Picture tall = draw(with("barHeight: 40"));
    CHECK_NEAR(tall.boxes[0].h, 40.0, 1e-9);
    CHECK_NEAR(draw(with("barGap: 14")).boxes[1].y - plain.boxes[1].y, 15.0, 1e-9);
    CHECK_NEAR(draw(with("topPadding: 100")).boxes[0].y - 100.0, 5.0, 1e-9);
    CHECK_NEAR(draw(with("leftPadding: 200")).boxes[0].x, 226.0, 1e-9);
    CHECK_NEAR(draw(with("useWidth: 500")).width, 500.0, 1e-9);
    CHECK_NEAR(draw(with("rightPadding: 90")).width - plain.width, 66.0, 1e-9);
    CHECK_NEAR(text_named(draw(with("fontSize: 9")), "A").box.h, 9.0, 1e-9);
    CHECK_NEAR(text_named(draw(with("sectionFontSize: 20")), "One").box.h, 20.0, 1e-9);
    CHECK(draw(with("topAxis: true")).texts.size() > plain.texts.size());
    CHECK(text_named(draw(with("axisFormat: '%d/%m'")), "03/01").box.w > 0.0);
    // Mondays instead of Sundays.
    CHECK(text_named(draw("---\nconfig:\n  gantt:\n    weekday: monday\n    tickInterval: 1week\n---\n" + body),
                     "2026-01-05").box.w > 0.0);
    // The chart's own statement comes first.
    CHECK(text_named(draw("---\nconfig:\n  gantt:\n    axisFormat: '%Y'\n---\n" +
                          chart("axisFormat %d %b\nA :2026-01-01, 10d\n")),
                     "03 Jan").box.w > 0.0);
    for (const char* setting : {"barHeight: -3", "barHeight: 1e9", "fontSize: 0", "numberSectionStyles: 9",
                                "weekday: someday", "tickInterval: often", "displayMode: loose"})
        CHECK_EQ(warnings(with(setting)).size(), std::size_t{1});
}

TEST_CASE("gantt: links lie over the task and its name") {
    const cplot::Scene scene = cdiagram::render(
        chart("A name longer than its bar :a, 2026-01-01, 1d\nB :b, 2026-01-01, 30d\nNo id :2026-01-05, 9d\n"
              "click a href \"https://example.org/a\" \"Go\"\nclick b call f(\"x\") href \"https://example.org/b\"\n"));
    const std::vector<cplot::PlacedLink> links = cplot::collect_links(scene);
    REQUIRE(links.size() == 2);
    CHECK_EQ(links[0].href, std::string("https://example.org/a"));
    CHECK_EQ(links[0].title, std::string("Go"));
    CHECK(links[0].box.w > 100.0);
    CHECK_EQ(links[1].href, std::string("https://example.org/b"));
    CHECK_EQ(warnings(kClickExample).size(), std::size_t{2});
}

TEST_CASE("gantt: the sampler of the documentation") {
    const Lines got = warnings(kTimelineExample);
    REQUIRE(got.size() == 1);
    CHECK(got[0].find("1decade") != std::string::npos);
    const std::string svg = cplot::SvgRenderer().render(cdiagram::render(kTimelineExample));
    CHECK(svg.find("Timeline - Gantt Sampler") != std::string::npos);
    CHECK(svg.find("Ignored if specified") == std::string::npos);
    CHECK(svg.find("#5F9EA0") != std::string::npos);  // CadetBlue
    CHECK(svg.find("#FF0000") != std::string::npos);
    CHECK_EQ(cdiagram::render(kTimelineExample).width, 400.0);
}

TEST_CASE("gantt: hostile sizes stay bounded") {
    // A long chain in reverse order, and one task that waits for all.
    std::string chain;
    std::string all = "Last :after";
    for (int i = 3000; i > 0; --i) {
        const std::string id = "t" + std::to_string(i);
        chain += id + " :" + id + ", after t" + std::to_string(i - 1) + ", 1d\n";
        all += " " + id;
    }
    const std::string head = chart("excludes weekends\n");
    const GanttModel model = read(head + chain + all + ", 1d\nt0 :t0, 2026-01-01, 1d\n");
    // t0 takes Thursday, the 3000 others 3000 working days after it: 600 weeks.
    CHECK_EQ(readable_time(model.tasks[0].end), std::string("2037-07-03"));
    CHECK_EQ(readable_time(model.tasks[3000].start), std::string("2037-07-03"));

    std::string days = "excludes";
    for (int year = 1; year < 9999; year += 3) {
        std::string text = std::to_string(year);
        text.insert(0, 4 - text.size(), '0');
        days += " " + text + "-07-01";
    }
    const GanttModel holidays = read(chart(days + "\nA :0001-01-01, 9000y\n"));
    CHECK_EQ(holidays.tasks.size(), std::size_t{1});

    std::string many = head;
    for (int i = 0; i < 10001; ++i) many += "x :2026-01-01, 1d\n";
    CHECK_REFUSED(many, "(line 10004): the chart has more than 10000 tasks");
}

TEST_CASE("gantt: golden pictures") {
    const auto golden = [](const char* name, const std::string& source, cdiagram::ThemeMode mode) {
        RenderOptions options;
        options.mode = mode;
        const std::string svg = cplot::SvgRenderer().render(cdiagram::render(source, options));
        CHECK(svg == cplot::SvgRenderer().render(cdiagram::render(source, options)));
        CHECK_GOLDEN(name, svg);
    };
    golden("gantt", examples()[1].source, cdiagram::ThemeMode::Light);
    golden("gantt-dark", examples()[1].source, cdiagram::ThemeMode::Dark);
    golden("gantt-times", std::string(examples()[5].source) + "Shift change : vert, 18:00, 0m\n",
           cdiagram::ThemeMode::Light);
    golden("gantt-compact", kTimelineExample, cdiagram::ThemeMode::Light);
}
