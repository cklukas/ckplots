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
#include "label_layout.hpp"

namespace cplot {

namespace {

/// The visible part of the segment a–b (Liang–Barsky); false when there is none.
bool clip_segment(const Point& a, const Point& b, const RectF& rect, Point& from, Point& to) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {a.x - rect.x, rect.x + rect.w - a.x, a.y - rect.y, rect.y + rect.h - a.y};
    double t0 = 0.0;
    double t1 = 1.0;
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0.0) {
            if (q[i] < 0.0) return false; // parallel to this side, and outside it
            continue;
        }
        const double t = q[i] / p[i];
        if (p[i] < 0.0) {
            if (t > t1) return false;
            if (t > t0) t0 = t;
        } else {
            if (t < t0) return false;
            if (t < t1) t1 = t;
        }
    }
    // An end that lies inside is the given point itself, not a value computed
    // back from it.
    from = t0 == 0.0 ? a : Point{a.x + t0 * dx, a.y + t0 * dy};
    to = t1 == 1.0 ? b : Point{a.x + t1 * dx, a.y + t1 * dy};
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
    std::vector<RectF> markers;
    std::vector<RectF> strokes;
    std::vector<detail::StrokeSegment> segments;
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
        detail::GeomContext ctx{x, y, theme, color, s->stroke_width_or(theme.series_stroke_width)};
        ctx.clip = &plot;
        ctx.bold = s->is_bold();
        ctx.point_labels = &requests;
        ctx.marker_bounds = &markers;
        if (labels_points) {
            ctx.stroke_bounds = &strokes;
            ctx.stroke_segments = &segments;
        }
        s->build_geometry(ctx, marks);
    }
    group.add(std::move(marks));
    if (requests.empty()) return group;

    for (const auto& [from, to] : options.lines) segments.push_back({from, to, 0.5});
    const Color leader{theme.muted_text_color.r, theme.muted_text_color.g,
                       theme.muted_text_color.b, 0.65};
    detail::PlacedPointLabels placed = detail::place_point_labels(
        requests, markers, strokes, segments, plot, theme.tick_font(), theme.muted_text_color,
        options.labels, leader, default_text_measurer());
    for (LineItem& line : placed.leaders) group.add(SceneItem{std::move(line)});
    for (TextItem& text : placed.labels) group.add(SceneItem{std::move(text)});
    return group;
}

Group draw_series(const Series& series, const Scale& x, const Scale& y, const RectF& plot,
                  const Theme& theme, const DrawOptions& options) {
    const Series* const one = &series;
    return draw_series(std::span<const Series* const>(&one, 1), x, y, plot, theme, options);
}

} // namespace cplot
