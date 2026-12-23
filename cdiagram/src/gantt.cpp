// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Gantt chart (`gantt`): tasks as bars over a time axis, grouped in sections.
// gantt_model.cpp decides when each task starts and ends; this file only
// draws. A task's name stands inside its bar when it fits there and beside it
// otherwise, on a side where it covers nothing. In compact mode tasks share a
// row as long as that stays true.

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <ckplots/math.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "canvas.hpp"
#include "dates.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"
#include "gantt_model.hpp"
#include "label.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

constexpr std::string_view kType = "gantt";

constexpr double kMargin = 16.0;         ///< around the whole picture
constexpr double kPlotWidth = 720.0;     ///< of the time axis, unless configured
constexpr double kEdge = 10.0;           ///< from the plot's edge to the first and last instant
constexpr double kLabelGap = 5.0;        ///< between a bar and the name beside it
constexpr double kClear = 4.0;           ///< between a name and whatever comes next
constexpr double kTickGap = 10.0;        ///< between two tick labels
constexpr double kTickSpacing = 48.0;    ///< between two ticks the engine chooses
constexpr double kDensestTicks = 2.0;    ///< between two ticks the author chose
constexpr double kThinnestBar = 3.0;     ///< a task however short stays visible
constexpr double kSectionColumn = 180.0; ///< widest column of section names

/// Configuration, with the values the picture uses when there is none.
struct Settings {
    double bar_height = 20.0;
    double bar_gap = 4.0;
    double top_padding = 0.0;
    double right_padding = 24.0;
    std::optional<double> left_padding;
    std::optional<double> width;
    double font_size = 12.0;
    double section_font_size = 12.0;
    int section_styles = 4;
    bool compact = false;
    bool top_axis = false;
    int week_start = 0;
    std::string axis_format;  ///< empty: chosen to suit the ticks
    std::optional<TickInterval> tick_interval;
};

/// The colours of the chart: the style's, or what `themeVariables` sets.
struct Colours {
    Color task_fill, task_line, active_fill, active_line, done_fill, done_line, crit_fill, crit_line;
    Color text_outside, grid, excluded, marker;
    std::vector<Color> bands;
};

Settings read_settings(const FrontMatter& matter, const GanttModel& model,
                       const RenderOptions& options) {
    Settings s;
    s.font_size = options.theme.base_font().size;
    s.section_font_size = s.font_size;
    const auto number = [&](std::string_view key, double lowest, double highest) {
        std::optional<double> value = matter.number(key);
        if (value && !(*value >= lowest && *value <= highest)) {
            diagnose_unsupported(options, kType, 1, key,
                                 "it has to lie between " + std::to_string(static_cast<int>(lowest)) +
                                     " and " + std::to_string(static_cast<int>(highest)));
            value.reset();
        }
        return value;
    };
    s.bar_height = number("barHeight", 4, 200).value_or(s.bar_height);
    s.bar_gap = number("barGap", 0, 200).value_or(s.bar_gap);
    s.top_padding = number("topPadding", 0, 1000).value_or(s.top_padding);
    s.right_padding = number("rightPadding", 0, 1000).value_or(s.right_padding);
    s.left_padding = number("leftPadding", 0, 1000);
    s.width = number("useWidth", 100, 10000);
    s.font_size = number("fontSize", 4, 72).value_or(s.font_size);
    s.section_font_size = number("sectionFontSize", 4, 72).value_or(s.section_font_size);
    s.section_styles = static_cast<int>(number("numberSectionStyles", 1, 4).value_or(4.0));

    const std::string mode = !matter.display_mode().empty()
                                 ? matter.display_mode()
                                 : matter.text("displayMode").value_or("");
    s.compact = mode == "compact";
    if (!mode.empty() && !s.compact)
        diagnose_unsupported(options, kType, 1, "displayMode: " + mode, "the only mode is compact");
    s.top_axis = model.top_axis || matter.boolean("topAxis").value_or(false);

    // The chart's own statements come before the configuration.
    if (const std::optional<std::string> day = matter.text("weekday")) {
        if (const std::optional<int> named = weekday_named(*day)) s.week_start = *named;
        else diagnose_unsupported(options, kType, 1, "weekday", "'" + *day + "' is not a day of the week");
    }
    if (model.week_start) s.week_start = *model.week_start;

    std::size_t line = model.axis_format ? model.axis_format_line : 1;
    const std::optional<std::string> configured_format = matter.text("axisFormat");
    s.axis_format = model.axis_format ? *model.axis_format : configured_format.value_or("");
    constexpr std::size_t kLongestFormat = 200;
    if (s.axis_format.size() > kLongestFormat) {
        diagnose_unsupported(options, kType, line, "axisFormat", "it is longer than 200 characters");
        s.axis_format.clear();
    }
    for (const std::string& unknown : unknown_time_directives(s.axis_format))
        diagnose(options, cworks::Diagnostic::Severity::Warning,
                 at_line(kType, line, "'" + unknown + "' in the axisFormat is not a time directive "
                                      "and is shown as it stands"));

    line = model.tick_interval ? model.tick_interval_line : 1;
    const std::optional<std::string> configured_interval = matter.text("tickInterval");
    if (const auto& written = model.tick_interval ? model.tick_interval : configured_interval) {
        s.tick_interval = read_tick_interval(*written);
        if (!s.tick_interval)
            diagnose_unsupported(options, kType, line, "tickInterval " + *written,
                                 "expected a whole number and millisecond, second, minute, hour, "
                                 "day, week or month, such as 2week");
    }
    return s;
}

Colours read_colours(const FrontMatter& variables, const DiagramStyle& style,
                     const RenderOptions& options) {
    const auto colour = [&](std::string_view key, Color fallback) {
        const std::optional<std::string> value = variables.text(key);
        if (!value) return fallback;
        const std::optional<Color> parsed = cplot::parse_css_color(*value);
        if (!parsed)
            diagnose_unsupported(options, kType, 1, key, "'" + *value + "' is not a colour");
        return parsed.value_or(fallback);
    };
    Colours c;
    c.task_fill = colour("taskBkgColor", style.task_default);
    c.task_line = colour("taskBorderColor", c.task_fill);
    c.active_fill = colour("activeTaskBkgColor", style.task_active);
    c.active_line = colour("activeTaskBorderColor", c.active_fill);
    c.done_fill = colour("doneTaskBkgColor", style.task_done);
    c.done_line = colour("doneTaskBorderColor", c.done_fill);
    c.crit_fill = colour("critBkgColor", style.task_crit);
    c.crit_line = colour("critBorderColor", c.crit_fill);
    c.text_outside = colour("taskTextOutsideColor", style.text);
    c.grid = colour("gridColor", style.grid);
    c.excluded = colour("excludeBkgColor", style.muted.with_alpha(0.16));
    c.marker = colour("vertLineColor", style.accent);
    c.bands = {colour("sectionBkgColor", style.node_stroke.with_alpha(0.10)),
               colour("altSectionBkgColor", cplot::colors::transparent),
               colour("sectionBkgColor2", style.muted.with_alpha(0.08)),
               cplot::colors::transparent};
    return c;
}

/// Instants to pixels, linear.
struct TimeScale {
    Millis lo = 0;
    Millis hi = 1;
    double left = 0.0;   ///< of the plot; `lo` lies kEdge to the right of it
    double width = 0.0;

    double per_ms() const { return (width - 2.0 * kEdge) / static_cast<double>(hi - lo); }
    double x(Millis t) const {
        return left + kEdge + static_cast<double>(t - lo) * per_ms();
    }
    double right() const { return left + width; }
    /// The instants at the plot's own edges, within the calendar.
    Millis first_visible() const {
        return std::max(kFirstInstant, lo - std::llround(kEdge / per_ms()));
    }
    Millis last_visible() const {
        return std::min(kLastInstant, hi + std::llround(kEdge / per_ms()));
    }
};

/// The time the chart covers: every start, end and mark.
TimeScale scale_of(const GanttModel& model) {
    TimeScale scale;
    scale.lo = kLastInstant;
    scale.hi = kFirstInstant;
    for (const GanttTask& task : model.tasks) {
        scale.lo = std::min(scale.lo, task.start);
        scale.hi = std::max(scale.hi, task.vert ? task.start : task.drawn_end);
    }
    if (scale.lo == scale.hi) {
        // One instant has no extent of its own: show it in the middle of a
        // day, or of an hour when the chart is about times of day.
        const Millis around = model.date_format.names_day() ? kDayMs / 2 : kHourMs / 2;
        scale.lo = std::max(kFirstInstant, scale.lo - around);
        scale.hi = std::min(kLastInstant, scale.hi + around);
    }
    return scale;
}

// -- the axis -------------------------------------------------------------------------

struct Tick {
    Millis time = 0;
    Label label;  ///< empty where there is no room for one
};

class Axis {
public:
    Axis(const GanttModel& model, const Settings& settings, const TimeScale& scale, Font font,
         const RenderOptions& options)
        : model_(model), settings_(settings), scale_(scale), font_(std::move(font)) {
        if (settings.tick_interval && use_written_interval(options)) return;
        choose_interval();
    }

    const std::vector<Tick>& ticks() const { return ticks_; }
    double height() const { return height_; }

private:
    /// The interval the author asked for. Every tick gets its line; labels
    /// that would run into each other are left out at equal distances.
    bool use_written_interval(const RenderOptions& options) {
        const TickInterval& interval = *settings_.tick_interval;
        const auto reject = [&](std::string_view why) {
            diagnose_unsupported(options, kType,
                                 model_.tick_interval ? model_.tick_interval_line : 1, "tickInterval", why);
            return false;
        };
        if (average_length(interval) * scale_.per_ms() < kDensestTicks)
            return reject("the ticks would lie closer than two pixels");
        const std::vector<Millis> times = instants(interval);
        if (times.empty()) return reject("no tick falls into the time the chart shows");
        std::size_t stride = 1;
        while (!labels_fit(times, interval.unit, stride)) ++stride;
        set(times, interval.unit, stride);
        return true;
    }

    /// The closest interval, of those people count in, whose labels fit and
    /// tell the ticks apart.
    void choose_interval() {
        static constexpr TickInterval kNice[] = {
            {1, TimeUnit::Millisecond},   {2, TimeUnit::Millisecond},   {5, TimeUnit::Millisecond},
            {10, TimeUnit::Millisecond},  {20, TimeUnit::Millisecond},  {50, TimeUnit::Millisecond},
            {100, TimeUnit::Millisecond}, {200, TimeUnit::Millisecond}, {500, TimeUnit::Millisecond},
            {1, TimeUnit::Second},        {2, TimeUnit::Second},        {5, TimeUnit::Second},
            {10, TimeUnit::Second},       {15, TimeUnit::Second},       {30, TimeUnit::Second},
            {1, TimeUnit::Minute},        {2, TimeUnit::Minute},        {5, TimeUnit::Minute},
            {10, TimeUnit::Minute},       {15, TimeUnit::Minute},       {30, TimeUnit::Minute},
            {1, TimeUnit::Hour},          {2, TimeUnit::Hour},          {3, TimeUnit::Hour},
            {6, TimeUnit::Hour},          {12, TimeUnit::Hour},         {1, TimeUnit::Day},
            {2, TimeUnit::Day},           {1, TimeUnit::Week},          {2, TimeUnit::Week},
            {1, TimeUnit::Month},         {2, TimeUnit::Month},         {3, TimeUnit::Month},
            {6, TimeUnit::Month},         {1, TimeUnit::Year},          {2, TimeUnit::Year},
            {5, TimeUnit::Year},          {10, TimeUnit::Year},         {20, TimeUnit::Year},
            {50, TimeUnit::Year},         {100, TimeUnit::Year},        {200, TimeUnit::Year},
            {500, TimeUnit::Year},        {1000, TimeUnit::Year},       {2000, TimeUnit::Year}};
        std::vector<Millis> best;
        TimeUnit best_unit = TimeUnit::Day;
        for (const TickInterval& interval : kNice) {
            if (average_length(interval) * scale_.per_ms() < kTickSpacing) continue;
            std::vector<Millis> times = instants(interval);
            const bool fits = labels_fit(times, interval.unit, 1);
            if (times.size() >= 2 && fits && labels_differ(times, interval.unit)) {
                set(times, interval.unit, 1);
                return;
            }
            // Failing that, the most ticks that at least do not collide.
            if (fits && times.size() > best.size()) {
                best = std::move(times);
                best_unit = interval.unit;
            }
        }
        if (best.empty()) best.push_back(scale_.lo);
        set(best, best_unit, 1);
    }

    std::vector<Millis> instants(const TickInterval& interval) const {
        // No two ticks are closer than kDensestTicks.
        const auto limit = static_cast<std::size_t>(scale_.width / kDensestTicks) + 2;
        return ticks_between(scale_.lo, scale_.hi, interval, settings_.week_start, limit);
    }

    /// The label of a tick. Without an axisFormat it says what the interval
    /// needs and never a year, or a day, the author's dates do not have. Times
    /// of day get the date below them where `dated`.
    std::string label_text(Millis t, TimeUnit unit, bool dated) const {
        if (!settings_.axis_format.empty()) return format_time(t, settings_.axis_format);
        const bool day = model_.date_format.names_day();
        const bool year = model_.date_format.names_year();
        const std::string date = format_time(t, !day ? "day %-j" : year ? "%Y-%m-%d" : "%m-%d");
        std::string_view clock;
        switch (unit) {
        case TimeUnit::Millisecond: clock = "%H:%M:%S.%L"; break;
        case TimeUnit::Second: clock = "%H:%M:%S"; break;
        case TimeUnit::Minute:
        case TimeUnit::Hour: clock = "%H:%M"; break;
        case TimeUnit::Month: return year ? format_time(t, "%Y-%m") : date;
        case TimeUnit::Year: return year ? format_time(t, "%Y") : date;
        default: return date;
        }
        return dated ? format_time(t, clock) + "\n" + date : format_time(t, clock);
    }

    /// Whether times of day need the date with them: not when the chart has
    /// no dates and stays within its one day.
    bool shows_dates() const {
        return model_.date_format.names_day() || day_of(scale_.lo) != day_of(scale_.hi - 1);
    }

    bool labels_fit(const std::vector<Millis>& times, TimeUnit unit, std::size_t stride) const {
        double free_from = -1.0e9;
        for (std::size_t i = 0; i < times.size(); i += stride) {
            const double half = width_of(times[i], unit) / 2.0;
            const double x = scale_.x(times[i]);
            if (x - half < free_from) return false;
            free_from = x + half + kTickGap;
        }
        return true;
    }

    double width_of(Millis t, TimeUnit unit) const {
        return Label(literal_label(label_text(t, unit, shows_dates())), {font_}).width();
    }

    bool labels_differ(const std::vector<Millis>& times, TimeUnit unit) const {
        for (std::size_t i = 1; i < times.size(); ++i)
            if (label_text(times[i], unit, true) == label_text(times[i - 1], unit, true)) return false;
        return true;
    }

    void set(const std::vector<Millis>& times, TimeUnit unit, std::size_t stride) {
        std::optional<std::int64_t> day;
        for (std::size_t i = 0; i < times.size(); ++i) {
            Tick tick;
            tick.time = times[i];
            if (i % stride == 0) {
                // The date once, and again where it changes.
                const bool dated = shows_dates() && day != day_of(times[i]);
                day = day_of(times[i]);
                tick.label = Label(literal_label(label_text(times[i], unit, dated)), {font_});
                height_ = std::max(height_, tick.label.height());
            }
            ticks_.push_back(std::move(tick));
        }
    }

    const GanttModel& model_;
    const Settings& settings_;
    const TimeScale& scale_;
    Font font_;
    std::vector<Tick> ticks_;
    double height_ = 0.0;
};

// -- rows ------------------------------------------------------------------------------

struct Span {
    double from = 0.0;
    double to = 0.0;
};

/// Where one task and its name are drawn.
struct Placed {
    std::size_t task = 0;
    Label label;
    Span bar;
    Span text;              ///< of the label; empty when there is none
    bool milestone = false; ///< a diamond, too small to hold its name
    bool inside = false;
};

/// What stands in one row, left to right in no particular order.
class Row {
public:
    /// Take `placed` in if it covers nothing that is here already, trying the
    /// name inside the bar, to its right and to its left. A name beside its
    /// bar stays within `limits` if it can; when nothing else is possible
    /// `last_resort` lets it run past the right one.
    bool add(Placed& placed, double bar_height, Span limits, bool last_resort) {
        if (!bar_fits(placed.bar)) return false;
        const double width = placed.label.width();
        const double bar_width = placed.bar.to - placed.bar.from;
        if (placed.label.empty()) {
            placed.text = {placed.bar.from, placed.bar.from};
        } else if (!placed.milestone && width + 2.0 * kClear <= bar_width &&
                   placed.label.height() <= bar_height) {
            const double middle = (placed.bar.from + placed.bar.to) / 2.0;
            placed.text = {middle - width / 2.0, middle + width / 2.0};
            placed.inside = true;
        } else {
            const Span right{placed.bar.to + kLabelGap, placed.bar.to + kLabelGap + width};
            const Span left{placed.bar.from - kLabelGap - width, placed.bar.from - kLabelGap};
            if (right.to <= limits.to && text_fits(right)) placed.text = right;
            else if (left.from >= limits.from && text_fits(left)) placed.text = left;
            else if (last_resort && text_fits(right)) placed.text = right;
            else return false;
        }
        bars_.push_back(placed.bar);
        if (!placed.inside && !placed.label.empty()) texts_.push_back(placed.text);
        tallest_ = std::max(tallest_, std::max(bar_height, placed.label.height()));
        return true;
    }
    double height() const { return tallest_; }

private:
    static bool apart(Span a, Span b, double gap) {
        return a.to + gap <= b.from || b.to + gap <= a.from;
    }
    /// Bars may touch: one task ends when the next begins. The tolerance is
    /// far below a pixel and only absorbs rounding.
    bool bar_fits(Span bar) const {
        constexpr double kTouching = -0.01;
        return std::all_of(bars_.begin(), bars_.end(), [&](Span other) { return apart(bar, other, kTouching); }) &&
               std::all_of(texts_.begin(), texts_.end(), [&](Span other) { return apart(bar, other, kClear); });
    }
    bool text_fits(Span text) const {
        const auto clear = [&](Span other) { return apart(text, other, kClear); };
        return std::all_of(bars_.begin(), bars_.end(), clear) &&
               std::all_of(texts_.begin(), texts_.end(), clear);
    }

    std::vector<Span> bars_;
    std::vector<Span> texts_;
    double tallest_ = 0.0;
};

/// The tasks between two section headings.
struct Band {
    int section = -1;
    Label label;
    std::vector<Row> rows;
    std::vector<std::pair<std::size_t, Placed>> placed;  ///< with the row each is in
    double top = 0.0;
    double height = 0.0;
};

/// The name of a vertical marker, standing like a flag to the right of its
/// line in a lane above the rows.
struct Flag {
    std::size_t task = 0;
    double x = 0.0;
    Label label;
    std::size_t lane = 0;  ///< 0 is the lowest
};

/// Give every flag a lane in which it covers no other flag and no line of
/// one. Going from right to left, a flag only has to rise above those its own
/// text reaches over: their lines end below it, and its line passes to the
/// left of their texts.
void stack_flags(std::vector<Flag>& flags) {
    std::stable_sort(flags.begin(), flags.end(), [](const Flag& a, const Flag& b) { return a.x > b.x; });
    for (std::size_t i = 0; i < flags.size(); ++i) {
        const double reach = flags[i].x + kClear + flags[i].label.width() + kClear;
        for (std::size_t j = i; j-- > 0 && flags[j].x <= reach;)
            flags[i].lane = std::max(flags[i].lane, flags[j].lane + 1);
    }
}

/// The band a task belongs to; tasks before the first section have their own.
std::vector<Band> arrange(const GanttModel& model, const Settings& settings, const TimeScale& scale,
                          const Font& font, const RenderOptions& options) {
    std::vector<Band> bands;
    std::vector<std::vector<std::size_t>> members;
    for (std::size_t i = 0; i < model.tasks.size(); ++i) {
        const GanttTask& task = model.tasks[i];
        // A marker needs no row, and without a section no band either.
        if (task.vert && task.section < 0) continue;
        if (bands.empty() || bands.back().section != task.section) {
            bands.emplace_back();
            bands.back().section = task.section;
            members.emplace_back();
        }
        if (!task.vert) members.back().push_back(i);
    }
    const LabelStyle label_style{font, std::max(120.0, scale.width / 2.0), LongWords::Break};
    const Span limits{scale.left, scale.right() + settings.right_padding};
    for (std::size_t b = 0; b < bands.size(); ++b) {
        Band& band = bands[b];
        if (settings.compact)
            std::stable_sort(members[b].begin(), members[b].end(), [&](std::size_t x, std::size_t y) {
                return model.tasks[x].start < model.tasks[y].start;
            });
        for (const std::size_t i : members[b]) {
            const GanttTask& task = model.tasks[i];
            Placed placed;
            placed.task = i;
            placed.milestone = task.milestone;
            placed.label = make_label(task.name, {&options, kType, task.line}, label_style, kFreeText);
            if (task.milestone) {
                const double half = settings.bar_height / 2.0;
                const double x = scale.x(task.instant());
                placed.bar = {x - half, x + half};
            } else {
                const double from = scale.x(task.start);
                placed.bar = {from, std::max(scale.x(task.drawn_end), from + kThinnestBar)};
            }
            std::size_t row = settings.compact ? 0 : band.rows.size();
            while (row < band.rows.size() &&
                   !band.rows[row].add(placed, settings.bar_height, limits, false))
                ++row;
            if (row == band.rows.size()) {
                band.rows.emplace_back();
                band.rows.back().add(placed, settings.bar_height, limits, true);
            }
            band.placed.emplace_back(row, std::move(placed));
        }
    }
    return bands;
}

/// Black or white, whichever is easier to read on `fill`.
Color text_on(Color fill) {
    const auto linear = [](std::uint8_t channel) {
        const double c = channel / 255.0;
        return c <= 0.04045 ? c / 12.92 : ckplots::math::pow((c + 0.055) / 1.055, 2.4);
    };
    const double luminance =
        0.2126 * linear(fill.r) + 0.7152 * linear(fill.g) + 0.0722 * linear(fill.b);
    // The luminance at which black and white have the same contrast ratio.
    return luminance > 0.1791 ? cplot::colors::black : cplot::colors::white;
}

/// The days on which no work is done, as one block per run of them.
void shade_excluded(Canvas& canvas, const GanttModel& model, const TimeScale& scale, double top,
                    double bottom, Color colour, const RenderOptions& options) {
    if (!model.calendar.any() || bottom <= top) return;
    if (static_cast<double>(kDayMs) * scale.per_ms() < 1.0) {
        diagnose(options, cworks::Diagnostic::Severity::Note,
                 "gantt: a day is narrower than a pixel, so excluded days are not shaded");
        return;
    }
    ShapeStyle shade;
    shade.fill = colour;
    const std::int64_t last = day_of(scale.last_visible());
    for (std::int64_t day = day_of(scale.first_visible()); day <= last; ++day) {
        if (model.calendar.is_open(day)) continue;
        const std::int64_t begin = day;
        while (day < last && !model.calendar.is_open(day + 1)) ++day;
        const double from = std::max(scale.left, scale.x(begin * kDayMs));
        const double to = std::min(scale.right(), scale.x((day + 1) * kDayMs));
        if (to > from) canvas.rect({from, top, to - from, bottom - top}, shade);
    }
}

} // namespace

cplot::Scene build_gantt(const Document& document, const RenderOptions& options) {
    const DiagramStyle style = style_for(options);
    const FrontMatter matter(document, options, kType);
    const GanttModel model = read_gantt(document, options);
    const Settings settings = read_settings(matter, model, options);
    const Colours colours =
        read_colours(FrontMatter(document, options, "themeVariables"), style, options);
    const Font font = options.theme.base_font().with_size(settings.font_size);
    const Font section_font = options.theme.base_font()
                                  .with_size(settings.section_font_size)
                                  .with_weight(cplot::FontWeight::Bold);

    // The column of section names on the left.
    std::vector<Label> section_labels;
    double column = settings.left_padding.value_or(0.0);
    for (const GanttSection& section : model.sections) {
        const double wrap = settings.left_padding ? std::max(30.0, *settings.left_padding - 12.0)
                                                  : kSectionColumn;
        section_labels.push_back(make_label(section.name, {&options, kType, section.line},
                                            {section_font, wrap, LongWords::Break}, kFreeText));
        column = std::max(column, section_labels.back().width() + 12.0);
    }

    // The time axis. Its first label may reach further to the left than the
    // column does, which then moves the plot to the right.
    TimeScale scale = scale_of(model);
    const auto width_beside = [&](double left) {
        return settings.width ? std::max(100.0, *settings.width - left - settings.right_padding)
                              : kPlotWidth;
    };
    const auto label_reach = [&](const Axis& axis) {
        double reach = 0.0;
        for (const Tick& tick : axis.ticks())
            reach = std::max(reach, tick.label.width() / 2.0 - (scale.x(tick.time) - scale.left));
        return reach;
    };
    scale.left = kMargin + column;
    scale.width = width_beside(scale.left);
    std::optional<Axis> axis(std::in_place, model, settings, scale, font, options);
    if (const double reach = label_reach(*axis) + kClear; reach > scale.left) {
        scale.left = reach;
        scale.width = width_beside(scale.left);
    }
    std::vector<Band> bands = arrange(model, settings, scale, font, options);

    std::vector<Flag> flags;
    double lane_height = 0.0;
    for (std::size_t i = 0; i < model.tasks.size(); ++i) {
        const GanttTask& task = model.tasks[i];
        if (!task.vert) continue;
        flags.push_back({i, scale.x(task.start),
                         make_label(task.name, {&options, kType, task.line},
                                    {font, kSectionColumn, LongWords::Break}, kFreeText)});
        lane_height = std::max(lane_height, flags.back().label.height() + 2.0);
    }
    stack_flags(flags);
    std::size_t lanes = 0;
    for (const Flag& flag : flags) lanes = std::max(lanes, flag.lane + 1);

    // From top to bottom: axis, flags, rows, axis.
    const double axis_top = kMargin;
    const double grid_top = settings.top_axis ? axis_top + axis->height() + 4.0 : axis_top;
    const double flags_bottom = grid_top + static_cast<double>(lanes) * lane_height;
    const double rows_top = std::max(flags_bottom, settings.top_padding);
    double y = rows_top;
    const double band_padding = 3.0;
    for (Band& band : bands) {
        band.top = y;
        double rows = 0.0;
        for (const Row& row : band.rows) rows += row.height() + settings.bar_gap;
        if (band.rows.empty()) rows = settings.bar_height + settings.bar_gap;
        const double label =
            band.section < 0 ? 0.0 : section_labels[static_cast<std::size_t>(band.section)].height();
        band.height = std::max(rows, label) + 2.0 * band_padding;
        y += band.height;
    }
    if (bands.empty()) y += settings.bar_height;
    const double rows_bottom = y;
    const double labels_top = rows_bottom + 5.0;

    Canvas canvas;
    canvas.background = style.page;
    canvas.height = labels_top + axis->height() + kMargin;
    double right = scale.right() + settings.right_padding;

    // Background: sections, days off, the grid and the markers.
    for (const Band& band : bands) {
        if (band.section < 0) continue;
        const auto index = static_cast<std::size_t>(band.section);
        const Color fill = colours.bands[index % static_cast<std::size_t>(settings.section_styles)];
        if (fill.a > 0.0) {
            ShapeStyle shape;
            shape.fill = fill;
            canvas.rect({kMargin, band.top, scale.right() - kMargin, band.height}, shape);
        }
    }
    shade_excluded(canvas, model, scale, rows_top, rows_bottom, colours.excluded, options);
    ShapeStyle grid;
    grid.stroke = colours.grid;
    canvas.line({scale.left, rows_bottom}, {scale.right(), rows_bottom}, grid);
    for (const Tick& tick : axis->ticks()) {
        const double x = scale.x(tick.time);
        canvas.line({x, settings.top_axis ? grid_top : rows_top}, {x, rows_bottom + 3.0}, grid);
        if (tick.label.empty()) continue;
        tick.label.draw(canvas, {x, labels_top}, style.muted, HAlign::Center, VAlign::Top);
        if (settings.top_axis)
            tick.label.draw(canvas, {x, axis_top + axis->height()}, style.muted, HAlign::Center,
                            VAlign::Bottom);
        right = std::max(right, x + tick.label.width() / 2.0 + kClear);
    }
    std::vector<RectF> boxes(model.tasks.size());
    std::vector<RectF> link_boxes(model.tasks.size());
    std::vector<double> marker_lines;
    ShapeStyle marker;
    marker.stroke = colours.marker;
    marker.stroke_width = 2.0;
    for (const Flag& flag : flags) {
        const double top = flags_bottom - static_cast<double>(flag.lane + 1) * lane_height;
        canvas.line({flag.x, top}, {flag.x, rows_bottom}, marker);
        const Point anchor{flag.x + kClear, top + 1.0};
        flag.label.draw_masked(canvas, anchor, colours.text_outside, style.label_mask, HAlign::Left,
                               VAlign::Top);
        marker_lines.push_back(flag.x);
        boxes[flag.task] = {flag.x - 2.0, top, 4.0, rows_bottom - top};
        link_boxes[flag.task] = {flag.x - 2.0, top, kClear + 2.0 + flag.label.width(), lane_height};
        right = std::max(right, anchor.x + flag.label.width() + kClear);
    }
    std::sort(marker_lines.begin(), marker_lines.end());

    // The sections' names and their tasks.
    for (const Band& band : bands) {
        if (band.section >= 0)
            section_labels[static_cast<std::size_t>(band.section)].draw(
                canvas, {kMargin + 6.0, band.top + band.height / 2.0}, style.text, HAlign::Left,
                VAlign::Middle);
        double rows = 0.0;
        std::vector<double> middles;
        for (const Row& row : band.rows) {
            middles.push_back(rows + (row.height() + settings.bar_gap) / 2.0);
            rows += row.height() + settings.bar_gap;
        }
        const double first = band.top + (band.height - rows) / 2.0;
        for (const auto& [row, placed] : band.placed) {
            const GanttTask& task = model.tasks[placed.task];
            const double middle = first + middles[row];
            const double top = middle - settings.bar_height / 2.0;
            const double width = placed.bar.to - placed.bar.from;
            // A task that is active or done shows that in its fill and that
            // it is critical in its outline.
            ShapeStyle bar;
            bar.fill = task.active ? colours.active_fill
                       : task.done ? colours.done_fill
                       : task.crit ? colours.crit_fill
                                   : colours.task_fill;
            bar.stroke = task.crit     ? colours.crit_line
                         : task.active ? colours.active_line
                         : task.done   ? colours.done_line
                                       : colours.task_line;
            bar.stroke_width = task.crit && (task.active || task.done) ? 2.0 : 1.0;
            const RectF box{placed.bar.from, top, width, settings.bar_height};
            if (task.milestone) {
                const double centre = placed.bar.from + width / 2.0;
                canvas.polygon({{centre, top}, {placed.bar.to, middle},
                                {centre, top + settings.bar_height}, {placed.bar.from, middle}},
                               bar);
            } else {
                canvas.rounded_rect(box, std::min(3.0, width / 2.0), bar);
            }
            boxes[placed.task] = box;
            link_boxes[placed.task] = box;
            if (placed.label.empty()) continue;
            const Point anchor{placed.text.from, middle};
            const auto line = std::lower_bound(marker_lines.begin(), marker_lines.end(), placed.text.from);
            if (placed.inside)
                placed.label.draw(canvas, {(placed.text.from + placed.text.to) / 2.0, middle},
                                  text_on(*bar.fill));
            else if (line != marker_lines.end() && *line <= placed.text.to)
                placed.label.draw_masked(canvas, anchor, colours.text_outside, style.label_mask,
                                         HAlign::Left, VAlign::Middle);
            else
                placed.label.draw(canvas, anchor, colours.text_outside, HAlign::Left, VAlign::Middle);
            right = std::max(right, placed.text.to + kClear);
            const double from = std::min(box.x, placed.text.from);
            const double to = std::max(placed.bar.to, placed.text.to);
            const double height = std::max(settings.bar_height, placed.label.height());
            link_boxes[placed.task] = {from, middle - height / 2.0, to - from, height};
        }
    }
    canvas.width = right;

    // Where each task can be selected, and followed when it has a link.
    if (options.regions != nullptr)
        for (std::size_t i = 0; i < boxes.size(); ++i)
            options.regions->push_back({"#" + std::to_string(i), 0 /* HitRole::Node */, boxes[i]});
    for (const GanttLink& link : model.links)
        canvas.add_link(link_boxes[link.task], link.link.href, link.link.title, link.link.target);
    return canvas.bake();
}

} // namespace cdiagram::detail
