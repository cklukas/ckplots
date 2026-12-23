// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: a Gantt chart's text turned into tasks with a start and an end.
// Everything about time is decided here — date formats, `after` and `until`,
// durations, excluded days — and nothing about drawing, so that the schedule
// can be checked against dates worked out by hand. gantt.cpp draws it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cdiagram/render.hpp"
#include "dates.hpp"
#include "links.hpp"
#include "source.hpp"

namespace cdiagram::detail {

/// Which days count as working time (`excludes`, `includes`, `weekend`).
///
/// Every question is answered by counting open days up to a day, in the
/// logarithm of the number of listed dates, however long the time between.
class WorkCalendar {
public:
    void exclude_weekday(int weekday) { closed_weekday_[static_cast<std::size_t>(weekday)] = true; }
    void exclude_day(std::int64_t day) { excluded_.push_back(day); }
    /// An included day is open whatever else excludes it.
    void include_day(std::int64_t day) { included_.push_back(day); }
    /// Call once after the last of the above and before the questions below.
    void finish();

    bool any() const { return any_; }
    bool is_open(std::int64_t day) const { return open_until(day) != open_until(day - 1); }
    /// The day on which the `n`th open day after `day` falls, or nothing when
    /// there are not that many up to `last`. `n` is at least 1.
    std::optional<std::int64_t> nth_open_day_after(std::int64_t day, std::int64_t n,
                                                   std::int64_t last) const;
    /// The latest open day in (`after`, `day`], or `after` when there is none.
    std::int64_t last_open_day(std::int64_t day, std::int64_t after) const;

private:
    /// Open days from a fixed origin up to and including `day` (negative
    /// before it); only differences mean something.
    std::int64_t open_until(std::int64_t day) const;

    bool closed_weekday_[7] = {};
    int open_per_week_ = 7;
    bool any_ = false;
    std::vector<std::int64_t> excluded_;
    std::vector<std::int64_t> included_;
    /// The dates that differ from their weekday's rule, in order, each with
    /// the number of open days all of them up to it add or take away.
    std::vector<std::pair<std::int64_t, std::int64_t>> exceptions_;
};

struct GanttTask {
    std::string name;  ///< source text of the label
    std::string id;    ///< empty when it has none
    std::size_t line = 0;
    int section = -1;  ///< index into GanttModel::sections; -1 before the first
    bool active = false;
    bool done = false;
    bool crit = false;
    bool milestone = false;
    bool vert = false;
    Millis start = 0;
    Millis end = 0;    ///< where `after` this task continues
    /// Where the bar ends. Earlier than `end` when the last working day is
    /// followed by excluded days: a task that ends on Friday evening is drawn
    /// up to Saturday, and what follows it starts on Monday.
    Millis drawn_end = 0;

    /// The one instant a milestone or a vertical marker stands for.
    Millis instant() const { return milestone ? start + (end - start) / 2 : start; }
};

struct GanttSection {
    std::string name;  ///< source text of the label
    std::size_t line = 0;
};

struct GanttLink {
    std::size_t task = 0;  ///< index into GanttModel::tasks, each at most once
    LinkDirectivePtr link;
};

struct GanttModel {
    std::vector<GanttSection> sections;
    std::vector<GanttTask> tasks;  ///< in source order, never empty
    std::vector<GanttLink> links;
    WorkCalendar calendar;
    DateFormat date_format{"YYYY-MM-DD"};
    std::optional<std::string> axis_format;
    std::size_t axis_format_line = 0;
    std::optional<std::string> tick_interval;  ///< as written; see read_tick_interval
    std::size_t tick_interval_line = 0;
    std::optional<int> week_start;  ///< `weekday`: 0 is Sunday
    bool top_axis = false;
};

/// Read a whole Gantt chart. Throws cdiagram::Error, naming the task and its
/// line, for a schedule that cannot be worked out: a date that does not
/// exist, an unknown id, tasks that wait for each other. What Mermaid does
/// not document or this engine does not draw is reported and left out.
GanttModel read_gantt(const Document& document, const RenderOptions& options);

} // namespace cdiagram::detail
