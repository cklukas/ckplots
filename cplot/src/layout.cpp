// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Layout engine: resolves scales and ticks, measures text, computes the
// plot area, and assembles the backend-independent scene. Deterministic:
// the same figure always produces the same scene. Supports subplot grids,
// a secondary y axis, and stacked bars.
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

#include <cworks/app_error.hpp>
#include <ckplots/math.hpp>

#include "cplot/draw.hpp"
#include "cplot/text.hpp"
#include "calendar_time.hpp"
#include "category_slots.hpp"
#include "decade.hpp"
#include "internal.hpp"
#include "label_layout.hpp"
#include "reach.hpp"
#include "text_block.hpp"

namespace cplot::detail {

namespace {

/// Register the filled marks a series just drew (`panel.marks` from `first`
/// on) as native hit targets with the series' identity, cut to the plot
/// exactly as the marks themselves are.
void add_series_hits(PanelLayers& panel, const Series& series,
                     const std::vector<SceneItem>& marks, std::size_t first,
                     const std::optional<RectF>& clip) {
    const std::uint64_t id = series.hit_id_value();
    if (id == 0) return;
    for (std::size_t index = first; index < marks.size(); ++index) {
        RectF box{};
        std::vector<Point> shape;
        if (const auto* rect = std::get_if<RectItem>(&marks[index])) {
            box = rect->rect;
        } else if (const auto* dot = std::get_if<CircleItem>(&marks[index])) {
            box = RectF{dot->center.x - dot->radius, dot->center.y - dot->radius,
                        dot->radius * 2.0, dot->radius * 2.0};
        } else if (const auto* sector = std::get_if<SectorItem>(&marks[index])) {
            shape = tessellate_sector(*sector);
        } else if (const auto* polygon = std::get_if<PolygonItem>(&marks[index])) {
            if (!polygon->style.fill) continue;
            shape = polygon->points;
        } else {
            continue;
        }
        if (!shape.empty()) {
            double left = shape.front().x, right = left, top = shape.front().y, bottom = top;
            for (const Point& p : shape) {
                left = std::min(left, p.x);
                right = std::max(right, p.x);
                top = std::min(top, p.y);
                bottom = std::max(bottom, p.y);
            }
            box = RectF{left, top, right - left, bottom - top};
        }
        if (clip) {
            const double left = std::max(box.x, clip->x);
            const double top = std::max(box.y, clip->y);
            const double right = std::min(box.x + box.w, clip->x + clip->w);
            const double bottom = std::min(box.y + box.h, clip->y + clip->h);
            if (!(right > left && bottom > top)) continue;
            box = RectF{left, top, right - left, bottom - top};
        }
        panel.hit_regions.push_back({box, id, std::move(shape)});
    }
}

struct Range {
    double lo = 0.0, hi = 1.0;
    bool valid = false;
    void include(double v) {
        if (!std::isfinite(v)) return;
        if (!valid) {
            lo = hi = v;
            valid = true;
            return;
        }
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
};

/// What the series and annotations of a panel put on one axis.
struct AxisData {
    Range all;        ///< everything the axis shows, the zero line of bars included
    Range on_log;     ///< what a logarithmic axis has to hold (Series::log_extent)
    void include(double v) {
        all.include(v);
        on_log.include(v);
    }
};

struct ResolvedAxes {
    Scale x;
    Scale y;
    Scale y2;
    Scale x2;
    TickSet x_ticks;
    TickSet y_ticks;
    TickSet y2_ticks;
    TickSet x2_ticks;
    /// The bands of the category axes each series of the panel uses, in the
    /// panel's series order (empty for a hidden or a numeric series).
    std::vector<SeriesSlots> slots;
    bool has_y2 = false;
    bool has_x2 = false;
};

/// Panel framing: the margins between cell and plot area, plus the
/// x-label rotation decision (which feeds the bottom margin).
struct PanelFrame {
    double left = 0.0;
    double right = 0.0;
    double top = 0.0;
    double bottom = 0.0;
    bool rotate_x_labels = false;
};

/// Per-panel build options for subplot grids with shared axes.
struct PanelOptions {
    const AxisDomains* shared = nullptr;
    const PanelFrame* frame = nullptr; ///< externally aligned margins
    bool suppress_x_text = false; ///< shared x: tick/axis labels only on the bottom row
    bool suppress_y_text = false; ///< shared y: tick/axis labels only on the left column
    std::vector<std::string>* unplaced = nullptr; ///< takes the labels without room
};

bool is_logarithmic(ScaleKind kind) {
    return kind == ScaleKind::Log10 || kind == ScaleKind::Log2 || kind == ScaleKind::Ln;
}

/// The scale of a logarithmic axis. All three bases follow one rule: data at
/// or below zero has no place on the axis and is refused, whether or not an
/// explicit range would have hidden it.
Scale make_logarithmic(const Axis& axis, const AxisData& data) {
    const ScaleKind kind = axis.scale_kind();
    const double base = kind == ScaleKind::Log10 ? 10.0 : kind == ScaleKind::Log2 ? 2.0 : kEuler;
    if (data.on_log.valid && !(data.on_log.lo > 0.0)) throw_not_positive(data.on_log.lo);
    double lo = data.on_log.valid ? data.on_log.lo : 1.0;
    double hi = data.on_log.valid ? data.on_log.hi : base;
    if (axis.explicit_range()) {
        lo = axis.explicit_range()->first;
        hi = axis.explicit_range()->second;
        if (!(lo > 0.0) || !(hi > 0.0))
            throw Error(cworks::validation_failed(
                "log axis: the range must be positive, got " + format_value(lo) + " to " +
                format_value(hi)));
        if (lo == hi) {
            lo /= base;
            hi *= base;
        }
    } else {
        // Snap the domain onto whole powers of the base. Which one a bound
        // falls in is a discrete decision — it fixes how many powers the axis
        // carries — so it is decided by comparison against their exact values,
        // not by flooring a logarithm (decade.hpp).
        const double smallest = lo;
        lo = decade_value(decade_floor(lo, base), base);
        hi = decade_value(decade_ceil(hi, base), base);
        if (lo == hi) hi = lo * base;
        // A bar starts at the end of the axis. One whose value lies there too,
        // or just above, would have no height: give it part of a power below.
        const bool from_axis_end = data.all.valid && data.all.lo < smallest;
        if (from_axis_end && smallest < lo * ckplots::math::pow(base, 0.15)) lo /= base;
    }
    switch (kind) {
    case ScaleKind::Log2: return Scale::log2(lo, hi);
    case ScaleKind::Ln: return Scale::ln(lo, hi);
    default: return Scale::log10(lo, hi);
    }
}

Scale make_numeric(const Axis& axis, const AxisData& data) {
    double lo = data.all.valid ? data.all.lo : 0.0;
    double hi = data.all.valid ? data.all.hi : 1.0;
    const auto& range = axis.explicit_range();
    if (range) {
        lo = range->first;
        hi = range->second;
        if (!std::isfinite(lo) || !std::isfinite(hi))
            throw Error(cworks::validation_failed(
                "axis: the ends of a range must be finite numbers"));
    }
    for (const double v : {lo, hi, data.all.valid ? data.all.lo : 0.0,
                           data.all.valid ? data.all.hi : 0.0})
        check_drawable({&v, 1}, "axis");
    if (is_logarithmic(axis.scale_kind())) return make_logarithmic(axis, data);
    // A range() whose ends are one number is a wish for that value in the
    // middle, and is widened like data that is constant.
    const bool ranged = range && lo != hi;
    if (ranged) check_range(lo, hi, "axis");
    switch (axis.scale_kind()) {
    case ScaleKind::Symlog: {
        // Symlog admits negatives and zero; do NOT clamp lo > 0.
        const double threshold = axis.symlog_linthresh();
        if (!std::isfinite(threshold) || !(threshold > 0.0))
            throw Error(cworks::validation_failed(
                "symlog axis: linthresh must be a positive number"));
        if (!ranged) std::tie(lo, hi) = widened_when_constant(lo, hi);
        if (range) return Scale::symlog(lo, hi, threshold);
        // The margin is a share of the axis' length, not of the span in data
        // units: 2 % of a million would be several powers of ten below zero.
        Scale scale = Scale::symlog(lo, hi, threshold);
        scale.set_pixel_range(0.0, 1.0);
        return Scale::symlog(scale.unmap(-0.02), scale.unmap(1.02), threshold);
    }
    case ScaleKind::DateTime: {
        for (const double v : {lo, hi})
            if (v < kMinTimestamp || v > kMaxTimestamp)
                throw Error(cworks::validation_failed(
                    "date axis: the timestamp " + format_value(v) +
                    " is outside the years -9999 to 9999 (timestamps are seconds since 1970)"));
        if (hi == lo) {
            lo -= 3600.0;
            hi += 3600.0;
        } else if (!range) {
            const double margin = (hi - lo) * 0.02;
            lo -= margin;
            hi += margin;
        }
        return Scale::datetime(std::max(lo, kMinTimestamp), std::min(hi, kMaxTimestamp));
    }
    case ScaleKind::Custom: {
        if (!ranged) {
            const NiceRange nice = nice_range(lo, hi, axis.tick_count_target());
            lo = nice.lo;
            hi = nice.hi;
        }
        Scale scale = Scale::transform(axis.custom_scale_name(), lo, hi);
        for (const double v : {lo, hi, data.all.valid ? data.all.lo : lo,
                               data.all.valid ? data.all.hi : hi})
            if (!scale.has_position(v))
                throw Error(cworks::validation_failed(
                    "custom scale '" + axis.custom_scale_name() + "' is not defined at " +
                    format_value(v) + "; set a range() it is defined on"));
        return scale;
    }
    default: {
        if (ranged) return Scale::linear(lo, hi);
        const NiceRange nice = nice_range(lo, hi, axis.tick_count_target());
        // The ticks stay on the nice bounds; only the frame (the pixel
        // mapping domain) is widened, so data/error extremes that reach a
        // nice bound are not drawn flush on the frame — where the series
        // clip shaves marks that sit on the boundary (e.g. an error-bar
        // cap). The frame is only ever extended outward (a chart with slack
        // is unchanged) and never crosses zero, so bar/area baselines stay
        // anchored at 0. Ticks are generated over the nice bounds via
        // set_tick_domain, so tick count, step, and labels are unchanged.
        double frame_lo = nice.lo, frame_hi = nice.hi;
        if (data.all.valid && !range) {
            const double pad = (nice.hi - nice.lo) * 0.03;
            frame_lo = std::min(nice.lo, data.all.lo - pad);
            frame_hi = std::max(nice.hi, data.all.hi + pad);
            if (nice.lo >= 0.0 && frame_lo < 0.0) frame_lo = 0.0;
            if (nice.hi <= 0.0 && frame_hi > 0.0) frame_hi = 0.0;
        }
        Scale s = Scale::linear(frame_lo, frame_hi);
        s.set_tick_domain(nice.lo, nice.hi);
        return s;
    }
    }
}

TickSet make_ticks(const Axis& axis, const Scale& scale) {
    TickSet set;
    if (!axis.fixed_ticks().empty()) {
        const std::string& f = axis.tick_format_text();
        // A tick stands on the axis or not at all: one outside its range would
        // be drawn beside the plot.
        const auto [lo, hi] = std::minmax({scale.domain_lo(), scale.domain_hi()});
        const double slack = (hi - lo) * 1e-9;
        std::vector<double> places;
        for (double v : axis.fixed_ticks())
            if (scale.has_position(v) && v >= lo - slack && v <= hi + slack) places.push_back(v);
        const std::vector<std::string> plain = value_labels(places);
        for (std::size_t i = 0; i < places.size(); ++i) {
            std::string label;
            if (scale.kind() == ScaleKind::DateTime)
                label = format_datetime(places[i], f.empty() ? "%Y-%m-%d" : f);
            else
                label = f.empty() ? plain[i] : format_with(f, places[i]);
            set.ticks.push_back({places[i], std::move(label), false});
        }
    } else {
        set = scale.ticks(axis.tick_count_target(), axis.tick_format_text(),
                          axis.minor_ticks_enabled());
    }
    if (axis.absolute_labels_enabled()) {
        // Drop the sign from the finished label rather than re-formatting
        // |value|: the text stays byte-identical to its positive twin under
        // every format path (default, printf, "%g" fallbacks).
        for (auto& t : set.ticks) {
            if (t.value < 0.0 && !t.label.empty() && t.label.front() == '-')
                t.label.erase(0, 1);
        }
    }
    return set;
}

// Automatic scalar labels must fit the actual panel, including reversed
// axes. Retain regularly spaced original labels and both endpoints where
// possible; tick marks, grids and domains still use the complete TickSet.
// Explicit ticks and category names express author intent and stay intact.
/// Which of the names on a category axis are written: all, or every so many
/// where the text of neighbours that are `pitch` pixels apart would lie on each
/// other. `turned` is for names at an angle under a horizontal axis.
std::vector<bool> category_label_mask(std::size_t count, double pitch, const Font& font,
                                      bool turned) {
    // Rows may be as close as in a text without leading. Turned names are
    // parallel lines, of which the height of the letters counts.
    constexpr double kSine = 0.57357644; // of the angle of 35 degrees
    const double needed = turned ? (font.size * 0.72 + 0.5) / kSine : font.size;
    const double every = pitch > 0.0 ? std::ceil(needed / pitch - 1e-9) : 1.0;
    const auto stride = static_cast<std::size_t>(std::clamp(every, 1.0, 1e9));
    std::vector<bool> mask(count, false);
    for (std::size_t i = 0; i < count; i += stride) mask[i] = true;
    return mask;
}

std::vector<bool> vertical_tick_label_mask(const Axis& axis, const Scale& scale,
                                           const TickSet& ticks, const Font& font,
                                           const TextMeasurer& tm) {
    const std::size_t count = ticks.ticks.size();
    std::vector<bool> mask(count, true);
    if (scale.kind() == ScaleKind::Category)
        return category_label_mask(count, scale.band_width(), font, false);
    if (count < 2 || !axis.fixed_ticks().empty()) return mask;
    std::vector<RectF> bounds;
    bounds.reserve(count);
    for (const auto& tick : ticks.ticks) {
        TextItem label;
        label.pos = {0.0, scale.map(tick.value)};
        label.text = tick.label;
        label.font = font;
        label.valign = VAlign::Middle;
        bounds.push_back(text_bounds(label, tm));
    }
    constexpr double gap = 2.0; // points between measured text boxes
    for (std::size_t stride = 1; stride < count; ++stride) {
        std::fill(mask.begin(), mask.end(), false);
        std::vector<RectF> selected;
        for (std::size_t i = 0; i < count; i += stride) {
            mask[i] = true;
            selected.push_back(bounds[i]);
        }
        if (!mask.back()) {
            mask.back() = true;
            selected.push_back(bounds.back());
        }
        std::sort(selected.begin(), selected.end(),
                  [](const RectF& a, const RectF& b) { return a.y < b.y; });
        bool fits = true;
        for (std::size_t i = 1; i < selected.size(); ++i) {
            if (selected[i - 1].y + selected[i - 1].h + gap > selected[i].y) {
                fits = false;
                break;
            }
        }
        if (fits) return mask;
    }
    // Even the endpoints overlap in a tiny panel: show one representative
    // value rather than an unreadable stack. A larger render recalculates it.
    std::fill(mask.begin(), mask.end(), false);
    mask[count / 2] = true;
    return mask;
}

/// Coordinate system shared by all visible series of a panel.
/// Mixing incompatible systems is rejected with a clear error.
const char* coordinate_system_name(CoordinateSystem cs) {
    switch (cs) {
    case CoordinateSystem::PartToWhole: return "pie/doughnut";
    case CoordinateSystem::Radar: return "radar";
    case CoordinateSystem::Polar: return "polar";
    default: return "cartesian";
    }
}

CoordinateSystem panel_coordinate_system(const Axes& axes) {
    CoordinateSystem cs = CoordinateSystem::Cartesian;
    bool any = false;
    for (const auto& s : axes.series_list()) {
        if (!s->is_visible()) continue;
        const CoordinateSystem c = s->coordinate_system();
        if (!any) {
            cs = c;
            any = true;
        } else if (c != cs) {
            throw Error(cworks::validation_failed(std::string("cannot mix ") +
                coordinate_system_name(cs) + " and " + coordinate_system_name(c) +
                " series in one axes panel"));
        }
    }
    if (cs != CoordinateSystem::Cartesian && !axes.annotations().empty()) {
        throw Error(cworks::validation_failed(std::string("annotations are not supported on ") +
            coordinate_system_name(cs) + " axes"));
    }
    return cs;
}

/// Validate stacked area series in a panel: consistent mode, identical
/// finite x coordinates. Returns the stacked area series in order.
std::vector<const AreaSeries*> stacked_area_series(const Axes& axes) {
    std::vector<const AreaSeries*> stacked;
    bool any_percent = false, any_plain = false;
    for (const auto& s : axes.series_list()) {
        if (!s->is_visible()) continue;
        const auto* area = dynamic_cast<const AreaSeries*>(s.get());
        if (!area || !area->is_stacked()) continue;
        (area->is_percent_stacked() ? any_percent : any_plain) = true;
        for (double v : area->x_data()) {
            if (!std::isfinite(v))
                throw Error(cworks::validation_failed(
                    "stacked area series requires finite x values"));
        }
        for (double v : area->y_data()) {
            if (!std::isfinite(v))
                throw Error(cworks::validation_failed(
                    "stacked area series requires finite y values "
                    "(use missing: zero or clean the data)"));
        }
        if (!stacked.empty() && area->x_data() != stacked.front()->x_data()) {
            throw Error(cworks::validation_failed(
                "stacked area series must share identical x coordinates"));
        }
        stacked.push_back(area);
    }
    if (any_percent && any_plain) {
        throw Error(cworks::validation_failed(
            "cannot mix stacked and 100% stacked area series in one axes"));
    }
    if (any_percent) {
        for (const AreaSeries* area : stacked) {
            if (!area->y_error_data().empty())
                throw Error(cworks::validation_failed(
                    "error bars are not supported on 100% stacked areas: the axis shows "
                    "each series' share of the total, not the unit its error amounts are "
                    "measured in"));
            for (double v : area->y_data()) {
                if (v < 0.0)
                    throw Error(cworks::validation_failed(
                        "100% stacked area requires non-negative values"));
            }
        }
    }
    return stacked;
}

/// Per-point totals across stacked area series (for percent normalization).
std::vector<double> stacked_area_totals(const std::vector<const AreaSeries*>& stacked) {
    std::vector<double> totals;
    for (const AreaSeries* area : stacked) {
        const auto& ys = area->y_data();
        if (totals.size() < ys.size()) totals.resize(ys.size(), 0.0);
        for (std::size_t i = 0; i < ys.size(); ++i) totals[i] += ys[i];
    }
    return totals;
}

/// The band of a bar series' row, on whichever axis holds its categories.
std::size_t bar_slot(const BarSeries& bar, const SeriesSlots& slots, std::size_t row) {
    const std::vector<std::size_t>& own = bar.is_horizontal() ? slots.y : slots.x;
    return row < own.size() ? own[row] : row;
}

/// Add up stacked values by band, growing the sums as far as needed.
double& stack_sum(std::vector<double>& sums, std::size_t slot) {
    if (sums.size() <= slot) sums.resize(slot + 1, 0.0);
    return sums[slot];
}

/// Validate stacked bar series (consistent percent mode) and return the
/// totals of each band for 100% stacks. Returns true when percent mode.
bool stacked_bar_percent_mode(const Axes& axes, const std::vector<SeriesSlots>& slots,
                              std::vector<double>& totals) {
    bool any_percent = false, any_plain = false;
    totals.clear();
    for (std::size_t n = 0; n < axes.series_list().size(); ++n) {
        const Series& s = *axes.series_list()[n];
        if (!s.is_visible()) continue;
        const auto* bar = dynamic_cast<const BarSeries*>(&s);
        if (!bar || !bar->is_stacked()) continue;
        (bar->is_percent_stacked() ? any_percent : any_plain) = true;
        const auto& vals = bar->values();
        for (std::size_t i = 0; i < vals.size(); ++i) {
            if (std::isfinite(vals[i])) stack_sum(totals, bar_slot(*bar, slots[n], i)) += vals[i];
        }
    }
    if (any_percent && any_plain) {
        throw Error(cworks::validation_failed(
            "cannot mix stacked and 100% stacked bar series in one axes"));
    }
    if (any_percent) {
        for (const auto& s : axes.series_list()) {
            if (!s->is_visible()) continue;
            const auto* bar = dynamic_cast<const BarSeries*>(s.get());
            if (!bar || !bar->is_percent_stacked()) continue;
            if (!bar->value_error_data().empty())
                throw Error(cworks::validation_failed(
                    "error bars are not supported on 100% stacked bars: the axis shows "
                    "each segment's share of the category total, not the unit its error "
                    "amounts are measured in"));
            for (double v : bar->values()) {
                if (std::isfinite(v) && v < 0.0)
                    throw Error(cworks::validation_failed(
                        "100% stacked bars require non-negative values"));
            }
        }
    }
    return any_percent;
}

/// Decide scale kinds and ranges from axis config plus series data.
/// Also computes stacked-bar totals for correct value-axis ranges.
ResolvedAxes resolve_scales(const Axes& axes, const AxisDomains* shared = nullptr) {
    const auto& series = axes.series_list();

    bool cat_x = false, cat_y = false;
    bool has_xy_category_series = false;
    ResolvedAxes r;
    r.slots.resize(series.size());
    // The axis owns its categories: those the author listed, then those the
    // series bring along, each series' rows finding their bands by name.
    CategoryAxis x_categories(axes.x_axis().category_order());
    CategoryAxis y_categories(axes.y_axis().category_order());
    for (std::size_t n = 0; n < series.size(); ++n) {
        const Series& s = *series[n];
        if (!s.is_visible()) continue;
        // A category-x series bound to x2 is incoherent: x2 is always a
        // numeric scale, and its categories would fold into the primary x.
        // The same goes for categories along y on a secondary y axis.
        if (s.uses_x2() && s.wants_category_x()) {
            throw Error(cworks::validation_failed(
                "axis: x2 requires a numeric-x series; this series uses a category x axis"));
        }
        if (s.uses_y2() && s.wants_category_y()) {
            throw Error(cworks::validation_failed(
                "axis: y2 requires a numeric-y series; this series uses a category y axis"));
        }
        if (s.wants_category_x()) {
            cat_x = true;
            r.slots[n].x = x_categories.place(s.x_category_names());
        }
        if (s.wants_category_y()) {
            cat_y = true;
            r.slots[n].y = y_categories.place(s.y_category_names());
        }
        if (s.wants_category_x() && s.wants_category_y()) has_xy_category_series = true;
    }
    if (cat_x && cat_y && !has_xy_category_series) {
        throw Error(cworks::validation_failed(
            "cannot mix vertical and horizontal bar series in one axes"));
    }

    const auto needs_categories = [&](const Axis& axis, bool used, const char* which) {
        if (axis.category_order().empty() || used) return;
        if (std::any_of(series.begin(), series.end(), [](const auto& s) { return s->is_visible(); }))
            throw Error(cworks::validation_failed(
                std::string("axis: categories() on the ") + which +
                " axis needs a series that has categories there"));
    };
    needs_categories(axes.x_axis(), cat_x, "x");
    needs_categories(axes.y_axis(), cat_y, "y");

    AxisData x_range, y_range, y2_range, x2_range;
    bool any_y2 = false;
    bool any_x2 = false;

    // Stacked area series: the y range covers cumulative totals, not the
    // individual series values.
    const std::vector<const AreaSeries*> stacked_areas = stacked_area_series(axes);
    if (!stacked_areas.empty()) {
        const bool percent = stacked_areas.front()->is_percent_stacked();
        for (double v : stacked_areas.front()->x_data()) x_range.include(v);
        y_range.all.include(0.0);
        if (percent) {
            y_range.include(100.0);
        } else {
            // Accumulate in stacking order so each series' error whiskers
            // widen the range at its own top boundary.
            std::vector<double> pos, neg;
            for (const AreaSeries* area : stacked_areas) {
                const auto& ys = area->y_data();
                if (pos.size() < ys.size()) {
                    pos.resize(ys.size(), 0.0);
                    neg.resize(ys.size(), 0.0);
                }
                const ErrorDeltas err = area->y_error_deltas();
                for (std::size_t i = 0; i < ys.size(); ++i) {
                    double& acc = ys[i] >= 0.0 ? pos[i] : neg[i];
                    acc += ys[i];
                    y_range.on_log.include(acc);
                    if (err.has(i)) {
                        y_range.include(acc + err.hi(i));
                        y_range.all.include(acc - err.lo(i));
                    }
                }
            }
            for (double v : pos) y_range.all.include(v);
            for (double v : neg) y_range.all.include(v);
        }
    }

    // Stacked totals per band (positive and negative separately), and the
    // reach of each segment's error whisker at its outer end.
    std::vector<double> stack_pos, stack_neg, stack_err_reach;
    Range stack_values; // every segment's outer end
    bool any_stacked = false, stacked_horizontal = false;

    for (std::size_t n = 0; n < series.size(); ++n) {
        const Series* s = series[n].get();
        if (!s->is_visible()) continue;
        const auto* stacked_area = dynamic_cast<const AreaSeries*>(s);
        if (stacked_area && stacked_area->is_stacked()) continue; // handled above
        const auto* bar = dynamic_cast<const BarSeries*>(s);
        if (bar && bar->is_stacked()) {
            any_stacked = true;
            stacked_horizontal = bar->is_horizontal();
            const auto& vals = bar->values();
            const ErrorDeltas err = bar->value_error_deltas();
            for (std::size_t i = 0; i < vals.size(); ++i) {
                if (!std::isfinite(vals[i])) continue;
                double& acc = stack_sum(vals[i] >= 0 ? stack_pos : stack_neg,
                                        bar_slot(*bar, r.slots[n], i));
                acc += vals[i];
                if (vals[i] != 0.0) stack_values.include(acc);
                if (err.has(i)) {
                    stack_err_reach.push_back(acc + err.hi(i));
                    stack_err_reach.push_back(acc - err.lo(i));
                }
            }
            continue; // extent handled via totals below
        }
        AxisData& xr = s->uses_x2() ? (any_x2 = true, x2_range) : x_range;
        AxisData& yr = s->uses_y2() ? (any_y2 = true, y2_range) : y_range;
        if (const Extent e = s->extent(); e.valid) {
            xr.all.include(e.x_lo);
            xr.all.include(e.x_hi);
            yr.all.include(e.y_lo);
            yr.all.include(e.y_hi);
        }
        if (const Extent e = s->log_extent(); e.valid) {
            xr.on_log.include(e.x_lo);
            xr.on_log.include(e.x_hi);
            yr.on_log.include(e.y_lo);
            yr.on_log.include(e.y_hi);
        }
    }
    for (const auto& a : axes.annotations()) {
        switch (a.kind) {
        case AnnotationKind::HLine:
            y_range.include(a.a);
            break;
        case AnnotationKind::VLine:
            x_range.include(a.a);
            break;
        case AnnotationKind::SpanX:
            x_range.include(a.a);
            x_range.include(a.b);
            break;
        case AnnotationKind::SpanY:
            y_range.include(a.a);
            y_range.include(a.b);
            break;
        case AnnotationKind::Text:
        case AnnotationKind::Callout:
            x_range.include(a.a);
            y_range.include(a.b);
            break;
        case AnnotationKind::Arrow:
            x_range.include(a.a);
            x_range.include(a.c);
            y_range.include(a.b);
            y_range.include(a.d);
            break;
        case AnnotationKind::SigBracket:
            // Keep the bracket (and room for its label) inside the panel.
            x_range.include(a.a);
            x_range.include(a.c);
            y_range.include(a.b);
            break;
        }
    }
    if (any_stacked) {
        AxisData& vr = stacked_horizontal ? x_range : y_range;
        vr.all.include(0.0);
        std::vector<double> bar_totals;
        if (stacked_bar_percent_mode(axes, r.slots, bar_totals)) {
            vr.include(100.0);
        } else {
            for (double v : stack_pos) vr.all.include(v);
            for (double v : stack_neg) vr.all.include(v);
            for (double v : stack_err_reach) {
                vr.all.include(v);
                if (v > 0.0) vr.on_log.include(v);
            }
            if (stack_values.valid) {
                vr.on_log.include(stack_values.lo);
                vr.on_log.include(stack_values.hi);
            }
        }
    }

    // A mirrored magnitude x scale (unjoined population pyramid): nice
    // ticks are chosen over [0, magnitude] and mirrored onto both sides.
    bool mirrored_x = false;
    for (const auto& s : series) {
        if (s->is_visible() && s->wants_mirrored_value_axis()) mirrored_x = true;
    }

    r.has_y2 = any_y2;
    r.has_x2 = any_x2;
    if (cat_x || !axes.x_axis().category_order().empty()) {
        r.x = Scale::category(x_categories.names());
    } else if (mirrored_x) {
        double magnitude = std::max(std::abs(x_range.all.lo), std::abs(x_range.all.hi));
        if (axes.x_axis().explicit_range()) {
            const auto& er = *axes.x_axis().explicit_range();
            magnitude = std::max(std::abs(er.first), std::abs(er.second));
        } else {
            magnitude = nice_range(0.0, magnitude, axes.x_axis().tick_count_target()).hi;
        }
        r.x = Scale::mirrored(magnitude);
    } else {
        r.x = make_numeric(axes.x_axis(), x_range);
    }
    // Not one conditional expression: when make_numeric refuses the values, Apple's
    // Clang 21 with -O1 -fsanitize=address destroys the names it never made.
    if (cat_y || !axes.y_axis().category_order().empty()) {
        r.y = Scale::category(y_categories.names());
    } else {
        r.y = make_numeric(axes.y_axis(), y_range);
    }
    if (any_y2) r.y2 = make_numeric(axes.y2_axis(), y2_range);
    // The secondary (top) x axis is always numeric and, like y2, is never
    // overridden by AxisDomains.
    if (any_x2) r.x2 = make_numeric(axes.x2_axis(), x2_range);
    // Shared subplot axes replace the panel-local domain wholesale;
    // the panel keeps its own tick settings (format, count, minor).
    if (shared && shared->x) r.x = *shared->x;
    if (shared && shared->y) r.y = *shared->y;
    if (shared && (shared->x || shared->y)) {
        for (std::size_t n = 0; n < series.size(); ++n) {
            if (!series[n]->is_visible()) continue;
            check_places(*series[n], series[n]->uses_x2() ? r.x2 : r.x,
                         series[n]->uses_y2() ? r.y2 : r.y);
            r.slots[n] = slots_on(*series[n], r.x, r.y);
        }
    }
    r.x_ticks = r.x.kind() == ScaleKind::Category ? r.x.ticks(0, "", false)
                                                  : make_ticks(axes.x_axis(), r.x);
    r.y_ticks = r.y.kind() == ScaleKind::Category ? r.y.ticks(0, "", false)
                                                  : make_ticks(axes.y_axis(), r.y);
    if (any_y2) r.y2_ticks = make_ticks(axes.y2_axis(), r.y2);
    if (any_x2) r.x2_ticks = make_ticks(axes.x2_axis(), r.x2);
    return r;
}

/// A stroke-only style. `cap`/`join` default to SVG's initial values;
/// the rounded variant is what line-like marks (legend swatches, label
/// leaders) want so their ends do not read as clipped.
ShapeStyle stroke_style(Color c, double w, LineCap cap = LineCap::Butt,
                        LineJoin join = LineJoin::Miter) {
    ShapeStyle s;
    s.stroke = c;
    s.stroke_width = w;
    s.cap = cap;
    s.join = join;
    return s;
}

// -- outside-legend sizing shared by reservation and rendering -----------
//
// Constants and helpers below are used both when compute_frame (or a
// simple panel's plot-rect setup) reserves space for a Top/Bottom/Left/
// Right legend and when append_legend actually draws it. They must
// agree exactly, so both call the same functions rather than duplicating
// the arithmetic.
constexpr double kLegendSwatchW = 22.0;
constexpr double kLegendPadIn = 9.0;
constexpr double kLegendSwatchGap = 8.0;
constexpr double kLegendItemGap = 18.0;   // gap between items sharing a row (Top/Bottom)
constexpr double kLegendLineGap = 6.0;    // gap between wrapped rows or columns
constexpr double kLegendOutsideGap = 10.0; // gap between the plot edge and an outside legend

// -- labeled (callout) legend for pie/doughnut --------------------------------
// Deterministic leader-line geometry for LegendPosition::Labeled. A slice's
// leader runs a short radial stub past its arc, then a straight connector to a
// per-side label column; the text sits a small gap beyond the column. See
// append_pie_callouts for the two-pass vertical declutter.
constexpr double kLabeledStub = 10.0;         // radial stub past the outer arc
constexpr double kLabeledConnector = 20.0;    // run from the stub to the label column
constexpr double kLabeledTextGap = 5.0;       // column -> text gap
constexpr double kLabeledLineGap = 4.0;       // extra vertical pitch between labels
constexpr double kMinLabeledSliceAngleDeg = 8.0; // below this smallest span, fall back

/// Per-entry measurements shared by every legend layout decision. All
/// entries share one box size (the widest and the tallest label), so layout
/// below is a closed-form grid computation, not iterative packing.
struct LegendMetrics {
    std::vector<TextBlock> labels;
    double text_w = 0.0;
    double entry_h = 0.0;
    double note_w = 0.0; ///< the width the line on left-out entries needs
};

/// The last line of a legend that has no room for `missing` of its entries.
std::string legend_note(std::size_t missing) { return "+ " + std::to_string(missing) + " more"; }

/// Measure the entries with their labels in lines of at most `max_text_w`.
LegendMetrics measure_legend(const std::vector<LegendItemInfo>& entries, double max_text_w,
                             const Theme& theme, const TextMeasurer& tm) {
    LegendMetrics m;
    m.labels.reserve(entries.size());
    const Font legend_font = theme.legend_font();
    for (const auto& e : entries) {
        const Font entry_font = e.bold ? legend_font.with_weight(FontWeight::Bold) : legend_font;
        TextBlock label = fit_text(e.label, entry_font, max_text_w, kLegendLines, tm);
        if (label.empty()) label.height = tm.measure("", entry_font).height;
        m.text_w = std::max(m.text_w, label.width);
        m.entry_h = std::max(m.entry_h, label.height + 6.0);
        m.labels.push_back(std::move(label));
    }
    m.note_w = tm.measure(legend_note(entries.size()), legend_font).width;
    return m;
}

double legend_column_width(const LegendMetrics& m) {
    return kLegendPadIn * 2.0 + kLegendSwatchW + kLegendSwatchGap + m.text_w;
}

/// Deterministic uniform-pitch wrap layout for an outside legend: `n`
/// entries are placed row-major (Top/Bottom, wrapping into more rows once
/// a row would exceed `available_cross` in width) or column-major
/// (Left/Right, wrapping into more columns once a column would exceed
/// `available_cross` in height). `items_per_line` is items-per-row for
/// horizontal, rows-per-column for vertical; `line_count` is the number
/// of rows (horizontal) or columns (vertical) that results.
struct LegendGrid {
    std::size_t items_per_line = 0;
    std::size_t line_count = 0;
    double total_w = 0.0; ///< meaningful for vertical (Left/Right) layouts
    double total_h = 0.0; ///< meaningful for horizontal (Top/Bottom) layouts
};

LegendGrid layout_legend_grid(const LegendMetrics& m, std::size_t n, double available_cross,
                              bool horizontal) {
    LegendGrid g;
    if (n == 0) return g;
    if (horizontal) {
        const double item_w = kLegendSwatchW + kLegendSwatchGap + m.text_w;
        const double usable = std::max(item_w, available_cross - kLegendPadIn * 2.0);
        g.items_per_line = std::max<std::size_t>(
            1, static_cast<std::size_t>(
                   std::floor((usable + kLegendItemGap) / (item_w + kLegendItemGap))));
        g.line_count = (n + g.items_per_line - 1) / g.items_per_line;
        g.total_h = kLegendPadIn * 2.0 + m.entry_h * static_cast<double>(g.line_count) +
                    kLegendLineGap * static_cast<double>(g.line_count - 1);
    } else {
        const double usable = std::max(m.entry_h, available_cross - kLegendPadIn * 2.0);
        g.items_per_line =
            std::max<std::size_t>(1, static_cast<std::size_t>(std::floor(usable / m.entry_h)));
        g.line_count = (n + g.items_per_line - 1) / g.items_per_line;
        const double col_w = legend_column_width(m);
        g.total_w = col_w * static_cast<double>(g.line_count) +
                    kLegendLineGap * static_cast<double>(g.line_count - 1);
    }
    return g;
}

bool is_outside_legend(LegendPosition lp) {
    return lp == LegendPosition::Top || lp == LegendPosition::Bottom ||
           lp == LegendPosition::Left || lp == LegendPosition::Right;
}

/// How much of a panel a legend may take. An inside legend larger than this
/// would hide the plot it explains, so it goes outside; an outside one lists
/// as many entries as fit and says how many are left out.
constexpr double kLegendMaxShare = 0.5;

/// The widest a legend label may be on one line in this panel.
double legend_text_room(LegendPosition lp, const RectF& cell, const Theme& theme) {
    const double decoration = 2.0 * kLegendPadIn + kLegendSwatchW + kLegendSwatchGap;
    // Inside, a legend takes nothing from the plot, so its labels wrap no sooner
    // than it would have to go outside.
    if (!is_outside_legend(lp)) return std::max(20.0, cell.w * kLegendMaxShare - decoration);
    const double inner = std::max(10.0, cell.w - 2.0 * theme.padding);
    const bool row = lp == LegendPosition::Top || lp == LegendPosition::Bottom;
    return std::max(20.0, inner * (row ? 0.8 : 0.4) - decoration);
}

/// What the legend of a panel comes to. Decided once per panel from the panel's
/// cell, so that the space reserved and the legend drawn always agree.
struct LegendPlan {
    LegendPosition position = LegendPosition::None;
    LegendMetrics metrics;
};

struct InsideLegendBox {
    double w = 0.0;
    double h = 0.0;
};

/// Uniform box size for an inside-corner legend: all four corners share
/// one box (only the anchor differs), so this is computed once and reused
/// by both the collision test and the draw.
InsideLegendBox inside_legend_box_size(const LegendMetrics& m, std::size_t entry_count) {
    InsideLegendBox box;
    box.w = legend_column_width(m);
    box.h = kLegendPadIn * 2.0 + m.entry_h * static_cast<double>(entry_count) -
           (m.entry_h > 0 ? 6.0 : 0.0) + 2.0;
    return box;
}

/// Resolve the position asked for and measure the labels.
///
/// Auto becomes the top-right corner. An inside legend that would cover more
/// than kLegendMaxShare of the cell, in either direction, moves to the right
/// of the plot. Labeled is the pie's own and has no legend here.
LegendPlan plan_legend(LegendPosition asked, const std::vector<LegendItemInfo>& entries,
                       const RectF& cell, const Theme& theme, const TextMeasurer& tm) {
    LegendPlan plan;
    if (entries.empty() || asked == LegendPosition::None || asked == LegendPosition::Labeled)
        return plan;
    plan.position = asked == LegendPosition::Auto ? LegendPosition::TopRight : asked;
    plan.metrics = measure_legend(entries, legend_text_room(plan.position, cell, theme), theme, tm);
    if (is_outside_legend(plan.position)) return plan;
    const InsideLegendBox box = inside_legend_box_size(plan.metrics, entries.size());
    if (box.w > cell.w * kLegendMaxShare || box.h > cell.h * (kLegendMaxShare + 0.2))
        plan.position = LegendPosition::Right;
    return plan;
}

/// The most entries of `count` a legend outside the plot has room for: as many
/// whole rows or columns as fit into kLegendMaxShare of the cell. When some are
/// left out the columns are made wide enough for the line that says so.
std::size_t legend_capacity(LegendPlan& plan, std::size_t count, double available_cross,
                            const RectF& cell) {
    const bool horizontal =
        plan.position == LegendPosition::Top || plan.position == LegendPosition::Bottom;
    LegendGrid grid = layout_legend_grid(plan.metrics, count, available_cross, horizontal);
    const double line = horizontal ? plan.metrics.entry_h + kLegendLineGap
                                   : legend_column_width(plan.metrics) + kLegendLineGap;
    const double room = (horizontal ? cell.h : cell.w) * kLegendMaxShare -
                        (horizontal ? 2.0 * kLegendPadIn : 0.0) + kLegendLineGap;
    const auto lines = static_cast<std::size_t>(std::max(1.0, std::floor(room / line)));
    if (grid.line_count <= lines) return count;
    if (plan.metrics.text_w < plan.metrics.note_w) {
        plan.metrics.text_w = plan.metrics.note_w;
        return legend_capacity(plan, count, available_cross, cell);
    }
    return std::max<std::size_t>(1, grid.items_per_line * lines);
}

/// The extent (width for Left/Right, height for Top/Bottom) an outside
/// legend needs along its wrap axis. Zero for inside/None positions or
/// when there is nothing to draw -- callers must not reserve space for a
/// legend append_legend will not render.
double outside_legend_extent(LegendPlan plan, std::size_t entry_count,
                             double available_cross, const RectF& cell) {
    if (!is_outside_legend(plan.position)) return 0.0;
    const bool horizontal =
        plan.position == LegendPosition::Top || plan.position == LegendPosition::Bottom;
    const std::size_t shown = legend_capacity(plan, entry_count, available_cross, cell);
    const LegendGrid grid = layout_legend_grid(plan.metrics, shown, available_cross, horizontal);
    return (horizontal ? grid.total_h : grid.total_w) + kLegendOutsideGap;
}

/// Collect legend entries in series order with the exact same per-series
/// resolved color every geometry-building loop uses (explicit color, else
/// the theme's palette by color index; hidden series still advance the
/// index so a toggled series doesn't reshuffle everyone else's color).
/// Independent of plot geometry, so it can run before the plot rect --
/// and therefore any outside-legend reservation -- is finalized.
std::vector<LegendItemInfo> collect_legend_entries(const Axes& axes, const Theme& theme) {
    std::vector<LegendItemInfo> entries;
    std::size_t color_index = 0;
    for (const auto& s : axes.series_list()) {
        if (!s->is_visible()) {
            ++color_index;
            continue;
        }
        const Color c = s->explicit_color() ? *s->explicit_color() : theme.series_color(color_index);
        for (auto& entry : s->legend_items(c, theme)) entries.push_back(std::move(entry));
        ++color_index;
    }
    return entries;
}

// -- inside-legend collision avoidance ------------------------------------
//
// An inside-corner legend is drawn *over* the plot (it never reserves its
// own margin, unlike an outside legend), so nothing stops it from landing
// on top of the very data it labels. The helpers below test a candidate
// corner box against the panel's own already-built data marks -- the exact
// bars/lines/markers/points/wedges build_geometry produced -- so the corner
// search agrees byte-for-byte with what gets rendered.
//
// ⚠ THE INPUT IS THE DATA MARKS, AND ONLY THE DATA MARKS. It is passed in
// explicitly, and named `data_marks` the whole way down, because the
// distinction is invisible at a call site that has a whole panel in hand:
// hand this the panel's finished child list instead and the plot
// background -- a rectangle covering every corner -- joins the collision
// test, no corner is ever clear, and every inside legend in the library
// silently relocates or refuses to move when it should. Nothing about that
// failure is a compile error, so test_layout.cpp's "inside legend collides
// with data marks only, never the backdrop or the grid" pins it.
//
// Because every axes-panel type (Cartesian, pie/doughnut/funnel, radar,
// polar) fills its marks layer before its single append_legend() call,
// placing this logic inside append_legend covers them all with one
// implementation.

/// The box rect anchored at a specific inside corner -- shared by the
/// collision test and the draw so the two can never disagree.
RectF inside_legend_rect(LegendPosition corner, const InsideLegendBox& box, const RectF& plot,
                         double inset) {
    RectF r{plot.x + plot.w - box.w - inset, plot.y + inset, box.w, box.h};
    if (corner == LegendPosition::TopLeft || corner == LegendPosition::BottomLeft)
        r.x = plot.x + inset;
    if (corner == LegendPosition::BottomLeft || corner == LegendPosition::BottomRight)
        r.y = plot.y + plot.h - box.h - inset;
    return r;
}

/// Axis-aligned bounding box of a point set (a one- or two-point set
/// collapses to a point or a segment's own bbox).
RectF points_bounds(const std::vector<Point>& pts) {
    if (pts.empty()) return {};
    double x0 = pts.front().x, x1 = pts.front().x;
    double y0 = pts.front().y, y1 = pts.front().y;
    for (const Point& p : pts) {
        x0 = std::min(x0, p.x);
        x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y);
        y1 = std::max(y1, p.y);
    }
    return {x0, y0, x1 - x0, y1 - y0};
}

double rect_overlap_area(const RectF& a, const RectF& b) {
    const double x0 = std::max(a.x, b.x);
    const double x1 = std::min(a.x + a.w, b.x + b.w);
    const double y0 = std::max(a.y, b.y);
    const double y1 = std::min(a.y + a.h, b.y + b.h);
    if (x1 <= x0 || y1 <= y0) return 0.0;
    return (x1 - x0) * (y1 - y0);
}

/// Ray-casting point-in-polygon test (Jordan curve rule): valid for any
/// simple polygon, convex or not.
bool point_in_polygon(Point p, const std::vector<Point>& poly) {
    if (poly.size() < 3) return false;
    bool inside = false;
    for (std::size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const Point& a = poly[i];
        const Point& b = poly[j];
        if ((a.y > p.y) != (b.y > p.y) &&
            p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) {
            inside = !inside;
        }
    }
    return inside;
}

/// Length of the part of segment a->b that lies inside `box`
/// (Liang-Barsky parametric clip). Exactly zero when the segment does not
/// enter the box -- so a long, steep line whose *bounding box* clips a
/// corner, but whose thin body passes well to one side of the legend box,
/// contributes nothing. A per-segment bounding-box test cannot make that
/// distinction: a single diagonal segment's bbox is a large rectangle the
/// line only cuts across, which would fake an overlap in corners the line
/// never actually touches (e.g. a straight trend line from the bottom-left
/// to the top-right of the plot).
double clipped_segment_length(Point a, Point b, const RectF& box) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    double t0 = 0.0, t1 = 1.0;
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {a.x - box.x, box.x + box.w - a.x, a.y - box.y, box.y + box.h - a.y};
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0.0) {
            if (q[i] < 0.0) return 0.0; // parallel to this edge and outside it
        } else {
            const double r = q[i] / p[i];
            if (p[i] < 0.0) {
                if (r > t1) return 0.0;
                if (r > t0) t0 = r;
            } else {
                if (r < t0) return 0.0;
                if (r < t1) t1 = r;
            }
        }
    }
    if (t1 <= t0) return 0.0;
    return (t1 - t0) * std::sqrt(dx * dx + dy * dy);
}

/// Whether (and by how much) a multi-point path intrudes into `box`. An
/// unfilled stroke (line/polyline, or a filled shape's outline)
/// contributes the length of each segment that actually passes through
/// the box -- via clipped_segment_length, not the segment's bounding box,
/// so a long diagonal that misses the box scores zero. `filled`
/// additionally counts the whole box as covered when its centre falls
/// inside the closed path (a filled area can swallow a small box with no
/// edge crossing it). Only the zero/non-zero distinction is used by the
/// placement decision (see legend_box_is_clear), and it is exact: a
/// segment that does not enter the box contributes exactly 0, so a corner
/// clear of the data reads as clear and the legend stays byte-for-byte
/// where it was.
double path_overlap(const std::vector<Point>& pts, bool closed, bool filled, const RectF& box) {
    double total = 0.0;
    for (std::size_t i = 1; i < pts.size(); ++i)
        total += clipped_segment_length(pts[i - 1], pts[i], box);
    if (closed && pts.size() >= 3)
        total += clipped_segment_length(pts.back(), pts.front(), box);
    if (filled && point_in_polygon({box.x + box.w / 2.0, box.y + box.h / 2.0}, pts))
        total = std::max(total, box.w * box.h);
    return total;
}

/// Overlap area between `box` and one rendered scene item, in the legend
/// box's own pixel space. Text uses the same alignment-aware measurement
/// `text_halo` draws its backdrop from, so a data label counts as real
/// geometry too -- not just marks and fills.
double item_overlap(const SceneItem& item, const RectF& box, const TextMeasurer& tm) {
    return std::visit(
        [&](const auto& value) -> double {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, LineItem>) {
                return path_overlap({value.a, value.b}, false, false, box);
            } else if constexpr (std::is_same_v<T, PolylineItem>) {
                return path_overlap(value.points, false, false, box);
            } else if constexpr (std::is_same_v<T, PolygonItem>) {
                return path_overlap(value.points, true, value.style.fill.has_value(), box);
            } else if constexpr (std::is_same_v<T, RectItem>) {
                RectF r = value.rect;
                if (r.w < 0.0) { r.x += r.w; r.w = -r.w; }
                if (r.h < 0.0) { r.y += r.h; r.h = -r.h; }
                return rect_overlap_area(box, r);
            } else if constexpr (std::is_same_v<T, CircleItem>) {
                return rect_overlap_area(
                    box, {value.center.x - value.radius, value.center.y - value.radius,
                         value.radius * 2.0, value.radius * 2.0});
            } else if constexpr (std::is_same_v<T, PathItem>) {
                // The flattened path, as the raster backends draw it. Each
                // subpath scores on its own so a multi-loop path is not
                // read as one loop through a spurious closing segment.
                double total = 0.0;
                for (const std::vector<Point>& run : flatten_path(value))
                    total += path_overlap(run, false, value.style.fill.has_value(), box);
                return total;
            } else if constexpr (std::is_same_v<T, TextItem>) {
                const SceneItem halo = text_halo(value, tm, 0.0, ShapeStyle{});
                if (const auto* r = std::get_if<RectItem>(&halo))
                    return rect_overlap_area(box, r->rect);
                return rect_overlap_area(box, points_bounds(std::get<PolygonItem>(halo).points));
            } else if constexpr (std::is_same_v<T, ImageItem>) {
                // A picture covers its placement box, whatever its own
                // pixels do: a legend must not be dropped on top of one on
                // the strength of a transparent corner.
                RectF r = value.dest;
                if (r.w < 0.0) { r.x += r.w; r.w = -r.w; }
                if (r.h < 0.0) { r.y += r.h; r.h = -r.h; }
                return rect_overlap_area(box, r);
            } else { // SectorItem: the tessellated wedge, as raster/SIXEL draw it
                return path_overlap(tessellate_sector(value), true, true, box);
            }
        },
        item);
}

/// True when `box` is clear of every data mark -- the placement decision
/// below turns only on this yes/no, never on the magnitude, so the
/// different units the item functions return (stroke length in px,
/// fill/mark area in px^2) never have to be compared against each other.
bool legend_box_is_clear(const RectF& box, const std::vector<SceneItem>& data_marks,
                         const TextMeasurer& tm) {
    for (const auto& item : data_marks) {
        if (item_overlap(item, box, tm) > 0.0) return false;
    }
    return true;
}

/// Fixed corner order: the deterministic order in which a relocated
/// legend prefers a clear corner.
constexpr LegendPosition kInsideCorners[4] = {
    LegendPosition::TopRight,
    LegendPosition::TopLeft,
    LegendPosition::BottomRight,
    LegendPosition::BottomLeft,
};

/// Resolves an inside legend corner against `data_marks` -- the panel's
/// rendered data marks, and nothing else (see the ⚠ above). The preferred
/// corner (the explicit setting, or TopRight for Auto) is kept whenever it
/// is already clear of the data -- so every chart whose default corner is
/// unobstructed renders byte-identically to before. When the preferred
/// corner is obstructed, the legend relocates to the first inside corner
/// (in kInsideCorners order) that is completely clear. When NO corner is
/// clear -- a
/// plot dense enough that data reaches every corner, e.g. a contour field
/// or a Pareto curve sweeping the top -- the preferred corner is kept
/// unchanged: relocating to another equally obstructed corner would not
/// uncover the data, and such a chart wants an outside legend (which
/// reserves its own margin and cannot overlap anything) instead.
LegendPosition choose_inside_legend_corner(LegendPosition preferred, const InsideLegendBox& box,
                                           double inset, const RectF& plot,
                                           const std::vector<SceneItem>& data_marks,
                                           const TextMeasurer& tm) {
    if (legend_box_is_clear(inside_legend_rect(preferred, box, plot, inset), data_marks, tm))
        return preferred;
    for (LegendPosition corner : kInsideCorners) {
        if (corner == preferred) continue;
        if (legend_box_is_clear(inside_legend_rect(corner, box, plot, inset), data_marks, tm))
            return corner;
    }
    return preferred;
}

/// Render the legend box for the collected entries. `cell` is the
/// panel's outer rect and `plot` is its final (post-reservation) plot
/// rect; both are needed to place an outside legend flush against the
/// content it sits beside without re-deriving frame internals here (see
/// the derivation in cplot-google-charts-parity.md GC1: placing a Bottom
/// legend flush against `cell`'s bottom edge lands it exactly after the
/// x-axis tick/label block precisely because that block's own reserved
/// thickness is unaffected by the legend's addition to `frame.bottom`).
///
/// `data_marks` is the panel's marks layer and is used for one thing only:
/// deciding which inside corner is free (see the ⚠ note above
/// choose_inside_legend_corner). It is a separate parameter, not something
/// read back off a panel, so that the one input the corner search may see
/// is the one input a caller must name. The entries an outside legend has no
/// room for are counted in its last line and added to `unplaced`.
void append_legend(std::vector<SceneItem>& over, const std::vector<SceneItem>& data_marks,
                   std::vector<LegendItemInfo> entries, const RectF& cell,
                   const RectF& plot, LegendPlan plan, const Theme& theme,
                   const TextMeasurer& tm, std::vector<std::string>* unplaced,
                   double top_reserved = 0.0) {
    LegendPosition resolved = plan.position;
    if (resolved == LegendPosition::None || entries.empty()) return;
    LegendMetrics& m = plan.metrics;
    const double swatch_w = kLegendSwatchW;
    const double pad_in = kLegendPadIn;
    const double gap = kLegendSwatchGap;

    const auto draw_entry = [&](std::size_t index, double sx, double cy) {
        const LegendItemInfo& e = entries[index];
        const TextBlock& label = m.labels[index];
        if (label.shortened && unplaced != nullptr) unplaced->push_back(e.label);
        if (e.color.a <= 0.0) {
            // the line that says how many entries are left out has no swatch
        } else if (e.filled) {
            if (!e.square && e.marker != Marker::None) {
                detail::emit_marker(over, e.marker, {sx + swatch_w / 2.0, cy}, 3.5, e.color, 1.2);
            } else {
                ShapeStyle fs;
                fs.fill = e.color;
                over.emplace_back(std::in_place_type<RectItem>, RectItem{{sx + swatch_w / 2.0 - 6.0, cy - 6.0, 12.0, 12.0}, fs});
            }
        } else {
            over.emplace_back(std::in_place_type<LineItem>, LineItem{{sx, cy}, {sx + swatch_w, cy}, stroke_style(e.color, 2.0, LineCap::Round, LineJoin::Round)});
            if (e.marker != Marker::None)
                detail::emit_marker(over, e.marker, {sx + swatch_w / 2.0, cy}, 3.0, e.color, 1.2);
        }
        add_text_block(over, label, {sx + swatch_w + gap, cy}, theme.text_color, HAlign::Left,
                       VAlign::Middle);
    };

    if (!is_outside_legend(resolved)) {
        // Inside corners: single-column box drawn over the plot, relocated
        // away from the preferred corner when it collides with this panel's
        // own rendered series geometry (see choose_inside_legend_corner).
        const InsideLegendBox box = inside_legend_box_size(m, entries.size());
        const double inset = kLegendOutsideGap;
        resolved = choose_inside_legend_corner(resolved, box, inset, plot, data_marks, tm);
        const RectF box_rect = inside_legend_rect(resolved, box, plot, inset);

        ShapeStyle box_style;
        box_style.fill = theme.legend_background;
        box_style.stroke = theme.legend_border;
        box_style.stroke_width = 1.0;
        over.emplace_back(std::in_place_type<RectItem>, RectItem{box_rect, box_style});

        double ey = box_rect.y + pad_in + m.entry_h / 2.0 - 2.0;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            draw_entry(i, box_rect.x + pad_in, ey);
            ey += m.entry_h;
        }
        return;
    }

    // Outside positions: grid-wrapped, drawn beside (not over) the plot.
    const bool horizontal = resolved == LegendPosition::Top || resolved == LegendPosition::Bottom;
    const double available_cross = horizontal ? plot.w : plot.h;
    if (const std::size_t shown = legend_capacity(plan, entries.size(), available_cross, cell);
        shown < entries.size()) {
        LegendItemInfo more;
        more.label = legend_note(entries.size() - shown + 1);
        more.color = colors::transparent;
        if (unplaced != nullptr)
            for (std::size_t i = shown - 1; i < entries.size(); ++i)
                unplaced->push_back(entries[i].label);
        entries.resize(shown);
        m.labels.resize(shown);
        m.labels.back() = fit_text(more.label, theme.legend_font(), m.text_w, 1, tm);
        entries.back() = std::move(more);
    }
    const LegendGrid grid = layout_legend_grid(m, entries.size(), available_cross, horizontal);
    if (grid.line_count == 0) return;

    ShapeStyle box_style;
    box_style.fill = theme.legend_background;
    box_style.stroke = theme.legend_border;
    box_style.stroke_width = 1.0;

    if (horizontal) {
        const double item_w = swatch_w + gap + m.text_w;
        // Top sits directly above the plot (offset above any secondary top
        // x-axis band via top_reserved); Bottom anchors flush against the
        // cell's own outer padding so it lands exactly past the x-axis
        // tick/label block (see the derivation in the function doc comment
        // above) rather than overlapping it.
        const double top_y = resolved == LegendPosition::Top
                                 ? plot.y - top_reserved - kLegendOutsideGap - grid.total_h
                                 : cell.y + cell.h - theme.padding - grid.total_h;
        over.emplace_back(std::in_place_type<RectItem>, RectItem{{plot.x, top_y, plot.w, grid.total_h}, box_style});

        for (std::size_t row = 0; row < grid.line_count; ++row) {
            const std::size_t begin = row * grid.items_per_line;
            const std::size_t end = std::min(entries.size(), begin + grid.items_per_line);
            const std::size_t count = end - begin;
            const double row_w = static_cast<double>(count) * item_w +
                                 static_cast<double>(count > 0 ? count - 1 : 0) * kLegendItemGap;
            double sx = plot.x + (plot.w - row_w) / 2.0;
            const double cy = top_y + pad_in + m.entry_h * static_cast<double>(row) +
                              kLegendLineGap * static_cast<double>(row) + m.entry_h / 2.0 - 2.0;
            for (std::size_t i = begin; i < end; ++i) {
                draw_entry(i, sx, cy);
                sx += item_w + kLegendItemGap;
            }
        }
    } else {
        const double col_w = legend_column_width(m);
        // Outermost on both sides, like Bottom: Left must clear the
        // mandatory y-axis ticks/label immediately beside the plot, and
        // Right must clear a y2 axis or colorbar when either is present
        // (nothing to clear when neither is -- flush-to-cell-edge is
        // still correct there, just with a larger gap). See the GC1
        // derivation this mirrors for Bottom's x-axis-label placement.
        const double left_x = resolved == LegendPosition::Right
                                  ? cell.x + cell.w - theme.padding - grid.total_w
                                  : cell.x + theme.padding;
        const std::size_t rows_shown =
            std::min(grid.items_per_line, entries.size());
        const double col_h = pad_in * 2.0 + m.entry_h * static_cast<double>(rows_shown);
        const double top_y = plot.y + plot.h / 2.0 - col_h / 2.0;
        over.emplace_back(std::in_place_type<RectItem>, RectItem{{left_x, top_y, grid.total_w, col_h}, box_style});

        for (std::size_t col = 0; col < grid.line_count; ++col) {
            const double cx = left_x + static_cast<double>(col) * (col_w + kLegendLineGap);
            const std::size_t begin = col * grid.items_per_line;
            const std::size_t end = std::min(entries.size(), begin + grid.items_per_line);
            for (std::size_t i = begin; i < end; ++i) {
                const double cy =
                    top_y + pad_in + m.entry_h * static_cast<double>(i - begin) + m.entry_h / 2.0 - 2.0;
                draw_entry(i, cx + pad_in, cy);
            }
        }
    }
}

// The first visible series that asks for a colorbar (heatmap, or a
// color-by scatter/bubble) — any series exposing a ColorScale via the
// virtual colorbar hooks. One implementation serves every such series.
const Series* find_colorbar_series(const Axes& axes) {
    for (const auto& s : axes.series_list()) {
        if (!s->is_visible()) continue;
        if (s->colorbar_enabled() && s->colorbar_scale()) return s.get();
    }
    return nullptr;
}

void append_colorbar(std::vector<SceneItem>& over, const Series& series, const RectF& plot,
                     const Theme& theme) {
    const auto [data_min, data_max] = series.colorbar_value_range();
    append_colorbar_scale(over, *series.colorbar_scale(), data_min, data_max, plot, theme);
}

/// True when a visible series draws its own category labels inside the
/// plot (population pyramid centre labels): the category axis then keeps
/// its tick marks but drops the tick-label text and its margin.
bool series_draw_category_labels(const Axes& axes) {
    for (const auto& s : axes.series_list()) {
        if (s->is_visible() && s->draws_own_category_labels()) return true;
    }
    return false;
}

/// The room an axis label has along a panel side of `extent`.
double axis_label_room(double extent, const Theme& theme) {
    return std::max(10.0, extent - 2.0 * theme.padding);
}

TextBlock axis_label(const std::string& text, double room, const Theme& theme,
                     const TextMeasurer& tm) {
    return fit_text(text, theme.axis_label_font(), room, kAxisLabelLines, tm);
}

/// Where along the sides of a panel a vertical axis label may stand: below the
/// heading and above the x axis' label.
struct LabelSpan {
    double lo = 0.0, hi = 0.0;
    double length() const { return std::max(10.0, hi - lo); }
};

LabelSpan side_label_span(const Axes& axes, const RectF& cell, const Heading& heading,
                          bool x_text, const Theme& theme, const TextMeasurer& tm) {
    LabelSpan span{cell.y + theme.padding, cell.y + cell.h - theme.padding};
    if (!heading.empty()) span.lo += heading.height() + 10.0;
    const std::string x_label = axes.x_axis().display_label();
    if (x_text && !x_label.empty())
        span.hi -= axis_label(x_label, axis_label_room(cell.w, theme), theme, tm).height + 4.0;
    return span;
}

/// The vertical band a secondary (top) x axis reserves above the plot:
/// tick marks, tick labels, and — when set — the axis label. Zero when no
/// series uses x2. Shared by the top-margin reservation (compute_frame) and
/// the Top-legend offset (append_legend) so the two never disagree. This is
/// the transpose of the y2 right-margin sizing: a top axis reserves label
/// HEIGHT, not WIDTH.
double top_axis_band(const Axes& axes, const ResolvedAxes& ra, const RectF& cell,
                     const Theme& theme, const TextMeasurer& tm) {
    if (!ra.has_x2) return 0.0;
    constexpr double tick_gap = 4.0;
    const double tick_h = tm.measure("0", theme.tick_font()).height;
    const std::string x2_label = axes.x2_axis().display_label();
    double band = theme.tick_length + tick_gap + tick_h;
    if (!x2_label.empty()) band += axis_label(x2_label, axis_label_room(cell.w, theme), theme, tm).height + 8.0;
    return band;
}

// Shared by measurement and emission: changing an anchor or angle must also
// change the reserved space, including the horizontal overhang of rotated text.
TextItem x_tick_label(const std::string& text, const Font& font, Color color,
                      Point position, bool rotate) {
    TextItem label;
    label.text = text;
    label.font = font;
    label.color = color;
    label.pos = position;
    label.halign = rotate ? HAlign::Right : HAlign::Center;
    label.valign = VAlign::Top;
    label.rotation = rotate ? -35.0 : 0.0;
    return label;
}

/// Measure tick and axis labels and derive the panel margins. The
/// suppress flags implement shared axes: a suppressed side keeps its
/// tick marks but drops the label text — and the margin it would need.
PanelFrame compute_frame(const Axes& axes, const ResolvedAxes& ra, const RectF& cell,
                         const Theme& theme, const TextMeasurer& tm,
                         const Series* colorbar_series, const LegendPlan& legend,
                         std::size_t legend_count, bool suppress_x_text, bool suppress_y_text) {
    const bool cat_x = ra.x.kind() == ScaleKind::Category;
    const bool own_cat_labels = series_draw_category_labels(axes);
    const bool hide_x_tick_text = own_cat_labels && cat_x;
    const bool hide_y_tick_text = own_cat_labels && ra.y.kind() == ScaleKind::Category;
    const Font tick_font = theme.tick_font();

    double y_tick_w = 0.0;
    for (const auto& t : ra.y_ticks.ticks) {
        y_tick_w = std::max(y_tick_w, tm.measure(t.label, tick_font).width);
    }
    double y2_tick_w = 0.0;
    for (const auto& t : ra.y2_ticks.ticks) {
        y2_tick_w = std::max(y2_tick_w, tm.measure(t.label, tick_font).width);
    }
    double x_tick_w_max = 0.0;
    for (const auto& t : ra.x_ticks.ticks) {
        x_tick_w_max = std::max(x_tick_w_max, tm.measure(t.label, tick_font).width);
    }
    const double tick_h = tm.measure("0", tick_font).height;

    const std::string x_label = axes.x_axis().display_label();
    const std::string y_label = axes.y_axis().display_label();
    const std::string y2_label = axes.y2_axis().display_label();
    const Heading heading =
        fit_heading(axes.title_text(), axes.subtitle_text(), cell.w, theme, tm);
    const double side_room =
        side_label_span(axes, cell, heading, !suppress_x_text, theme, tm).length();

    PanelFrame frame;
    // Rotate crowded x labels (categories or long datetime labels).
    if (!suppress_x_text && !hide_x_tick_text && !ra.x_ticks.ticks.empty()) {
        const double approx_band = (cell.w - 100.0) / ra.x_ticks.ticks.size();
        frame.rotate_x_labels = x_tick_w_max + 8.0 > approx_band;
    }
    const double pad = theme.padding;
    const double tick_gap = 4.0;

    double left = pad;
    if (suppress_y_text) {
        left += theme.tick_length + 2.0;
    } else {
        if (!y_label.empty()) left += axis_label(y_label, side_room, theme, tm).height + 8.0;
        left += (hide_y_tick_text ? 0.0 : y_tick_w + tick_gap) + theme.tick_length + 2.0;
    }

    double bottom = pad;
    if (suppress_x_text) {
        bottom += theme.tick_length;
    } else {
        if (!x_label.empty())
            bottom += axis_label(x_label, axis_label_room(cell.w, theme), theme, tm).height + 8.0;
        if (frame.rotate_x_labels) {
            double rotated_height = 0.0;
            for (const auto& tick : ra.x_ticks.ticks)
                rotated_height = std::max(rotated_height,
                    text_bounds(x_tick_label(tick.label, tick_font, theme.text_color,
                                             {0.0, 0.0}, true), tm, 2.0).h);
            bottom += rotated_height + tick_gap + theme.tick_length;
        } else {
            bottom += (hide_x_tick_text ? 0.0 : tick_h + tick_gap) + theme.tick_length;
        }
    }

    // Title, then subtitle (3px below it), then a single 10px gap to the
    // plot if either is present. This collapses to the historical
    // `title_h + 10` for a title-only panel and to nothing when both are
    // empty, so existing goldens stay byte-identical.
    double top = pad + heading.height();
    if (!heading.empty()) top += 10.0;
    // A secondary top x axis reserves its tick/label band above the plot;
    // without one the historical half-tick breathing room is kept exactly.
    if (ra.has_x2)
        top += top_axis_band(axes, ra, cell, theme, tm);
    else
        top += tick_h * 0.5;

    double right = pad;
    if (ra.has_y2) {
        right = pad + y2_tick_w + tick_gap + theme.tick_length + 2.0;
        if (!y2_label.empty())
            right += axis_label(y2_label, side_room, theme, tm).height + 8.0;
    } else if (!suppress_x_text && !cat_x && !ra.x_ticks.ticks.empty() &&
               !frame.rotate_x_labels) {
        const double last_w = tm.measure(ra.x_ticks.ticks.back().label, tick_font).width;
        right = std::max(right, last_w / 2.0 + 4.0);
    }
    if (colorbar_series) {
        const auto [data_min, data_max] = colorbar_series->colorbar_value_range();
        right += colorbar_width(*colorbar_series->colorbar_scale(), data_min, data_max, theme, tm);
    }

    // Outside legend: reserved along whichever side it occupies, using
    // the OTHER axis's already-finalized bases -- so this never creates
    // a circular dependency (a panel's legend claims exactly one side).
    if (legend.position == LegendPosition::Left || legend.position == LegendPosition::Right) {
        const double available_h = std::max(10.0, cell.h - top - bottom);
        const double extent = outside_legend_extent(legend, legend_count, available_h, cell);
        if (legend.position == LegendPosition::Left) left += extent;
        else right += extent;
    } else if (is_outside_legend(legend.position)) {
        const double available_w = std::max(10.0, cell.w - left - right);
        const double extent = outside_legend_extent(legend, legend_count, available_w, cell);
        if (legend.position == LegendPosition::Top) top += extent;
        else bottom += extent;
    }

    // Fit measured tick boxes within this panel, not just the whole figure.
    // Category ticks sit inside their bands; reversed and nonuniform numeric
    // axes need the actual scale mapping, not a guess from the first label.
    // Monotone passes converge for ordinary end overhangs. Cap additional
    // margins to half the remaining width: pathological text must not consume
    // the entire plot. Nothing is truncated or made smaller to force a fit.
    if (!suppress_x_text && !hide_x_tick_text) {
        const double extra_budget = std::max(0.0, cell.w - left - right) * 0.5;
        const double initial_sum = left + right;
        Scale scale = ra.x;
        std::vector<RectF> boxes;
        boxes.reserve(ra.x_ticks.ticks.size());
        for (const auto& tick : ra.x_ticks.ticks)
            boxes.push_back(text_bounds(x_tick_label(tick.label, tick_font,
                theme.text_color, {0.0, 0.0}, frame.rotate_x_labels), tm, 2.0));
        for (int pass = 0; pass < 12; ++pass) {
            const double width = std::max(0.0, cell.w - left - right);
            const bool reversed = axes.x_axis().reversed();
            scale.set_pixel_range(reversed ? left + width : left,
                                  reversed ? left : left + width);
            double grow_left = 0.0, grow_right = 0.0;
            for (std::size_t i = 0; i < boxes.size(); ++i) {
                const double x = scale.map(ra.x_ticks.ticks[i].value);
                if (!std::isfinite(x)) continue;
                grow_left = std::max(grow_left, 2.0 - (x + boxes[i].x));
                grow_right = std::max(grow_right,
                    x + boxes[i].x + boxes[i].w - (cell.w - 2.0));
            }
            const double growth = grow_left + grow_right;
            if (growth < 0.01) break;
            const double available = std::max(0.0, extra_budget -
                                               (left + right - initial_sum));
            const double fraction = std::min(1.0, available / growth);
            left += grow_left * fraction;
            right += grow_right * fraction;
            if (fraction < 1.0) break;
        }
    }

    frame.left = left;
    frame.right = right;
    frame.top = top;
    frame.bottom = bottom;
    return frame;
}

/// Shorten tick labels that would leave no room for the plot: names of
/// categories are whatever the author wrote. A label beside the plot may take
/// two fifths of the panel's width, one below it two fifths of its height,
/// written at the angle crowded labels have.
void fit_tick_labels(ResolvedAxes& ra, const RectF& cell, const Theme& theme,
                     const TextMeasurer& tm) {
    const Font font = theme.tick_font();
    const auto shorten = [&](TickSet& set, double room) {
        for (Tick& tick : set.ticks) tick.label = shorten_text(tick.label, font, room, tm);
    };
    const double beside = std::max(20.0, cell.w * 0.4);
    const double below = std::max(20.0, cell.h * 0.4 / 0.574); // sin 35 degrees
    shorten(ra.y_ticks, beside);
    shorten(ra.y2_ticks, beside);
    shorten(ra.x_ticks, std::min(below, cell.w * 0.8));
    shorten(ra.x2_ticks, std::min(below, cell.w * 0.8));
}

/// Widen an axis so that the marks at its ends are drawn whole: bars and
/// candles on x, arrows on both. They have a size in pixels and are centred on
/// their positions, so one that stands on the end of the axis (an explicit
/// range from the first position to the last asks for just that) reaches half
/// its width beyond it. The ticks stay where they are; only the frame grows.
void show_end_marks(const Axes& axes, ResolvedAxes& ra, const RectF& plot, bool on_y) {
    Scale& scale = on_y ? ra.y : ra.x;
    const bool explicit_range = (on_y ? axes.y_axis() : axes.x_axis()).explicit_range().has_value();
    ColumnMarks marks;
    for (const auto& s : axes.series_list()) {
        if (!s->is_visible() || (on_y ? s->uses_y2() : s->uses_x2())) continue;
        const ColumnMarks own = s->end_marks(s->uses_x2() ? ra.x2 : ra.x,
                                             s->uses_y2() ? ra.y2 : ra.y, on_y);
        if (!own.any || (explicit_range && own.yields_to_range)) continue;
        marks.first = marks.any ? std::min(marks.first, own.first) : own.first;
        marks.last = marks.any ? std::max(marks.last, own.last) : own.last;
        marks.half_width = std::max(marks.half_width, own.half_width);
        marks.any = true;
    }
    if (!marks.any || scale.kind() == ScaleKind::Category || scale.kind() == ScaleKind::Mirrored)
        return;
    const double left = on_y ? plot.y : plot.x;
    const double extent = on_y ? plot.h : plot.w;
    const double right = left + extent;
    const double half = std::min(marks.half_width, extent / 4.0);
    if (marks.first - half >= left - 0.01 && marks.last + half <= right + 0.01) return;
    // Every position moves along one straight line, pixel to pixel: the ends
    // that are too close move in, and one that is not stays where it is.
    const double from_a = marks.first - half < left ? marks.first : left;
    const double to_a = marks.first - half < left ? left + half : left;
    const double from_b = marks.last + half > right ? marks.last : right;
    const double to_b = marks.last + half > right ? right - half : right;
    double factor = from_b > from_a ? (to_b - to_a) / (from_b - from_a) : 1.0;
    if (!(factor > 0.0)) factor = 1.0;
    const auto before = [&](double pixel) { return scale.unmap(from_a + (pixel - to_a) / factor); };
    const bool reversed = scale.pixel_lo() > scale.pixel_hi();
    const double lo = before(reversed ? right : left);
    const double hi = before(reversed ? left : right);
    const Scale old = scale;
    switch (old.kind()) {
    case ScaleKind::Log10: scale = Scale::log10(lo, hi); break;
    case ScaleKind::Log2: scale = Scale::log2(lo, hi); break;
    case ScaleKind::Ln: scale = Scale::ln(lo, hi); break;
    case ScaleKind::Symlog: scale = Scale::symlog(lo, hi, old.linthresh()); break;
    case ScaleKind::DateTime: scale = Scale::datetime(lo, hi); break;
    case ScaleKind::Custom: scale = Scale::transform(old.transform_name(), lo, hi); break;
    default: scale = Scale::linear(lo, hi); break;
    }
    scale.set_pixel_range(old.pixel_lo(), old.pixel_hi());
}

/// legend: labeled is the pie/doughnut callout legend; reject it on any other
/// panel family so it can never silently degrade to a plain legend elsewhere.
[[noreturn]] void throw_labeled_not_pie() {
    throw Error(cworks::validation_failed(
        "legend: labeled applies only to pie and doughnut charts"));
}
void reject_labeled_legend(const Axes& axes) {
    if (axes.legend_position() == LegendPosition::Labeled) throw_labeled_not_pie();
}

/// The smallest plot rect a panel is laid out with. Below this a chart says
/// nothing anyway, and the scales still need a non-degenerate pixel range.
constexpr double kMinPlotExtent = 10.0;

/// The plot rect inside `cell` once the margins around it are known.
///
/// The margins are what the tick text, axis labels, titles and outside
/// legends asked for, and a small enough cell cannot pay them: at a 64x40
/// preview pane a titled chart asks for more than the whole canvas. Clamping
/// only the extent would leave the origin at `cell + margin` and slide the
/// rect clean off the canvas, so every mark is drawn outside it and the chart
/// renders as an empty page — a silent blank, with nothing to say which of
/// the margins was the one that did not fit. Clamping the origin as well
/// keeps the minimum rect inside the cell: the marks are cramped, which is
/// the honest answer at that size, rather than missing.
///
/// Whenever the margins do fit — every layout that is not degenerate —
/// `cell.w - plot.w` is exactly `left + right`, so the origin is `left` and
/// nothing moves.
///
/// The extent along one axis: the cell minus its margins, never below
/// kMinPlotExtent and never larger than the cell itself. A cell smaller than
/// that minimum is given all of itself — there is nothing else to give it,
/// and a rect that overruns the page hides exactly as much as one that
/// starts past its edge.
double plot_extent(double cell_extent, double before, double after) {
    if (!(cell_extent > 0.0)) return kMinPlotExtent; // nothing to fit into
    return std::clamp(cell_extent - before - after,
                      std::min(kMinPlotExtent, cell_extent), cell_extent);
}

RectF clamp_plot_rect(const RectF& cell, double left, double top, double right,
                      double bottom) {
    RectF plot;
    plot.w = plot_extent(cell.w, left, right);
    plot.h = plot_extent(cell.h, top, bottom);
    plot.x = cell.x + std::min(left, std::max(0.0, cell.w - plot.w));
    plot.y = cell.y + std::min(top, std::max(0.0, cell.h - plot.h));
    return plot;
}

/// Give a label that stands on the filled area of a series, or partly on one,
/// a colour that reads on it. Elsewhere it keeps its own.
void keep_readable(TextItem& label, const std::vector<SceneItem>& marks, const Theme& theme,
                   const TextMeasurer& tm) {
    const RectF box = text_bounds(label, tm);
    const double left = box.x + std::min(1.0, box.w / 2.0), right = box.x + box.w - (left - box.x);
    const double top = box.y + std::min(1.0, box.h / 2.0), bottom = box.y + box.h - (top - box.y);
    const std::array<Point, 5> spots{{{(left + right) / 2.0, (top + bottom) / 2.0}, {left, top},
                                      {right, top}, {right, bottom}, {left, bottom}}};
    std::array<Color, 5> behind;
    behind.fill(composite(theme.plot_background, theme.background));
    const auto lay = [&](Color fill, const auto& covers) {
        if (!(fill.a > 0.0)) return;
        for (std::size_t i = 0; i < spots.size(); ++i)
            if (covers(spots[i])) behind[i] = composite(fill, behind[i]);
    };
    for (const SceneItem& mark : marks) {
        if (const auto* bar = std::get_if<RectItem>(&mark); bar != nullptr && bar->style.fill) {
            const RectF& r = bar->rect;
            lay(*bar->style.fill, [&](Point p) {
                return p.x >= r.x && p.x <= r.x + r.w && p.y >= r.y && p.y <= r.y + r.h;
            });
        } else if (const auto* area = std::get_if<PolygonItem>(&mark);
                   area != nullptr && area->style.fill) {
            lay(*area->style.fill, [&](Point p) { return point_in_polygon(p, area->points); });
        }
    }
    const auto hardest = [&](Color ink) {
        return *std::min_element(behind.begin(), behind.end(), [&](Color a, Color b) {
            return contrast_ratio(ink, a) < contrast_ratio(ink, b);
        });
    };
    const Color worst = hardest(label.color);
    const double contrast = contrast_ratio(label.color, worst);
    if (contrast >= kReadableContrast) return;
    const Color ink = theme.text_on(worst);
    if (contrast_ratio(ink, hardest(ink)) > contrast) label.color = ink;
}

/// Build one panel (a full mini-chart) inside the given cell rectangle.
Group build_panel(const Axes& axes, const RectF& cell, const Theme& theme,
                  const TextMeasurer& tm, const PanelOptions& opts = {}) {
    detail::PanelLayers panel;
    reject_labeled_legend(axes);

    ResolvedAxes ra = resolve_scales(axes, opts.shared);
    fit_tick_labels(ra, cell, theme, tm);
    const bool cat_x = ra.x.kind() == ScaleKind::Category;
    const bool cat_y = ra.y.kind() == ScaleKind::Category;
    const bool own_cat_labels = series_draw_category_labels(axes);
    const bool hide_x_tick_text = own_cat_labels && cat_x;
    const bool hide_y_tick_text = own_cat_labels && cat_y;
    const Series* colorbar_series = find_colorbar_series(axes);

    const Font tick_font = theme.tick_font();
    const Heading heading =
        fit_heading(axes.title_text(), axes.subtitle_text(), cell.w, theme, tm);

    // Collected once, before the plot rect (and so any outside-legend
    // reservation) is finalized: legend_items() depends only on the
    // series list and the theme's resolved per-series color, never on
    // plot geometry.
    const std::vector<LegendItemInfo> legend_entries = collect_legend_entries(axes, theme);
    const LegendPlan legend =
        plan_legend(axes.legend_position(), legend_entries, cell, theme, tm);

    const PanelFrame frame =
        opts.frame ? *opts.frame
                   : compute_frame(axes, ra, cell, theme, tm, colorbar_series, legend,
                                   legend_entries.size(), opts.suppress_x_text,
                                   opts.suppress_y_text);
    const bool rotate_x_labels = frame.rotate_x_labels;

    const double pad = theme.padding;
    const double tick_gap = 4.0;

    const RectF plot =
        clamp_plot_rect(cell, frame.left, frame.top, frame.right, frame.bottom);
    // The data marks are cut to the plot rectangle; the frame, grid and
    // labels around them are not. That is the whole of the clip in a
    // Cartesian chart -- a marker disc or a trend line's end sitting on the
    // border is trimmed there instead of spilling into the axis gutter.
    panel.clip = plot;

    // A reversed axis swaps its pixel endpoints; the y axis already runs
    // bottom→top, so a reversed y un-inverts to top→bottom. band_width()
    // takes the absolute span, so bars and categories stay correct.
    const bool rev_x = axes.x_axis().reversed();
    const bool rev_y = axes.y_axis().reversed();
    ra.x.set_pixel_range(rev_x ? plot.x + plot.w : plot.x, rev_x ? plot.x : plot.x + plot.w);
    ra.y.set_pixel_range(rev_y ? plot.y : plot.y + plot.h, rev_y ? plot.y + plot.h : plot.y);
    if (ra.x.kind() == ScaleKind::Mirrored) {
        // Size the centre gap: wide enough for the category label column
        // when a series draws its labels there, else a slim separation.
        double gap = 14.0;
        if (own_cat_labels && cat_y) {
            double label_w = 0.0;
            for (const auto& s : axes.series_list()) {
                if (!s->is_visible() || !s->draws_own_category_labels()) continue;
                for (const auto& name : s->y_category_names()) {
                    label_w = std::max(label_w, tm.measure(name, tick_font).width);
                }
            }
            gap = label_w + 16.0;
        }
        ra.x.set_center_gap(std::min(gap, plot.w / 2.0));
    }
    // A shared axis is what the panels agreed on; one of its own makes room for
    // the whole of the marks at its ends.
    if (!(opts.shared && opts.shared->x)) show_end_marks(axes, ra, plot, false);
    if (!(opts.shared && opts.shared->y)) show_end_marks(axes, ra, plot, true);

    // Native hit targets use the very same resolved scales as the marks.
    // Clip their rectangles to the plot because marks are clipped there too.
    for (const HitPoint& hit : axes.hit_points()) {
        const double x = ra.x.map(hit.x);
        const double y = ra.y.map(hit.y);
        if (!std::isfinite(x) || !std::isfinite(y)) continue;
        const double left = std::max(plot.x, x - hit.radius);
        const double right = std::min(plot.x + plot.w, x + hit.radius);
        const double top = std::max(plot.y, y - hit.radius);
        const double bottom = std::min(plot.y + plot.h, y + hit.radius);
        if (right > left && bottom > top)
            panel.hit_regions.push_back({RectF{left, top, right - left, bottom - top}, hit.id});
    }
    if (ra.has_y2) {
        const bool rev_y2 = axes.y2_axis().reversed();
        ra.y2.set_pixel_range(rev_y2 ? plot.y : plot.y + plot.h,
                              rev_y2 ? plot.y + plot.h : plot.y);
    }
    // The secondary (top) x axis shares the plot's horizontal pixel range,
    // mapped left→right like the primary x axis (a reversed x2 swaps ends).
    if (ra.has_x2) {
        const bool rev_x2 = axes.x2_axis().reversed();
        ra.x2.set_pixel_range(rev_x2 ? plot.x + plot.w : plot.x,
                              rev_x2 ? plot.x : plot.x + plot.w);
    }

    // -- plot background and grid ------------------------------------------
    if (theme.plot_background.a > 0.0) {
        ShapeStyle bg;
        bg.fill = theme.plot_background;
        panel.under.emplace_back(std::in_place_type<RectItem>, RectItem{plot, bg});
    }

    const auto grid_style = [&theme](const Axis& axis, bool minor) {
        ShapeStyle style = stroke_style(minor ? theme.minor_grid_color : theme.grid_color,
                                        theme.grid_stroke_width);
        style.dash = axis.grid_dash_pattern();
        return style;
    };

    if (axes.x_axis().grid_enabled() && !cat_x) {
        for (double v : ra.x_ticks.minor) {
            const double px = ra.x.map(v);
            panel.under.emplace_back(std::in_place_type<LineItem>, LineItem{{px, plot.y}, {px, plot.y + plot.h}, grid_style(axes.x_axis(), true)});
        }
        for (const auto& t : ra.x_ticks.ticks) {
            const double px = ra.x.map(t.value);
            panel.under.emplace_back(std::in_place_type<LineItem>, LineItem{{px, plot.y}, {px, plot.y + plot.h}, grid_style(axes.x_axis(), false)});
        }
    }
    if (axes.y_axis().grid_enabled() && !cat_y) {
        for (double v : ra.y_ticks.minor) {
            const double py = ra.y.map(v);
            panel.under.emplace_back(std::in_place_type<LineItem>, LineItem{{plot.x, py}, {plot.x + plot.w, py}, grid_style(axes.y_axis(), true)});
        }
        for (const auto& t : ra.y_ticks.ticks) {
            const double py = ra.y.map(t.value);
            panel.under.emplace_back(std::in_place_type<LineItem>, LineItem{{plot.x, py}, {plot.x + plot.w, py}, grid_style(axes.y_axis(), false)});
        }
    }

    // An annotation marks a place in the plot. The part of it outside an
    // explicit range() is not drawn: it would lie over the axis labels, the
    // title or the next panel.
    const auto shows_x = [&](double value) {
        const double px = ra.x.has_position(value) ? ra.x.map(value) : -1.0;
        return px >= plot.x - 1e-6 && px <= plot.x + plot.w + 1e-6;
    };
    const auto shows_y = [&](double value) {
        const double py = ra.y.has_position(value) ? ra.y.map(value) : -1.0;
        return py >= plot.y - 1e-6 && py <= plot.y + plot.h + 1e-6;
    };
    const auto within_plot = [&](Point a, Point b) -> std::optional<LineItem> {
        const Point ends[] = {a, b};
        const RectF frame{plot.x - 1e-6, plot.y - 1e-6, plot.w + 2e-6, plot.h + 2e-6};
        for (const std::vector<Point>& part : clip_polyline(ends, frame))
            if (part.size() == 2) return LineItem{part[0], part[1], {}};
        return std::nullopt;
    };

    // The part of a shaded band that the plot shows, along the band's axis.
    const auto shown_span = [&](const Annotation& a) -> std::optional<std::pair<double, double>> {
        const bool along_x = a.kind == AnnotationKind::SpanX;
        const Scale& scale = along_x ? ra.x : ra.y;
        if (!scale.has_position(a.a) || !scale.has_position(a.b)) return std::nullopt;
        const double start = along_x ? plot.x : plot.y;
        const double end = start + (along_x ? plot.w : plot.h);
        const auto [low, high] = std::minmax({scale.map(a.a), scale.map(a.b)});
        const double from = std::max(low, start);
        const double to = std::min(high, end);
        if (to < from) return std::nullopt;
        return std::pair{from, to};
    };

    // Span annotations sit behind data marks.
    for (const auto& a : axes.annotations()) {
        const Color c = a.color.value_or(theme.muted_text_color);
        ShapeStyle span_style;
        span_style.fill = c.with_alpha(0.10);
        const bool along_x = a.kind == AnnotationKind::SpanX;
        if (!along_x && a.kind != AnnotationKind::SpanY) continue;
        const auto band = shown_span(a);
        if (!band) continue;
        const double from = band->first;
        const double size = band->second - from;
        panel.under.emplace_back(std::in_place_type<RectItem>,
                                 RectItem{along_x ? RectF{from, plot.y, size, plot.h}
                                                  : RectF{plot.x, from, plot.w, size},
                                          span_style});
    }

    // -- series geometry -----------------------------------------------------
    // Bar column assignment: every non-stacked bar series gets its own column;
    // all stacked bar series share one column.
    std::size_t nonstacked_bars = 0;
    bool any_stacked = false;
    for (const auto& s : axes.series_list()) {
        if (!s->is_visible() || !s->is_bar_like()) continue;
        const auto* bar = dynamic_cast<const BarSeries*>(s.get());
        if (bar && bar->is_stacked())
            any_stacked = true;
        else
            ++nonstacked_bars;
    }
    const std::size_t bar_columns = nonstacked_bars + (any_stacked ? 1 : 0);

    std::vector<double> stack_pos, stack_neg;
    // Stack bases and area tops stay alive for the overlay pass below, which
    // replays each stacked series' context; reserving keeps the pointers
    // into them stable.
    std::vector<std::vector<double>> stack_bases;
    stack_bases.reserve(axes.series_list().size());
    std::vector<double> bar_totals;               // per-category totals (100% stacks)
    const bool percent_bars = stacked_bar_percent_mode(axes, ra.slots, bar_totals);
    std::vector<std::vector<double>> row_totals; // the same, by each series' own rows
    row_totals.reserve(axes.series_list().size());

    // Stacked area bookkeeping (per-point cumulative sums).
    const std::vector<const AreaSeries*> stacked_areas = stacked_area_series(axes);
    const bool percent_areas =
        !stacked_areas.empty() && stacked_areas.front()->is_percent_stacked();
    const std::vector<double> area_totals =
        percent_areas ? stacked_area_totals(stacked_areas) : std::vector<double>{};
    std::vector<double> area_pos, area_neg;
    std::vector<std::vector<double>> area_stack_keep; // bases and tops, kept alive
    area_stack_keep.reserve(stacked_areas.size() * 2); // stable pointers

    std::vector<std::pair<const Series*, detail::GeomContext>> overlays;
    std::vector<detail::PointLabelRequest> point_labels;
    detail::LabelSurroundings around;
    around.plot = plot;
    const bool labels_points =
        std::any_of(axes.series_list().begin(), axes.series_list().end(), [](const auto& s) {
            return s->is_visible() && s->requests_point_labels();
        });
    std::size_t color_index = 0;
    std::size_t bar_index = 0;
    for (std::size_t n = 0; n < axes.series_list().size(); ++n) {
        const auto& s = axes.series_list()[n];
        if (!s->is_visible()) {
            ++color_index;
            continue;
        }
        const auto* bar = dynamic_cast<const BarSeries*>(s.get());
        const bool stacked = bar && bar->is_stacked();
        const auto* area = dynamic_cast<const AreaSeries*>(s.get());
        const bool area_stacked = area && area->is_stacked();

        detail::GeomContext ctx{s->uses_x2() && ra.has_x2 ? ra.x2 : ra.x,
                                s->uses_y2() && ra.has_y2 ? ra.y2 : ra.y,
                                theme,
                                s->explicit_color() ? *s->explicit_color()
                                                    : theme.series_color(color_index),
                                s->stroke_width_or(theme.series_stroke_width),
                                stacked ? nonstacked_bars : bar_index,
                                std::max<std::size_t>(bar_columns, 1),
                                nullptr};
        ctx.point_labels = &point_labels;
        ctx.left_out = opts.unplaced;
        ctx.marker_bounds = &around.marks;
        ctx.bold = s->is_bold();
        ctx.edge_marks = &panel.edge_marks;
        if (s->wants_category_x()) ctx.x_slots = &ra.slots[n].x;
        if (s->wants_category_y()) ctx.y_slots = &ra.slots[n].y;
        if (labels_points) ctx.stroke_segments = &around.lines;
        if (s->is_bar_like() && !stacked) ++bar_index;

        if (stacked) {
            std::vector<double> vals = bar->values();
            const auto slot = [&](std::size_t row) { return bar_slot(*bar, ra.slots[n], row); };
            if (percent_bars) {
                std::vector<double> totals(vals.size(), 0.0);
                for (std::size_t i = 0; i < vals.size(); ++i) {
                    if (slot(i) < bar_totals.size()) totals[i] = bar_totals[slot(i)];
                    if (std::isfinite(vals[i]))
                        vals[i] = totals[i] > 0.0 ? vals[i] / totals[i] * 100.0 : 0.0;
                }
                row_totals.push_back(std::move(totals));
                ctx.stack_totals = &row_totals.back();
            }
            std::vector<double> base(vals.size(), 0.0);
            for (std::size_t i = 0; i < vals.size(); ++i) {
                const bool negative = std::isfinite(vals[i]) && vals[i] < 0;
                double& sum = stack_sum(negative ? stack_neg : stack_pos, slot(i));
                base[i] = sum;
                if (std::isfinite(vals[i])) sum += vals[i];
            }
            stack_bases.push_back(std::move(base));
            ctx.stack_base = &stack_bases.back();
        }

        if (area_stacked) {
            const auto& ys = area->y_data();
            const std::size_t count = ys.size();
            if (area_pos.size() < count) {
                area_pos.resize(count, 0.0);
                area_neg.resize(count, 0.0);
            }
            std::vector<double> base(count, 0.0), top(count, 0.0);
            for (std::size_t i = 0; i < count; ++i) {
                double v = ys[i];
                if (percent_areas) {
                    const double total = i < area_totals.size() ? area_totals[i] : 0.0;
                    v = total > 0.0 ? v / total * 100.0 : 0.0;
                }
                double& acc = v >= 0.0 ? area_pos[i] : area_neg[i];
                base[i] = acc;
                acc += v;
                top[i] = acc;
            }
            area_stack_keep.push_back(std::move(base));
            ctx.stack_base = &area_stack_keep.back();
            area_stack_keep.push_back(std::move(top));
            ctx.stack_top = &area_stack_keep.back();
        }

        const std::size_t first_mark = panel.marks.size();
        const std::size_t first_edge_mark = panel.edge_marks.size();
        s->build_geometry(ctx, panel.marks);
        keep_within_reach(panel.marks, first_mark);
        add_series_hits(panel, *s, panel.marks, first_mark, panel.clip);
        add_series_hits(panel, *s, panel.edge_marks, first_edge_mark, std::nullopt);
        if (stacked || area_stacked) overlays.emplace_back(s.get(), ctx);
        ++color_index;
    }
    // Marks that lie above every series' body (a stack's error whiskers).
    const std::size_t first_overlay = panel.marks.size();
    for (const auto& [series, ctx] : overlays) series->build_overlay_geometry(ctx, panel.marks);
    keep_within_reach(panel.marks, first_overlay);
    // A note is kept inside the panel's cell, where the canvas or the next
    // panel begins.
    const auto add_note = [&](TextItem label) {
        const RectF box = text_bounds(label, tm);
        label.pos.x += std::max(0.0, cell.x - box.x) -
                       std::max(0.0, std::min(box.x + box.w - (cell.x + cell.w), box.x - cell.x));
        label.pos.y += std::max(0.0, cell.y - box.y) -
                       std::max(0.0, std::min(box.y + box.h - (cell.y + cell.h), box.y - cell.y));
        keep_readable(label, panel.marks, theme, tm);
        panel.over.emplace_back(std::in_place_type<TextItem>, std::move(label));
    };

    // Line annotations sit above data marks but below axes and labels.
    for (const auto& a : axes.annotations()) {
        const Color c = a.color.value_or(theme.muted_text_color);
        const bool span_x = a.kind == AnnotationKind::SpanX;
        if (span_x || a.kind == AnnotationKind::SpanY) {
            const auto band = shown_span(a);
            if (!band || a.label.empty()) continue;
            // At the top of the band; of a horizontal one, at its right end.
            TextItem label;
            label.text = a.label;
            label.font = theme.tick_font();
            label.color = c;
            label.valign = VAlign::Top;
            if (span_x) {
                const double half = tm.measure(label.text, label.font).width / 2.0 + 2.0;
                const double middle = (band->first + band->second) / 2.0;
                label.pos = {std::max(plot.x + half, std::min(middle, plot.x + plot.w - half)),
                             plot.y + 4.0};
                label.halign = HAlign::Center;
            } else {
                label.pos = {plot.x + plot.w - 4.0, band->first + 3.0};
                label.halign = HAlign::Right;
            }
            add_note(std::move(label));
            continue;
        }
        ShapeStyle style;
        style.stroke = c;
        style.stroke_width = 1.1;
        style.dash = DashPattern{{4.0, 3.0}};
        if (a.kind == AnnotationKind::HLine) {
            if (!shows_y(a.a)) continue;
            const double y = ra.y.map(a.a);
            panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{plot.x, y}, {plot.x + plot.w, y}, style});
            if (!a.label.empty()) {
                TextItem label;
                label.pos = {plot.x + plot.w - 4.0, y - 3.0};
                label.text = a.label;
                label.font = theme.tick_font();
                label.color = c;
                label.halign = HAlign::Right;
                label.valign = VAlign::Bottom;
                add_note(std::move(label));
            }
        } else if (a.kind == AnnotationKind::VLine) {
            if (!shows_x(a.a)) continue;
            const double x = ra.x.map(a.a);
            panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{x, plot.y}, {x, plot.y + plot.h}, style});
            if (!a.label.empty()) {
                TextItem label;
                label.text = a.label;
                label.font = theme.tick_font();
                label.color = c;
                label.halign = HAlign::Left;
                label.rotation = 90.0;
                // The text runs top to bottom, so its local "above the
                // baseline" side faces right: a Bottom anchor puts the whole
                // text box to the right of the line, a Top anchor to the
                // left. The label sits beside the line, never on it, and
                // flips to the left when the right side would leave the plot.
                constexpr double kGap = 3.0;
                const double text_height = label.font.size * 1.2;
                if (x + kGap + text_height > plot.x + plot.w && x - kGap - text_height >= plot.x) {
                    label.pos = {x - kGap, plot.y + 4.0};
                    label.valign = VAlign::Top;
                } else {
                    label.pos = {x + kGap, plot.y + 4.0};
                    label.valign = VAlign::Bottom;
                }
                add_note(std::move(label));
            }
        } else if (a.kind == AnnotationKind::Text) {
            if (!shows_x(a.a) || !shows_y(a.b)) continue;
            TextItem label;
            label.pos = {ra.x.map(a.a) + a.dx, ra.y.map(a.b) + a.dy};
            label.text = a.label;
            label.font = theme.tick_font();
            label.color = c;
            label.halign = HAlign::Center;
            label.valign = VAlign::Middle;
            add_note(std::move(label));
        } else if (a.kind == AnnotationKind::Arrow) {
            if (!ra.x.has_position(a.a) || !ra.y.has_position(a.b) || !shows_x(a.c) ||
                !shows_y(a.d))
                continue; // it points at something that is not in the picture
            const Point head{ra.x.map(a.c), ra.y.map(a.d)};
            Point tail{ra.x.map(a.a), ra.y.map(a.b)};
            if (const auto shaft = within_plot(tail, head)) tail = shaft->a;
            ShapeStyle shaft;
            shaft.stroke = c;
            shaft.stroke_width = 1.4;
            panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{tail, head, shaft});
            // Arrowhead: a filled triangle at the head, pointing tail→head.
            const double hx = head.x - tail.x, hy = head.y - tail.y;
            const double len = std::sqrt(hx * hx + hy * hy);
            if (len > 1e-9) {
                const double ux = hx / len, uy = hy / len;
                const double head_len = 9.0, head_half = 4.0;
                const Point base{head.x - ux * head_len, head.y - uy * head_len};
                ShapeStyle fill;
                fill.fill = c;
                panel.over.emplace_back(std::in_place_type<PolygonItem>, PolygonItem{{head,
                                                  {base.x - uy * head_half, base.y + ux * head_half},
                                                  {base.x + uy * head_half, base.y - ux * head_half}},
                                                 fill});
            }
            if (!a.label.empty()) {
                // Label at the tail, nudged away from the head so it clears
                // the shaft; alignment follows the nudge direction.
                const double tx = tail.x - head.x, ty = tail.y - head.y;
                const double tlen = std::sqrt(tx * tx + ty * ty);
                const double nx = tlen > 1e-9 ? tx / tlen : 0.0;
                const double ny = tlen > 1e-9 ? ty / tlen : -1.0;
                TextItem label;
                label.pos = {tail.x + nx * 4.0, tail.y + ny * 4.0};
                label.text = a.label;
                label.font = theme.tick_font();
                label.color = c;
                label.halign =
                    nx > 0.3 ? HAlign::Left : (nx < -0.3 ? HAlign::Right : HAlign::Center);
                label.valign =
                    ny > 0.3 ? VAlign::Top : (ny < -0.3 ? VAlign::Bottom : VAlign::Middle);
                add_note(std::move(label));
            }
        } else if (a.kind == AnnotationKind::Callout) {
            if (!shows_x(a.a) || !shows_y(a.b)) continue;
            const Point anchor{ra.x.map(a.a), ra.y.map(a.b)};
            // The label goes to the side asked for, or to the other one where
            // it would leave the panel and has room there.
            const TextMetrics size = tm.measure(a.label, theme.tick_font());
            const auto side = [](double from, double offset, double extent, double lo, double hi) {
                const auto fits = [&](double d) {
                    const double end = from + d + (d >= 0.0 ? extent : -extent);
                    return end >= lo && end <= hi;
                };
                return fits(offset) || !fits(-offset) ? offset : -offset;
            };
            const double dx = side(anchor.x, a.dx, size.width + 3.0, cell.x, cell.x + cell.w);
            const double dy = side(anchor.y, a.dy, size.height / 2.0, cell.y, cell.y + cell.h);
            const Point tip{anchor.x + dx, anchor.y + dy};
            ShapeStyle leader;
            leader.stroke = c;
            leader.stroke_width = 1.0;
            panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{anchor, tip, leader});
            // A small filled dot marks the anchored point.
            ShapeStyle dot;
            dot.fill = c;
            panel.over.emplace_back(std::in_place_type<CircleItem>, CircleItem{anchor, 2.0, dot});
            if (!a.label.empty()) {
                TextItem label;
                label.pos = {tip.x + (dx >= 0.0 ? 3.0 : -3.0), tip.y};
                label.text = a.label;
                label.font = theme.tick_font();
                label.color = c;
                label.halign = dx >= 0.0 ? HAlign::Left : HAlign::Right;
                label.valign = VAlign::Middle;
                add_note(std::move(label));
            }
        } else if (a.kind == AnnotationKind::SigBracket) {
            // A solid bracket: horizontal bar at height y, end ticks dropping
            // toward the marks (downward in pixel space), star/p label above.
            if (!ra.x.has_position(a.a) || !ra.x.has_position(a.c) || !shows_y(a.b)) continue;
            const double y = ra.y.map(a.b);
            const auto bar = within_plot({ra.x.map(a.a), y}, {ra.x.map(a.c), y});
            if (!bar) continue;
            const double x0 = bar->a.x;
            const double x1 = bar->b.x;
            const double drop = a.d > 0.0 ? a.d : 6.0;
            ShapeStyle bracket;
            bracket.stroke = a.color.value_or(theme.text_color);
            bracket.stroke_width = 1.1;
            panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{x0, y}, {x1, y}, bracket});
            if (shows_x(a.a))
                panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{x0, y}, {x0, y + drop}, bracket});
            if (shows_x(a.c))
                panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{x1, y}, {x1, y + drop}, bracket});
            if (!a.label.empty()) {
                TextItem label;
                label.pos = {(x0 + x1) / 2.0, y - 2.0};
                label.text = a.label;
                label.font = theme.tick_font();
                label.color = a.color.value_or(theme.text_color);
                label.halign = HAlign::Center;
                label.valign = VAlign::Bottom;
                add_note(std::move(label));
            }
        }
    }

    // Point labels once every series and every note stands, so each keeps clear
    // of all of them. Leader lines sit below the text.
    for (const SceneItem& item : panel.over) {
        if (const auto* note = std::get_if<TextItem>(&item))
            around.texts.push_back(text_bounds(*note, tm, 2.0));
        else if (const auto* line = std::get_if<LineItem>(&item))
            around.lines.push_back({line->a, line->b, line->style.stroke_width / 2.0, true});
    }
    const Color default_leader_color{theme.muted_text_color.r, theme.muted_text_color.g,
                                     theme.muted_text_color.b, 0.65};
    detail::PlacedPointLabels placed_labels =
        detail::place_point_labels(point_labels, around, theme.tick_font(), theme.muted_text_color,
                                   axes.point_label_options(), default_leader_color, tm);
    for (LineItem& leader : placed_labels.leaders)
        panel.marks.emplace_back(std::in_place_type<LineItem>, std::move(leader));
    for (TextItem& label : placed_labels.labels) keep_readable(label, panel.marks, theme, tm);
    for (TextItem& label : placed_labels.labels)
        panel.marks.emplace_back(std::in_place_type<TextItem>, std::move(label));
    // On a mark at the edge of the plot, which is not cut either.
    for (TextItem& label : placed_labels.on_marks)
        panel.edge_marks.emplace_back(std::in_place_type<TextItem>, std::move(label));
    if (opts.unplaced != nullptr)
        opts.unplaced->insert(opts.unplaced->end(), placed_labels.unplaced.begin(),
                              placed_labels.unplaced.end());

    // -- axis spines and ticks -------------------------------------------------
    const ShapeStyle axis_style = stroke_style(theme.axis_color, theme.axis_stroke_width);
    const double bottom_y = plot.y + plot.h;
    const double right_x = plot.x + plot.w;

    panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{plot.x, plot.y}, {plot.x, bottom_y}, axis_style});
    panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{plot.x, bottom_y}, {right_x, bottom_y}, axis_style});
    if (theme.draw_axis_frame || ra.has_y2) {
        panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{right_x, plot.y}, {right_x, bottom_y}, axis_style});
    }
    if (theme.draw_axis_frame || ra.has_x2) {
        panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{plot.x, plot.y}, {right_x, plot.y}, axis_style});
    }

    // A name on a category axis that has no room is reported.
    const auto name_left_out = [&](const Scale& scale, const std::string& name) {
        if (scale.kind() == ScaleKind::Category && opts.unplaced != nullptr)
            opts.unplaced->push_back(name);
    };

    // x ticks and labels (shared axes keep the marks, drop the text)
    const std::vector<bool> x_tick_labels =
        rotate_x_labels && ra.x.kind() == ScaleKind::Category
            ? category_label_mask(ra.x_ticks.ticks.size(), ra.x.band_width(), tick_font, true)
            : std::vector<bool>(ra.x_ticks.ticks.size(), true);
    for (std::size_t i = 0; i < ra.x_ticks.ticks.size(); ++i) {
        const Tick& t = ra.x_ticks.ticks[i];
        const double px = ra.x.map(t.value);
        panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{px, bottom_y}, {px, bottom_y + theme.tick_length}, axis_style});
        if (opts.suppress_x_text || hide_x_tick_text) continue;
        if (!x_tick_labels[i]) {
            name_left_out(ra.x, t.label);
            continue;
        }
        panel.over.emplace_back(std::in_place_type<TextItem>,
            x_tick_label(t.label, tick_font, theme.text_color,
                         {px, bottom_y + theme.tick_length + tick_gap}, rotate_x_labels));
    }
    for (double v : ra.x_ticks.minor) {
        const double px = ra.x.map(v);
        panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{px, bottom_y}, {px, bottom_y + theme.tick_length * 0.6}, axis_style});
    }
    // A mirrored axis carries one zero per half: a tick mark and label
    // at each inner edge of the centre gap (its tick set excludes zero).
    if (ra.x.kind() == ScaleKind::Mirrored) {
        const auto [zero_lo, zero_hi] = ra.x.center_edges();
        const std::string& f = axes.x_axis().tick_format_text();
        const std::string zero_label = f.empty() ? "0" : format_with(f, 0.0);
        for (const double px : {zero_lo, zero_hi}) {
            panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{px, bottom_y}, {px, bottom_y + theme.tick_length}, axis_style});
            if (opts.suppress_x_text) continue;
            TextItem label;
            label.text = zero_label;
            label.font = tick_font;
            label.color = theme.text_color;
            label.pos = {px, bottom_y + theme.tick_length + tick_gap};
            label.halign = HAlign::Center;
            label.valign = VAlign::Top;
            panel.over.emplace_back(std::in_place_type<TextItem>, std::move(label));
        }
    }

    // y ticks and labels
    const auto y_tick_labels = vertical_tick_label_mask(axes.y_axis(), ra.y, ra.y_ticks, tick_font, tm);
    for (std::size_t i = 0; i < ra.y_ticks.ticks.size(); ++i) {
        const auto& t = ra.y_ticks.ticks[i];
        const double py = ra.y.map(t.value);
        panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{plot.x - theme.tick_length, py}, {plot.x, py}, axis_style});
        if (opts.suppress_y_text || hide_y_tick_text) continue;
        if (!y_tick_labels[i]) {
            name_left_out(ra.y, t.label);
            continue;
        }
        TextItem label;
        label.pos = {plot.x - theme.tick_length - tick_gap, py};
        label.text = t.label;
        label.font = tick_font;
        label.color = theme.text_color;
        label.halign = HAlign::Right;
        label.valign = VAlign::Middle;
        panel.over.emplace_back(std::in_place_type<TextItem>, std::move(label));
    }
    for (double v : ra.y_ticks.minor) {
        const double py = ra.y.map(v);
        panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{plot.x - theme.tick_length * 0.6, py}, {plot.x, py}, axis_style});
    }

    // y2 ticks and labels
    if (ra.has_y2) {
        const auto y2_tick_labels = vertical_tick_label_mask(axes.y2_axis(), ra.y2, ra.y2_ticks, tick_font, tm);
        for (std::size_t i = 0; i < ra.y2_ticks.ticks.size(); ++i) {
            const auto& t = ra.y2_ticks.ticks[i];
            const double py = ra.y2.map(t.value);
            panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{right_x, py}, {right_x + theme.tick_length, py}, axis_style});
            if (!y2_tick_labels[i]) continue;
            TextItem label;
            label.pos = {right_x + theme.tick_length + tick_gap, py};
            label.text = t.label;
            label.font = tick_font;
            label.color = theme.text_color;
            label.halign = HAlign::Left;
            label.valign = VAlign::Middle;
            panel.over.emplace_back(std::in_place_type<TextItem>, std::move(label));
        }
        for (double v : ra.y2_ticks.minor) {
            const double py = ra.y2.map(v);
            panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{right_x, py}, {right_x + theme.tick_length * 0.6, py}, axis_style});
        }
    }

    // x2 ticks and labels (secondary/top x axis): the transpose of the y2
    // block — ticks extend up from the top spine, labels sit above them.
    // Like y2, x2 is never a shared axis, so it always keeps its text.
    if (ra.has_x2) {
        for (const auto& t : ra.x2_ticks.ticks) {
            const double px = ra.x2.map(t.value);
            panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{px, plot.y}, {px, plot.y - theme.tick_length}, axis_style});
            TextItem label;
            label.pos = {px, plot.y - theme.tick_length - tick_gap};
            label.text = t.label;
            label.font = tick_font;
            label.color = theme.text_color;
            label.halign = HAlign::Center;
            label.valign = VAlign::Bottom;
            panel.over.emplace_back(std::in_place_type<TextItem>, std::move(label));
        }
        for (double v : ra.x2_ticks.minor) {
            const double px = ra.x2.map(v);
            panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{px, plot.y}, {px, plot.y - theme.tick_length * 0.6}, axis_style});
        }
    }

    // -- axis labels and title ---------------------------------------------------
    // An outside legend on that same side is now the outermost margin
    // content (see append_legend / the GC1 derivation), so a label that
    // used to anchor flush against the cell edge must yield exactly the
    // extent the legend reserved on its side -- recomputed here from the
    // same inputs compute_frame used, so the two always agree.
    const auto legend_extent = [&](LegendPosition side, double available_cross) {
        return legend.position == side
                   ? outside_legend_extent(legend, legend_entries.size(), available_cross, cell)
                   : 0.0;
    };
    // Centred on the plot, moved only as far as a long label needs to stay on
    // the panel.
    const auto along_x = [&](double width) {
        return centered_within(plot.x + plot.w / 2.0, width, cell.x + pad, cell.x + cell.w - pad);
    };
    const LabelSpan sides =
        side_label_span(axes, cell, heading, !opts.suppress_x_text, theme, tm);
    const auto along_y = [&](double width) {
        return centered_within(plot.y + plot.h / 2.0, width, sides.lo, sides.hi);
    };
    const double x_room = axis_label_room(cell.w, theme);
    const double y_room = sides.length();

    if (!opts.suppress_x_text) {
        const TextBlock label = axis_label(axes.x_axis().display_label(), x_room, theme, tm);
        add_text_block(panel.over, label,
                       {along_x(label.width),
                        cell.y + cell.h - pad - legend_extent(LegendPosition::Bottom, plot.w)},
                       theme.text_color, HAlign::Center, VAlign::Bottom);
    }
    if (!opts.suppress_y_text) {
        const TextBlock label = axis_label(axes.y_axis().display_label(), y_room, theme, tm);
        add_text_block(panel.over, label,
                       {cell.x + pad + legend_extent(LegendPosition::Left, plot.h),
                        along_y(label.width)},
                       theme.text_color, HAlign::Center, VAlign::Top, -90.0);
    }
    if (ra.has_y2) {
        const TextBlock label = axis_label(axes.y2_axis().display_label(), y_room, theme, tm);
        add_text_block(panel.over, label,
                       {cell.x + cell.w - pad - legend_extent(LegendPosition::Right, plot.h),
                        along_y(label.width)},
                       theme.text_color, HAlign::Center, VAlign::Top, 90.0);
    }
    // The secondary (top) x axis label: horizontal, centred over the plot,
    // stacked directly beneath the heading (and below a Top legend when one
    // is present) — the transpose of the vertical y2 label at the right edge.
    if (ra.has_x2) {
        const TextBlock label = axis_label(axes.x2_axis().display_label(), x_room, theme, tm);
        add_text_block(panel.over, label,
                       {along_x(label.width), cell.y + pad +
                                                  legend_extent(LegendPosition::Top, plot.w) +
                                                  heading.height() + (heading.empty() ? 0.0 : 10.0)},
                       theme.text_color, HAlign::Center, VAlign::Top);
    }
    // The panel title and, stacked 3px below it, an optional subtitle in the
    // theme's muted color at the subtitle font size. The figure-level
    // metadata `title` (scene.meta_title -> SVG <title>/PDF /Title) is never
    // drawn; this heading block is the only rendered title/subtitle surface.
    add_heading(panel.over, heading, plot.x + plot.w / 2.0, cell, theme);

    if (colorbar_series) append_colorbar(panel.over, *colorbar_series, plot, theme);

    // -- legend ---------------------------------------------------------------
    append_legend(panel.over, panel.marks, legend_entries, cell, plot, legend, theme, tm,
                  opts.unplaced, top_axis_band(axes, ra, cell, theme, tm));

    return std::move(panel).build();
}

/// Pie/doughnut panel: no rectangular axes, ticks, or grid. Title,
/// legend, themes, and metadata behave exactly like Cartesian panels.
/// Plot-rect setup shared by the three non-Cartesian panel types
/// (pie/doughnut/funnel, radar, polar): a title-only top margin and a
/// uniform pad on the other sides, widened on whichever side an outside
/// legend claims -- the same reservation math compute_frame uses for
/// Cartesian panels (see outside_legend_extent).
RectF simple_plot_rect(const RectF& cell, const Theme& theme, const Heading& heading,
                       const LegendPlan& legend, std::size_t legend_count,
                       double labeled_inset = 0.0) {
    const double pad = theme.padding;
    // Mirrors compute_frame's top reservation.
    double top = pad + heading.height();
    if (!heading.empty()) top += 10.0;
    double bottom = pad;
    // Callout labels sit on both sides; reserve symmetrically so the pie
    // stays centred in the cell (it has no other legend then).
    double left = pad + labeled_inset, right = pad + labeled_inset;

    if (legend.position == LegendPosition::Left || legend.position == LegendPosition::Right) {
        const double available_h = std::max(10.0, cell.h - top - bottom);
        (legend.position == LegendPosition::Left ? left : right) +=
            outside_legend_extent(legend, legend_count, available_h, cell);
    } else if (is_outside_legend(legend.position)) {
        const double available_w = std::max(10.0, cell.w - left - right);
        (legend.position == LegendPosition::Top ? top : bottom) +=
            outside_legend_extent(legend, legend_count, available_w, cell);
    }

    return clamp_plot_rect(cell, left, top, right, bottom);
}

/// The widest a callout label may be: with one on either side, the pie keeps
/// the middle of the panel.
double callout_text_room(const RectF& cell) { return std::max(20.0, cell.w * 0.22); }

/// Draw the labels beside a pie and the lines to their slices: all of them for
/// LegendPosition::Labeled, else those too large for their slice.
/// Fully deterministic: slices are split into a right (dx>=0) and a left
/// column preserving draw order, each column is stable-sorted by anchor y
/// (ties keep draw order), then a two-pass vertical declutter spreads the
/// labels to a uniform pitch without any iterative/force-directed placement.
/// Where a column has more slices than lines of text fit, the smallest ones go
/// without a name and are added to `unplaced`.
void append_pie_callouts(std::vector<SceneItem>& over,
                         const std::vector<PieSeries::SliceCallout>& callouts,
                         Point center, double r_outer, const RectF& plot, double text_room,
                         const Theme& theme, const TextMeasurer& tm,
                         std::vector<std::string>& unplaced) {
    std::vector<const PieSeries::SliceCallout*> right, left;
    for (const auto& c : callouts) (c.dx >= 0.0 ? right : left).push_back(&c);

    const Font tick_font = theme.tick_font();
    const double H = tm.measure("Ag", tick_font).height + kLabeledLineGap;
    const double ymin = plot.y + H / 2.0;
    const double ymax = plot.y + plot.h - H / 2.0;

    const auto emit_column = [&](std::vector<const PieSeries::SliceCallout*>& col, bool is_right) {
        if (col.empty()) return;
        const double lines = std::floor(std::max(0.0, ymax - ymin) / H) + 1.0;
        while (static_cast<double>(col.size()) > lines) {
            const auto least = std::min_element(
                col.begin(), col.end(),
                [](const PieSeries::SliceCallout* a, const PieSeries::SliceCallout* b) {
                    return a->fraction < b->fraction;
                });
            unplaced.push_back((*least)->name);
            col.erase(least);
        }
        const std::size_t n = col.size();
        std::stable_sort(col.begin(), col.end(),
                         [](const PieSeries::SliceCallout* a, const PieSeries::SliceCallout* b) {
                             return a->anchor.y < b->anchor.y;
                         });
        // Two-pass declutter to a uniform pitch H, clamped to [ymin, ymax].
        std::vector<double> y(n);
        for (std::size_t i = 0; i < n; ++i) {
            const double ideal = col[i]->anchor.y;
            y[i] = (i == 0) ? std::max(ideal, ymin) : std::max(ideal, y[i - 1] + H);
        }
        if (y[n - 1] > ymax) {
            y[n - 1] = ymax;
            for (std::size_t i = n - 1; i-- > 0;) y[i] = std::min(y[i], y[i + 1] - H);
        }

        const double col_x = is_right ? center.x + r_outer + kLabeledStub + kLabeledConnector
                                      : center.x - r_outer - kLabeledStub - kLabeledConnector;
        const double text_dir = is_right ? 1.0 : -1.0;
        for (std::size_t i = 0; i < n; ++i) {
            const PieSeries::SliceCallout& c = *col[i];
            PolylineItem leader;
            leader.points = {c.anchor,
                             {c.anchor.x + kLabeledStub * c.dx, c.anchor.y + kLabeledStub * c.dy},
                             {col_x, y[i]}};
            leader.style = stroke_style(c.color, 1.2, LineCap::Round, LineJoin::Round);
            over.emplace_back(std::in_place_type<PolylineItem>, std::move(leader));

            TextItem label;
            label.pos = {col_x + text_dir * kLabeledTextGap, y[i]};
            label.text = shorten_text(c.text, tick_font, text_room, tm);
            label.font = tick_font;
            label.color = theme.text_color;
            label.halign = is_right ? HAlign::Left : HAlign::Right;
            label.valign = VAlign::Middle;
            over.emplace_back(std::in_place_type<TextItem>, std::move(label));
        }
    };
    emit_column(right, true);
    emit_column(left, false);
}

Group build_part_to_whole_panel(const Axes& axes, const RectF& cell, const Theme& theme,
                                const TextMeasurer& tm, std::vector<std::string>& unplaced) {
    detail::PanelLayers panel;

    std::size_t pie_count = 0;
    const Series* visible_series = nullptr;
    for (const auto& s : axes.series_list()) {
        if (s->is_visible()) {
            ++pie_count;
            visible_series = s.get();
        }
    }
    if (pie_count > 1) {
        throw Error(cworks::validation_failed(
            "only one part-to-whole series (pie, doughnut, funnel) per axes "
            "panel; use subplots for more"));
    }

    // legend: labeled is a pie/doughnut-only callout legend. A funnel panel is
    // also PartToWhole but is not a PieSeries, so reject it here. When the
    // smallest drawn slice is thinner than kMinLabeledSliceAngleDeg a leader is
    // ambiguous, so the whole panel deterministically falls back to a plain
    // right-side legend with normal inside-slice labels.
    const LegendPosition lp = axes.legend_position();
    const auto* pie = dynamic_cast<const PieSeries*>(visible_series);
    bool labeled_active = false;
    // The slices reach into every corner a legend could take inside the plot.
    LegendPosition effective_lp = lp == LegendPosition::Auto ? LegendPosition::Right : lp;
    double labeled_inset = 0.0;
    if (lp == LegendPosition::Labeled) {
        if (!pie) throw_labeled_not_pie(); // a funnel is PartToWhole but not a pie
        labeled_active = pie->min_slice_angle_deg() >= kMinLabeledSliceAngleDeg;
        if (labeled_active) {
            double max_w = 0.0;
            for (const std::string& t : pie->callout_texts())
                max_w = std::max(max_w, tm.measure(t, theme.tick_font()).width);
            max_w = std::min(max_w, callout_text_room(cell));
            labeled_inset = kLabeledStub + kLabeledConnector + kLabeledTextGap + max_w;
        } else {
            effective_lp = LegendPosition::Right; // fallback
        }
    }

    const Heading heading =
        fit_heading(axes.title_text(), axes.subtitle_text(), cell.w, theme, tm);
    const std::vector<LegendItemInfo> legend_entries = collect_legend_entries(axes, theme);
    const LegendPlan legend = plan_legend(labeled_active ? LegendPosition::Labeled : effective_lp,
                                          legend_entries, cell, theme, tm);
    // The names beside a pie, all of them or those that are too large for
    // their slice, stand in a column on either side of it. The room they take
    // makes the pie smaller, so that more may have to go outside.
    std::vector<PieSeries::SliceCallout> outside;
    RectF plot;
    Point pie_center;
    double pie_r_outer = 0.0;
    for (;;) {
        plot = simple_plot_rect(cell, theme, heading, legend, legend_entries.size(), labeled_inset);
        pie_center = {plot.x + plot.w / 2.0, plot.y + plot.h / 2.0};
        pie_r_outer = std::max(5.0, std::min(plot.w, plot.h) / 2.0 - 6.0);
        if (pie == nullptr || labeled_active) break;
        outside = pie->outside_labels(pie_center, pie_r_outer, theme);
        double widest = 0.0;
        for (const PieSeries::SliceCallout& label : outside)
            widest = std::max(widest, tm.measure(label.text, theme.tick_font()).width);
        const double inset = outside.empty() ? 0.0
                                             : kLabeledStub + kLabeledConnector + kLabeledTextGap +
                                                   std::min(widest, callout_text_room(cell));
        // Beside a pie in a wide panel there is room already.
        if (inset <= labeled_inset || plot.w / 2.0 + labeled_inset >= pie_r_outer + inset) break;
        labeled_inset = inset;
    }
    panel.clip = plot;

    if (theme.plot_background.a > 0.0) {
        ShapeStyle bg;
        bg.fill = theme.plot_background;
        panel.under.emplace_back(std::in_place_type<RectItem>, RectItem{plot, bg});
    }

    Scale sx = Scale::linear(0.0, 1.0);
    sx.set_pixel_range(plot.x, plot.x + plot.w);
    Scale sy = Scale::linear(0.0, 1.0);
    sy.set_pixel_range(plot.y + plot.h, plot.y);

    std::size_t color_index = 0;
    for (const auto& s : axes.series_list()) {
        if (!s->is_visible()) {
            ++color_index;
            continue;
        }
        detail::GeomContext ctx{sx,
                                sy,
                                theme,
                                s->explicit_color() ? *s->explicit_color()
                                                    : theme.series_color(color_index),
                                s->stroke_width_or(theme.series_stroke_width),
                                0,
                                1,
                                nullptr};
        ctx.polar_center = pie_center;
        ctx.polar_radius = pie_r_outer;
        ctx.pie_callout_labels = labeled_active;
        ctx.left_out = &unplaced;
        const std::size_t first_mark = panel.marks.size();
        s->build_geometry(ctx, panel.marks);
        add_series_hits(panel, *s, panel.marks, first_mark, panel.clip);
        ++color_index;
    }

    add_heading(panel.over, heading, plot.x + plot.w / 2.0, cell, theme);
    if (labeled_active) outside = pie->slice_callouts(pie_center, pie_r_outer, theme);
    append_pie_callouts(panel.over, outside, pie_center, pie_r_outer, plot,
                        callout_text_room(cell), theme, tm, unplaced);
    if (!labeled_active)
        append_legend(panel.over, panel.marks, legend_entries, cell, plot, legend, theme, tm,
                      &unplaced);
    return std::move(panel).build();
}

/// The rings of a round panel: at the round values of the scale, and at its
/// end, where a range set by hand need not have one. Without that ring the
/// chart would seem to end before its largest values.
TickSet ring_ticks(const Scale& scale, double hi) {
    TickSet rings = scale.ticks(5, "", false);
    std::erase_if(rings.ticks, [&](const Tick& t) { return t.value > hi; });
    const double last = rings.ticks.empty() ? -std::numeric_limits<double>::infinity()
                                            : rings.ticks.back().value;
    if (last >= hi - rings.step * 1e-6) return rings;
    rings.ticks.push_back({hi, {}});
    std::vector<double> values;
    for (const Tick& ring : rings.ticks) values.push_back(ring.value);
    std::vector<std::string> labels = value_labels(values);
    for (std::size_t i = 0; i < labels.size(); ++i) rings.ticks[i].label = std::move(labels[i]);
    return rings;
}

/// The numbers of a round panel's rings, right of its upward spoke. From the
/// outermost ring inwards, a number that would touch the last one is left out.
/// They are drawn over the series, whose areas have to be there already.
void label_rings(PanelLayers& panel, const TickSet& rings, const Scale& scale, double lo, double hi,
                 Point center, const Font& font, const Theme& theme, const TextMeasurer& tm) {
    std::optional<double> last;
    for (std::size_t i = rings.ticks.size(); i-- > 0;) {
        const Tick& tick = rings.ticks[i];
        if (tick.value < lo || tick.value > hi) continue;
        const double distance = scale.map(tick.value);
        if (last && distance > *last - font.size) continue;
        last = distance;
        TextItem label;
        label.pos = {center.x + 5.0, center.y - distance};
        label.text = tick.label;
        label.font = font;
        label.color = theme.muted_text_color;
        label.halign = HAlign::Left;
        label.valign = VAlign::Middle;
        keep_readable(label, panel.marks, theme, tm);
        panel.over.emplace_back(std::in_place_type<TextItem>, std::move(label));
    }
}

/// Radar panel: category spokes, straight-sided ring grid at nice radial
/// tick values, one polygon per series.
Group build_radar_panel(const Axes& axes, const RectF& cell, const Theme& theme,
                        const TextMeasurer& tm, std::vector<std::string>& unplaced) {
    detail::PanelLayers panel;
    reject_labeled_legend(axes);

    // Collect radar series and validate shared category order.
    std::vector<const RadarSeries*> radars;
    for (const auto& s : axes.series_list()) {
        if (!s->is_visible()) continue;
        const auto* radar = dynamic_cast<const RadarSeries*>(s.get());
        if (radar) radars.push_back(radar);
    }
    if (radars.empty()) throw Error(cworks::validation_failed(
        "radar axes contains no radar series"));
    const std::vector<std::string>& categories = radars.front()->categories();
    const CategoryAxis spokes(categories);
    std::vector<std::vector<std::size_t>> spoke_of; // per series, by its own order
    for (const RadarSeries* radar : radars) {
        std::string missing;
        std::optional<std::vector<std::size_t>> own = spokes.find(radar->categories(), missing);
        if (!own || own->size() != categories.size())
            throw Error(cworks::validation_failed(
                "all radar series in one axes must share the same categories" +
                (missing.empty() ? std::string() : "; '" + missing + "' is not in all of them")));
        spoke_of.push_back(std::move(*own));
    }

    // Radial range: explicit .range() wins, otherwise 0..nice data maximum.
    double lo = 0.0, hi = 1.0;
    bool have_explicit = false;
    for (const RadarSeries* radar : radars) {
        if (radar->explicit_range()) {
            lo = radar->explicit_range()->first;
            hi = radar->explicit_range()->second;
            have_explicit = true;
            break;
        }
    }
    if (!have_explicit) {
        Range data;
        data.include(0.0);
        for (const RadarSeries* radar : radars) {
            for (double v : radar->values()) data.include(v);
        }
        const NiceRange nice = nice_range(data.lo, data.hi, 5);
        lo = std::min(0.0, nice.lo);
        hi = nice.hi;
    }

    const Heading heading =
        fit_heading(axes.title_text(), axes.subtitle_text(), cell.w, theme, tm);
    const std::vector<LegendItemInfo> legend_entries = collect_legend_entries(axes, theme);
    const LegendPlan legend =
        plan_legend(axes.legend_position(), legend_entries, cell, theme, tm);
    const RectF plot =
        simple_plot_rect(cell, theme, heading, legend, legend_entries.size());
    panel.clip = plot;

    if (theme.plot_background.a > 0.0) {
        ShapeStyle bg;
        bg.fill = theme.plot_background;
        panel.under.emplace_back(std::in_place_type<RectItem>, RectItem{plot, bg});
    }

    // Leave room around the polygon for category labels.
    const Font tick_font = theme.tick_font();
    double label_w = 0.0;
    for (const auto& c : categories) {
        label_w = std::max(label_w, tm.measure(c, tick_font).width);
    }
    const double tick_h = tm.measure("0", tick_font).height;
    const Point center{plot.x + plot.w / 2.0, plot.y + plot.h / 2.0};
    const double radius = std::max(
        10.0, std::min(plot.w / 2.0 - label_w - 14.0, plot.h / 2.0 - tick_h - 14.0));

    Scale r_scale = Scale::linear(lo, hi);
    r_scale.set_pixel_range(0.0, radius);

    const std::size_t n = categories.size();
    // A whole turn split n ways, expressed in degrees rather than radians:
    // 360/n is exact for every spoke count a radar chart plausibly has
    // (3, 4, 5, 6, 8, 10, 12, ...), so a four-spoke radar puts its spokes
    // exactly on the axes instead of a rounding away from them.
    const auto spoke_degrees = [&](std::size_t i) {
        return 360.0 * static_cast<double>(i) / static_cast<double>(n);
    };
    const auto spoke_point = [&](std::size_t i, double r) {
        double sine = 0.0;
        double cosine = 0.0;
        ckplots::math::sincos_deg(spoke_degrees(i), sine, cosine);
        return Point{center.x + r * sine, center.y - r * cosine};
    };

    // Ring grid at radial tick values, spokes, and tick labels.
    TickSet r_ticks = ring_ticks(r_scale, hi);
    if (const int rings = radars.front()->ring_count(); rings > 0) {
        r_ticks = {};
        r_ticks.step = (hi - lo) / rings;
        std::vector<double> values;
        for (int i = 0; i <= rings; ++i) {
            // The last ring is the range's end itself, not a sum near it.
            const double value = i == rings ? hi : lo + r_ticks.step * i;
            r_ticks.ticks.push_back({value, {}});
            values.push_back(value);
        }
        std::vector<std::string> labels = detail::value_labels(values);
        for (std::size_t i = 0; i < labels.size(); ++i)
            r_ticks.ticks[i].label = std::move(labels[i]);
    }
    const bool circles = radars.front()->grid_shape() == RadarGrid::Circle;
    const ShapeStyle grid_style = stroke_style(theme.grid_color, theme.grid_stroke_width);
    for (const auto& t : r_ticks.ticks) {
        if (t.value <= lo || t.value > hi) continue;
        const double r = r_scale.map(t.value);
        if (circles) {
            panel.under.emplace_back(std::in_place_type<CircleItem>,
                                     CircleItem{center, r, grid_style});
            continue;
        }
        std::vector<Point> ring;
        ring.reserve(n);
        for (std::size_t i = 0; i < n; ++i) ring.push_back(spoke_point(i, r));
        // A closed path, not a polyline that repeats its first point: the
        // seam then carries the grid's join like every other vertex of the
        // ring, instead of two caps meeting at one spoke.
        PolygonItem closed;
        closed.points = std::move(ring);
        closed.style = grid_style;
        closed.style.fill.reset();
        panel.under.emplace_back(std::in_place_type<PolygonItem>, std::move(closed));
    }
    const ShapeStyle spoke_style = stroke_style(theme.grid_color, theme.grid_stroke_width);
    for (std::size_t i = 0; i < n; ++i) {
        panel.under.emplace_back(std::in_place_type<LineItem>, LineItem{center, spoke_point(i, radius), spoke_style});
    }
    // Category labels around the outside.
    for (std::size_t i = 0; i < n; ++i) {
        double sin_a = 0.0;
        double cos_a = 0.0;
        ckplots::math::sincos_deg(spoke_degrees(i), sin_a, cos_a);
        TextItem label;
        label.pos = {center.x + (radius + 10.0) * sin_a,
                     center.y - (radius + 10.0) * cos_a};
        label.text = categories[i];
        label.font = tick_font;
        label.color = theme.text_color;
        label.halign = sin_a > 0.3 ? HAlign::Left
                       : sin_a < -0.3 ? HAlign::Right
                                      : HAlign::Center;
        label.valign = cos_a > 0.3 ? VAlign::Bottom
                       : cos_a < -0.3 ? VAlign::Top
                                      : VAlign::Middle;
        panel.over.emplace_back(std::in_place_type<TextItem>, std::move(label));
    }

    // Series polygons.
    Scale sx = Scale::linear(0.0, 1.0);
    sx.set_pixel_range(plot.x, plot.x + plot.w);
    std::size_t radar_index = 0;
    std::size_t color_index = 0;
    for (const auto& s : axes.series_list()) {
        if (!s->is_visible()) {
            ++color_index;
            continue;
        }
        detail::GeomContext ctx{sx,
                                r_scale,
                                theme,
                                s->explicit_color() ? *s->explicit_color()
                                                    : theme.series_color(color_index),
                                s->stroke_width_or(theme.series_stroke_width),
                                0,
                                1,
                                nullptr};
        ctx.polar_center = center;
        ctx.polar_radius = radius;
        ctx.x_slots = &spoke_of[radar_index++];
        const std::size_t first_mark = panel.marks.size();
        s->build_geometry(ctx, panel.marks);
        keep_within_reach(panel.marks, first_mark);
        add_series_hits(panel, *s, panel.marks, first_mark, panel.clip);
        ++color_index;
    }
    label_rings(panel, r_ticks, r_scale, lo, hi, center, tick_font, theme, tm);

    add_heading(panel.over, heading, plot.x + plot.w / 2.0, cell, theme);
    append_legend(panel.over, panel.marks, legend_entries, cell, plot, legend, theme, tm,
                  &unplaced);
    return std::move(panel).build();
}

} // namespace

namespace {

// From the plot to the strip, across it, and on to its labels.
constexpr double kColorbarGap = 14.0;
constexpr double kColorbarStripW = 12.0;
constexpr double kColorbarLabelGap = 5.0;

/// The values at the two ends of a colorbar, and how they are written.
struct ColorbarEnds {
    double lo = 0.0;
    double hi = 0.0;
    std::string lo_label;
    std::string hi_label;
};

ColorbarEnds colorbar_ends(const ColorScale& scale, double data_min, double data_max) {
    ColorbarEnds ends;
    ends.lo = scale.minimum.value_or(data_min);
    ends.hi = scale.maximum.value_or(data_max);
    const double range[] = {ends.lo, ends.hi};
    check_drawable(range, "colour bar");
    std::vector<std::string> labels = value_labels({ends.lo, ends.hi});
    ends.lo_label = std::move(labels[0]);
    ends.hi_label = std::move(labels[1]);
    return ends;
}

} // namespace

double colorbar_width(const ColorScale& scale, double data_min, double data_max,
                      const Theme& theme, const TextMeasurer& tm) {
    // Bars with labels of a few digits all take the same room, so that charts
    // of one kind have plots of one size.
    constexpr double kUsual = 56.0;
    const ColorbarEnds ends = colorbar_ends(scale, data_min, data_max);
    const Font font = theme.tick_font();
    const double label_w =
        std::max(tm.measure(ends.lo_label, font).width, tm.measure(ends.hi_label, font).width);
    return std::max(kUsual, kColorbarGap + kColorbarStripW + kColorbarLabelGap + label_w);
}

// Shared colorbar drawing, reused by every value-encoded series (heatmap,
// contour, color-by scatter/bubble, above) and by the treemap and calendar
// charts' color-by-value legends (structured_chart_layout.cpp) — declared
// in internal.hpp since callers outside this translation unit need it.
void append_colorbar_scale(std::vector<SceneItem>& over, const ColorScale& scale,
                           double data_min, double data_max, const RectF& plot,
                           const Theme& theme) {
    ColorbarEnds ends = colorbar_ends(scale, data_min, data_max);
    const double x = plot.x + plot.w + kColorbarGap;
    const double y = plot.y + plot.h * 0.12;
    const double w = kColorbarStripW;
    const double h = plot.h * 0.76;
    constexpr int steps = 32;
    for (int i = 0; i < steps; ++i) {
        const double t0 = static_cast<double>(i) / steps;
        const double t1 = static_cast<double>(i + 1) / steps;
        const double value = ends.hi + (ends.lo - ends.hi) * (t0 + t1) / 2.0;
        ShapeStyle style;
        style.fill = scale.color(value, data_min, data_max);
        over.emplace_back(std::in_place_type<RectItem>, RectItem{{x, y + h * t0, w, h / steps + 0.5}, style});
    }
    ShapeStyle border;
    border.stroke = theme.axis_color;
    border.stroke_width = 0.8;
    over.emplace_back(std::in_place_type<RectItem>, RectItem{{x, y, w, h}, border});

    const Font tick_font = theme.tick_font();
    TextItem hi_label;
    hi_label.pos = {x + w + kColorbarLabelGap, y};
    hi_label.text = std::move(ends.hi_label);
    hi_label.font = tick_font;
    hi_label.color = theme.text_color;
    hi_label.halign = HAlign::Left;
    hi_label.valign = VAlign::Middle;
    over.emplace_back(std::in_place_type<TextItem>, std::move(hi_label));

    TextItem lo_label;
    lo_label.pos = {x + w + kColorbarLabelGap, y + h};
    lo_label.text = std::move(ends.lo_label);
    lo_label.font = tick_font;
    lo_label.color = theme.text_color;
    lo_label.halign = HAlign::Left;
    lo_label.valign = VAlign::Middle;
    over.emplace_back(std::in_place_type<TextItem>, std::move(lo_label));
}

/// Polar panel: continuous (theta, r) series over an angular grid
/// (spokes every 30 degrees, labels in degrees) with radial rings at
/// nice r ticks. Angles are counterclockwise from the positive x axis.
Group build_polar_panel(const Axes& axes, const RectF& cell, const Theme& theme,
                        const TextMeasurer& tm, std::vector<std::string>& unplaced) {
    detail::PanelLayers panel;
    reject_labeled_legend(axes);

    std::vector<const Series*> polars;
    for (const auto& s : axes.series_list()) {
        if (!s->is_visible()) continue;
        if (s->coordinate_system() == CoordinateSystem::Polar)
            polars.push_back(s.get());
    }
    if (polars.empty()) throw Error(cworks::validation_failed(
        "polar axes contains no polar series"));

    // Radial range: explicit .range() wins, otherwise 0..nice data maximum.
    double lo = 0.0, hi = 1.0;
    bool have_explicit = false;
    for (const Series* series : polars) {
        std::optional<std::pair<double, double>> range;
        if (const auto* polar = dynamic_cast<const PolarSeries*>(series))
            range = polar->explicit_range();
        else if (const auto* rose = dynamic_cast<const WindRoseSeries*>(series))
            range = rose->explicit_range();
        if (range) {
            lo = range->first;
            hi = range->second;
            have_explicit = true;
            break;
        }
    }
    if (!have_explicit) {
        Range data;
        data.include(0.0);
        for (const Series* series : polars) {
            const Extent extent = series->extent();
            if (!extent.valid) continue;
            data.include(extent.y_lo);
            data.include(extent.y_hi);
        }
        const NiceRange nice = nice_range(data.lo, data.hi, 5);
        lo = std::min(0.0, nice.lo);
        hi = nice.hi;
    }

    const Heading heading =
        fit_heading(axes.title_text(), axes.subtitle_text(), cell.w, theme, tm);
    const std::vector<LegendItemInfo> legend_entries = collect_legend_entries(axes, theme);
    const LegendPlan legend =
        plan_legend(axes.legend_position(), legend_entries, cell, theme, tm);
    const RectF plot =
        simple_plot_rect(cell, theme, heading, legend, legend_entries.size());
    panel.clip = plot;

    if (theme.plot_background.a > 0.0) {
        ShapeStyle bg;
        bg.fill = theme.plot_background;
        panel.under.emplace_back(std::in_place_type<RectItem>, RectItem{plot, bg});
    }

    // Room for the angle labels around the circle ("330°" is widest).
    const Font tick_font = theme.tick_font();
    const double angle_label_w = tm.measure("330°", tick_font).width;
    const double tick_h = tm.measure("0", tick_font).height;
    const Point center{plot.x + plot.w / 2.0, plot.y + plot.h / 2.0};
    const double radius =
        std::max(10.0, std::min(plot.w / 2.0 - angle_label_w - 14.0,
                                plot.h / 2.0 - tick_h - 14.0));

    Scale r_scale = Scale::linear(lo, hi);
    r_scale.set_pixel_range(0.0, radius);

    // Degrees throughout: the polar grid is laid out on whole degrees, and
    // in degrees the spokes at 0, 90, 180 and 270 land exactly on the axes.
    const auto at = [&](double angle_deg, double r_px) {
        double sine = 0.0;
        double cosine = 0.0;
        ckplots::math::sincos_deg(angle_deg, sine, cosine);
        return Point{center.x + r_px * cosine, center.y - r_px * sine};
    };

    // Rings at radial ticks, spokes every 30 degrees.
    const TickSet r_ticks = ring_ticks(r_scale, hi);
    const ShapeStyle grid_style = stroke_style(theme.grid_color, theme.grid_stroke_width);
    for (const auto& t : r_ticks.ticks) {
        if (t.value <= lo || t.value > hi) continue;
        ShapeStyle ring = grid_style;
        panel.under.emplace_back(std::in_place_type<CircleItem>, CircleItem{center, r_scale.map(t.value), ring});
    }
    for (int deg = 0; deg < 360; deg += 30) {
        panel.under.emplace_back(std::in_place_type<LineItem>, LineItem{center, at(deg, radius), grid_style});
    }

    // Angle labels in degrees around the outside.
    for (int deg = 0; deg < 360; deg += 30) {
        double sin_a = 0.0;
        double cos_a = 0.0;
        ckplots::math::sincos_deg(deg, sin_a, cos_a);
        TextItem label;
        label.pos = {center.x + (radius + 8.0) * cos_a, center.y - (radius + 8.0) * sin_a};
        label.text = std::to_string(deg) + "°";
        label.font = tick_font;
        label.color = theme.text_color;
        label.halign = cos_a > 0.3 ? HAlign::Left
                       : cos_a < -0.3 ? HAlign::Right
                                      : HAlign::Center;
        label.valign = sin_a > 0.3 ? VAlign::Bottom
                       : sin_a < -0.3 ? VAlign::Top
                                      : VAlign::Middle;
        panel.over.emplace_back(std::in_place_type<TextItem>, std::move(label));
    }

    // Series geometry. ctx.y carries the radial scale (like radar).
    Scale sx = Scale::linear(0.0, 1.0);
    sx.set_pixel_range(plot.x, plot.x + plot.w);
    std::size_t color_index = 0;
    for (const auto& s : axes.series_list()) {
        if (!s->is_visible()) {
            ++color_index;
            continue;
        }
        detail::GeomContext ctx{sx,
                                r_scale,
                                theme,
                                s->explicit_color() ? *s->explicit_color()
                                                    : theme.series_color(color_index),
                                s->stroke_width_or(theme.series_stroke_width),
                                0,
                                1,
                                nullptr};
        ctx.polar_center = center;
        ctx.polar_radius = radius;
        const std::size_t first_mark = panel.marks.size();
        s->build_geometry(ctx, panel.marks);
        add_series_hits(panel, *s, panel.marks, first_mark, panel.clip);
        ++color_index;
    }
    label_rings(panel, r_ticks, r_scale, lo, hi, center, tick_font, theme, tm);

    add_heading(panel.over, heading, plot.x + plot.w / 2.0, cell, theme);
    append_legend(panel.over, panel.marks, legend_entries, cell, plot, legend, theme, tm,
                  &unplaced);
    return std::move(panel).build();
}

/// One shared scale from the panels' independently resolved scales:
/// numeric domains take the union range, category domains merge their
/// labels in first-seen order. Scale kinds must match.
/// The one scale kind the panels agree on, or the refusal that says they do not.
///
/// `axis_name` is the option a reader would go and change — "x_extent" — so a
/// diagnostic names the thing that was written rather than the thing that was
/// computed.
ScaleKind agreed_kind(const std::vector<const Scale*>& scales, const char* axis_name) {
    const ScaleKind kind = scales.front()->kind();
    for (const Scale* s : scales) {
        if (s->kind() != kind) {
            throw Error(cworks::validation_failed(
                std::string("figure.") + axis_name + "_extent: subplot panels mix incompatible " +
                axis_name + " scales (linear/log/datetime/category must match across panels)"));
        }
    }
    return kind;
}

/// A scale of the panels' agreed kind spanning [lo, hi].
///
/// The span comes from the caller because the two policies that give a grid one
/// domain differ in nothing else: `Union` computes it from the panels, `Pinned`
/// reads it off the author's own range, and everything after that — which
/// transform, which linthresh, which custom scale — is the same question.
Scale scale_over(const std::vector<const Scale*>& scales, ScaleKind kind, double lo, double hi,
                 const char* axis_name) {
    switch (kind) {
    case ScaleKind::Log10:
        return Scale::log10(lo, hi);
    case ScaleKind::Log2:
        return Scale::log2(lo, hi);
    case ScaleKind::Ln:
        return Scale::ln(lo, hi);
    case ScaleKind::Symlog:
        return Scale::symlog(lo, hi, scales.front()->linthresh());
    case ScaleKind::DateTime:
        return Scale::datetime(lo, hi);
    case ScaleKind::Custom: {
        const std::string& name = scales.front()->transform_name();
        for (const Scale* s : scales) {
            if (s->transform_name() != name) {
                throw Error(cworks::validation_failed(
                    std::string("figure.") + axis_name +
                    "_extent: subplot panels use different custom scales ('" + name + "' vs '" +
                    s->transform_name() + "')"));
            }
        }
        return Scale::transform(name, lo, hi);
    }
    case ScaleKind::Mirrored:
        return Scale::mirrored(std::max(std::abs(lo), std::abs(hi)));
    default:
        return Scale::linear(lo, hi);
    }
}

Scale union_scale(const std::vector<const Scale*>& scales, const char* axis_name) {
    const ScaleKind kind = agreed_kind(scales, axis_name);
    if (kind == ScaleKind::Category) {
        CategoryAxis merged;
        for (const Scale* s : scales) merged.place(s->categories());
        return Scale::category(merged.names());
    }
    double lo = scales.front()->domain_lo();
    double hi = scales.front()->domain_hi();
    for (const Scale* s : scales) {
        lo = std::min(lo, s->domain_lo());
        hi = std::max(hi, s->domain_hi());
    }
    Scale s = scale_over(scales, kind, lo, hi, axis_name);
    if (kind == ScaleKind::Linear) {
        // Merge the frames (breathing room) and the tick domains (nice bounds)
        // separately, so a shared linear axis keeps stable ticks too.
        double tlo = scales.front()->tick_domain_lo();
        double thi = scales.front()->tick_domain_hi();
        for (const Scale* sc : scales) {
            tlo = std::min(tlo, sc->tick_domain_lo());
            thi = std::max(thi, sc->tick_domain_hi());
        }
        s.set_tick_domain(tlo, thi);
    }
    return s;
}

/// The scale a `Pinned` axis puts on every panel: the author's range, exactly.
///
/// No breathing room and no nice bounds, on purpose — those are what a scale
/// does when it is inferring a domain from data, and this domain was stated.
/// An author who writes [0, 100] and gets an axis to 105 has been given a
/// different answer to the one question this policy exists to settle.
///
/// A category axis is refused rather than approximated: a range of numbers
/// says nothing about which categories the panels should hold in common, and
/// unioning them is what `Union` is for.
Scale pinned_scale(const std::vector<const Scale*>& scales, std::pair<double, double> range,
                   const char* axis_name) {
    const ScaleKind kind = agreed_kind(scales, axis_name);
    if (kind == ScaleKind::Category) {
        throw Error(cworks::validation_failed(
            std::string("figure.") + axis_name +
            "_extent: a category axis cannot be pinned to a numeric range; write union to hold "
            "the panels' categories in common"));
    }
    Scale s = scale_over(scales, kind, range.first, range.second, axis_name);
    if (kind == ScaleKind::Linear) s.set_tick_domain(range.first, range.second);
    return s;
}

AxisDomains resolve_axis_domains(const Figure& fig, const AxisExtent& x_extent,
                                 const AxisExtent& y_extent) {
    if (!x_extent.shared() && !y_extent.shared()) return {};
    if (fig.has_structured_chart())
        throw Error(cworks::validation_failed("shared domains require Cartesian chart panels"));

    std::vector<ResolvedAxes> resolved;
    resolved.reserve(static_cast<std::size_t>(fig.subplot_rows()) * fig.subplot_cols());
    for (int r = 0; r < fig.subplot_rows(); ++r) {
        for (int c = 0; c < fig.subplot_cols(); ++c) {
            const Axes& axes = fig.axes(r, c);
            if (panel_coordinate_system(axes) != CoordinateSystem::Cartesian) {
                throw Error(cworks::validation_failed(
                    "figure.x_extent/y_extent require Cartesian subplot panels "
                    "(pie, doughnut, funnel, radar, and polar panels have no axis to share)"));
            }
            resolved.push_back(resolve_scales(axes));
        }
    }
    const auto domain_of = [&resolved](const AxisExtent& extent, auto member,
                                       const char* axis_name) {
        std::vector<const Scale*> scales;
        scales.reserve(resolved.size());
        for (const auto& ra : resolved) scales.push_back(&(ra.*member));
        return extent.policy == ExtentPolicy::Pinned
                   ? pinned_scale(scales, *extent.range, axis_name)
                   : union_scale(scales, axis_name);
    };
    AxisDomains shared;
    if (x_extent.shared()) shared.x = domain_of(x_extent, &ResolvedAxes::x, "x");
    if (y_extent.shared()) shared.y = domain_of(y_extent, &ResolvedAxes::y, "y");

    return shared;
}

void merge_axis_domains(AxisDomains& accumulated, const AxisDomains& next) {
    const auto merge = [](std::optional<Scale>& target, const std::optional<Scale>& scale,
                          const char* axis) {
        if (!scale) return;
        if (!target) {
            target = scale;
            return;
        }
        target = union_scale({&*target, &*scale}, axis);
    };
    merge(accumulated.x, next.x, "x");
    merge(accumulated.y, next.y, "y");
}

Scene build_scene(const Figure& fig, const AxisDomains& held) {
    const Theme& theme = fig.current_theme();
    const TextMeasurer& tm = default_text_measurer();

    Scene scene;
    scene.width = fig.width();
    scene.height = fig.height();
    scene.background = theme.page_background;

    scene.meta_title =
        !fig.metadata().title.empty() ? fig.metadata().title : fig.axes().title_text();
    scene.meta_label = "Chart";
    scene.meta_role_description = "chart";
    scene.meta_description = !fig.metadata().description.empty() ? fig.metadata().description
                                                                 : fig.metadata().alt_text;
    scene.meta_extra = fig.metadata().extra;
    if (!fig.compatibility_profile().empty()) {
        scene.meta_generator =
            "cplot-version: " CPLOT_VERSION "; compatibility: " + fig.compatibility_profile();
    }
    if (fig.physical_size()) {
        scene.svg_width_attr = fig.physical_size()->first.svg_attribute();
        scene.svg_height_attr = fig.physical_size()->second.svg_attribute();
    }

    const int rows = fig.subplot_rows();
    const int cols = fig.subplot_cols();
    const double cell_w = fig.width() / cols;
    const double cell_h = fig.height() / rows;
    std::vector<std::string> unplaced;

    // EVERY POLICY BUT `Independent` RESOLVES A DOMAIN, whatever the grid's
    // size. A `Union` over one panel is that panel's own domain, so the path
    // below is a longer way to the same picture; a `Pinned` over one panel is
    // the range the author stated, and skipping it because there was nobody to
    // share it with would ignore a range silently — the one outcome this whole
    // policy exists to prevent.
    const AxisExtent& x_extent = fig.x_extent();
    const AxisExtent& y_extent = fig.y_extent();
    const bool shared_x = held.x || x_extent.shared();
    const bool shared_y = held.y || y_extent.shared();

    if (!shared_x && !shared_y) {
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                const RectF cell{c * cell_w, r * cell_h, cell_w, cell_h};
                const Axes& axes = fig.axes(r, c);
                switch (panel_coordinate_system(axes)) {
                case CoordinateSystem::PartToWhole:
                    scene.root.add(build_part_to_whole_panel(axes, cell, theme, tm, unplaced));
                    break;
                case CoordinateSystem::Radar:
                    scene.root.add(build_radar_panel(axes, cell, theme, tm, unplaced));
                    break;
                case CoordinateSystem::Polar:
                    scene.root.add(build_polar_panel(axes, cell, theme, tm, unplaced));
                    break;
                default: {
                    PanelOptions options;
                    options.unplaced = &unplaced;
                    scene.root.add(build_panel(axes, cell, theme, tm, options));
                    break;
                }
                }
            }
        }
        report_unplaced(scene, std::move(unplaced));
        return scene;
    }

    // -- shared subplot axes -------------------------------------------------
    // Resolve only axes that have no externally supplied scale.
    AxisDomains shared = resolve_axis_domains(fig, held.x ? AxisExtent{} : x_extent,
                                              held.y ? AxisExtent{} : y_extent);
    if (held.x) shared.x = held.x;
    if (held.y) shared.y = held.y;

    // Pass 2: measure margins under the shared domains, then align them —
    // left/right per column, top/bottom per row — so plot areas line up
    // and the shared tick positions coincide across panels.
    std::vector<PanelFrame> frames(static_cast<std::size_t>(rows) * cols);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const std::size_t i = static_cast<std::size_t>(r) * cols + c;
            const RectF cell{c * cell_w, r * cell_h, cell_w, cell_h};
            const Axes& axes = fig.axes(r, c);
            ResolvedAxes ra = resolve_scales(axes, &shared);
            fit_tick_labels(ra, cell, theme, tm);
            const std::vector<LegendItemInfo> entries = collect_legend_entries(axes, theme);
            frames[i] = compute_frame(
                axes, ra, cell, theme, tm, find_colorbar_series(axes),
                plan_legend(axes.legend_position(), entries, cell, theme, tm), entries.size(),
                shared_x && r != rows - 1, shared_y && c != 0);
        }
    }
    for (int c = 0; c < cols; ++c) {
        double left = 0.0, right = 0.0;
        for (int r = 0; r < rows; ++r) {
            const std::size_t i = static_cast<std::size_t>(r) * cols + c;
            left = std::max(left, frames[i].left);
            right = std::max(right, frames[i].right);
        }
        for (int r = 0; r < rows; ++r) {
            const std::size_t i = static_cast<std::size_t>(r) * cols + c;
            frames[i].left = left;
            frames[i].right = right;
        }
    }
    for (int r = 0; r < rows; ++r) {
        double top = 0.0, bottom = 0.0;
        for (int c = 0; c < cols; ++c) {
            const std::size_t i = static_cast<std::size_t>(r) * cols + c;
            top = std::max(top, frames[i].top);
            bottom = std::max(bottom, frames[i].bottom);
        }
        for (int c = 0; c < cols; ++c) {
            const std::size_t i = static_cast<std::size_t>(r) * cols + c;
            frames[i].top = top;
            frames[i].bottom = bottom;
        }
    }

    // Pass 3: build the panels with the shared domains, aligned frames,
    // and label text only on the outer edges.
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const std::size_t i = static_cast<std::size_t>(r) * cols + c;
            const RectF cell{c * cell_w, r * cell_h, cell_w, cell_h};
            PanelOptions options;
            options.shared = &shared;
            options.frame = &frames[i];
            options.suppress_x_text = shared_x && r != rows - 1;
            options.suppress_y_text = shared_y && c != 0;
            options.unplaced = &unplaced;
            scene.root.add(build_panel(fig.axes(r, c), cell, theme, tm, options));
        }
    }
    report_unplaced(scene, std::move(unplaced));
    return scene;
}

} // namespace cplot::detail
