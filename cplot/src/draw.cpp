// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "cplot/draw.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include <cworks/app_error.hpp>

#include "cplot/error.hpp"
#include "cplot/text.hpp"
#include "category_slots.hpp"
#include "label_layout.hpp"
#include "reach.hpp"

namespace cplot {

namespace {

/// The visible part of the segment a–b (Liang–Barsky); false when there is none.
bool clip_segment(const Point& a, const Point& b, const RectF& rect, Point& from, Point& to) {
    if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y))
        return false;
    // From the nearer end: seen from a point very far away, everything inside
    // the rectangle is within one rounding error of the other end.
    if (std::max(std::abs(a.x), std::abs(a.y)) > std::max(std::abs(b.x), std::abs(b.y)) * 1e6)
        return clip_segment(b, a, rect, to, from);
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {a.x - rect.x, rect.x + rect.w - a.x, a.y - rect.y, rect.y + rect.h - a.y};
    double t0 = 0.0;
    double t1 = 1.0;
    int enters = -1, leaves = -1; // the sides crossed there
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0.0) {
            if (q[i] < 0.0) return false; // parallel to this side, and outside it
            continue;
        }
        const double t = q[i] / p[i];
        if (p[i] < 0.0) {
            if (t > t1) return false;
            if (t > t0) {
                t0 = t;
                enters = i;
            }
        } else {
            if (t < t0) return false;
            if (t < t1) {
                t1 = t;
                leaves = i;
            }
        }
    }
    // An end that lies inside is the given point itself, not a value computed
    // back from it. A crossing lies on the side it crosses; along that side it
    // is held to the rectangle, which rounding could put it outside of again.
    const auto at = [&](double t, int side) {
        Point p{std::clamp(a.x + t * dx, rect.x, rect.x + rect.w),
                std::clamp(a.y + t * dy, rect.y, rect.y + rect.h)};
        switch (side) {
        case 0: p.x = rect.x; break;
        case 1: p.x = rect.x + rect.w; break;
        case 2: p.y = rect.y; break;
        case 3: p.y = rect.y + rect.h; break;
        default: break;
        }
        return p;
    };
    from = enters < 0 ? a : at(t0, enters);
    to = leaves < 0 ? b : at(t1, leaves);
    return true;
}

} // namespace

std::vector<std::vector<Point>> clip_polyline(std::span<const Point> points, const RectF& rect) {
    std::vector<std::vector<Point>> runs;
    if (points.size() == 1) {
        const Point& p = points.front();
        if (p.x >= rect.x && p.x <= rect.x + rect.w && p.y >= rect.y && p.y <= rect.y + rect.h)
            runs.push_back({p});
        return runs;
    }
    std::vector<Point> current;
    const auto finish = [&] {
        if (!current.empty()) runs.push_back(std::exchange(current, {}));
    };
    for (std::size_t i = 1; i < points.size(); ++i) {
        Point from{}, to{};
        if (!clip_segment(points[i - 1], points[i], rect, from, to)) {
            finish();
            continue;
        }
        // A segment that does not begin where the last one ended follows an
        // excursion outside the rectangle.
        if (!current.empty() && (std::abs(current.back().x - from.x) > 1e-9 ||
                                 std::abs(current.back().y - from.y) > 1e-9))
            finish();
        if (current.empty()) current.push_back(from);
        current.push_back(to);
    }
    finish();
    return runs;
}

Group draw_series(std::span<const Series* const> series, const Scale& x, const Scale& y,
                  const RectF& plot, const Theme& theme, const DrawOptions& options) {
    Group group;
    group.clip = plot;

    std::vector<detail::PointLabelRequest> requests;
    detail::LabelSurroundings around;
    around.plot = plot;
    const bool labels_points = std::any_of(series.begin(), series.end(), [](const Series* s) {
        return s->is_visible() && s->requests_point_labels();
    });
    std::size_t color_index = options.color_index;
    std::vector<SceneItem> marks;
    for (const Series* s : series) {
        if (s->coordinate_system() != CoordinateSystem::Cartesian)
            throw Error(cworks::validation_failed(
                "draw_series: only a series with x and y axes can be drawn into a frame"));
        const Color color = s->explicit_color() ? *s->explicit_color()
                                                : theme.series_color(color_index);
        ++color_index;
        if (!s->is_visible()) continue;
        detail::check_places(*s, x, y);
        const detail::SeriesSlots slots = detail::slots_on(*s, x, y);
        detail::GeomContext ctx{x, y, theme, color, s->stroke_width_or(theme.series_stroke_width)};
        if (s->wants_category_x()) ctx.x_slots = &slots.x;
        if (s->wants_category_y()) ctx.y_slots = &slots.y;
        ctx.clip = &plot;
        ctx.bold = s->is_bold();
        ctx.point_labels = &requests;
        ctx.left_out = options.unplaced_labels;
        ctx.marker_bounds = &around.marks;
        if (labels_points) ctx.stroke_segments = &around.lines;
        s->build_geometry(ctx, marks);
        s->build_overlay_geometry(ctx, marks);
    }
    detail::keep_within_reach(marks);
    group.add(std::move(marks));
    if (requests.empty()) return group;

    for (const auto& [from, to] : options.lines) around.lines.push_back({from, to, 0.5});
    const Color leader{theme.muted_text_color.r, theme.muted_text_color.g,
                       theme.muted_text_color.b, 0.65};
    detail::PlacedPointLabels placed = detail::place_point_labels(
        requests, around, theme.tick_font(), theme.muted_text_color, options.labels, leader,
        default_text_measurer());
    for (LineItem& line : placed.leaders) group.add(SceneItem{std::move(line)});
    for (TextItem& text : placed.labels) group.add(SceneItem{std::move(text)});
    for (TextItem& text : placed.on_marks) group.add(SceneItem{std::move(text)});
    if (options.unplaced_labels != nullptr)
        options.unplaced_labels->insert(options.unplaced_labels->end(), placed.unplaced.begin(),
                                        placed.unplaced.end());
    return group;
}

Group draw_series(const Series& series, const Scale& x, const Scale& y, const RectF& plot,
                  const Theme& theme, const DrawOptions& options) {
    const Series* const one = &series;
    return draw_series(std::span<const Series* const>(&one, 1), x, y, plot, theme, options);
}

} // namespace cplot
