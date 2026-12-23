// ckplots cplot — keeping numbers and pixels within what can be drawn
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "reach.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <type_traits>
#include <variant>

#include <cworks/app_error.hpp>

#include "cplot/draw.hpp"
#include "cplot/error.hpp"
#include "cplot/ticks.hpp"

namespace cplot::detail {

void check_drawable(std::span<const double> values, const char* what) {
    for (const double v : values)
        if (std::isfinite(v) && std::abs(v) > kMaxMagnitude)
            throw Error(cworks::validation_failed(
                std::string(what) + ": the value " + format_value(v) +
                " is too large to draw (at most 1e+150)"));
}

void check_measurable(double largest, const char* what) {
    if (largest < kNegligible)
        throw Error(cworks::validation_failed(
            std::string(what) + ": the largest value, " + format_value(largest) +
            ", is too small to draw (at least 1e-300)"));
}

void check_range(double lo, double hi, const char* what) {
    const double ends[] = {lo, hi};
    check_drawable(ends, what);
    if (widened_when_constant(std::min(lo, hi), std::max(lo, hi)) !=
        std::pair{std::min(lo, hi), std::max(lo, hi)})
        throw Error(cworks::validation_failed(std::string(what) + ": the range from " +
                                              format_value(lo) + " to " + format_value(hi) +
                                              " is too narrow to draw"));
}

std::pair<double, double> widened_when_constant(double lo, double hi) {
    const double magnitude = std::max(std::abs(lo), std::abs(hi));
    if (hi - lo > magnitude * 1e-13 && magnitude >= kNegligible) return {lo, hi};
    const bool ordinary = magnitude < kNegligible || (magnitude >= 0.05 && magnitude <= 1e12);
    const double half = ordinary ? 0.5 : magnitude * 0.1;
    return {lo - half, hi + half};
}

namespace {

bool near_enough(const Point& p) {
    return std::abs(p.x) <= kReachPx && std::abs(p.y) <= kReachPx; // false for NaN
}

double held(double v) { return std::clamp(v, -kReachPx, kReachPx); }

/// The part of a closed shape inside kReach (Sutherland–Hodgman).
std::vector<Point> clip_polygon(std::vector<Point> shape) {
    for (Point& p : shape) {
        if (std::isnan(p.x) || std::isnan(p.y)) return {};
        // Far beyond what the arithmetic below can resolve anyway.
        p.x = std::clamp(p.x, -1e15, 1e15);
        p.y = std::clamp(p.y, -1e15, 1e15);
    }
    for (int side = 0; side < 4 && !shape.empty(); ++side) {
        const bool horizontal = side < 2;
        const double sign = side % 2 == 0 ? 1.0 : -1.0;
        const auto depth = [&](const Point& p) {
            return kReachPx - sign * (horizontal ? p.x : p.y); // inside: >= 0
        };
        std::vector<Point> kept;
        kept.reserve(shape.size() + 4);
        for (std::size_t i = 0; i < shape.size(); ++i) {
            const Point& a = shape[i];
            const Point& b = shape[(i + 1) % shape.size()];
            const double da = depth(a);
            const double db = depth(b);
            if (da >= 0.0) kept.push_back(a);
            if ((da >= 0.0) == (db >= 0.0)) continue;
            const double t = da / (da - db);
            Point crossing{a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
            (horizontal ? crossing.x : crossing.y) = sign * kReachPx;
            kept.push_back(crossing);
        }
        shape = std::move(kept);
    }
    return shape;
}

bool item_within_reach(const SceneItem& item) {
    return std::visit(
        [](const auto& mark) {
            using T = std::decay_t<decltype(mark)>;
            if constexpr (std::is_same_v<T, LineItem>) {
                return near_enough(mark.a) && near_enough(mark.b);
            } else if constexpr (std::is_same_v<T, PolylineItem> ||
                                 std::is_same_v<T, PolygonItem>) {
                return within_reach(mark.points);
            } else if constexpr (std::is_same_v<T, RectItem>) {
                return near_enough({mark.rect.x, mark.rect.y}) &&
                       near_enough({mark.rect.x + mark.rect.w, mark.rect.y + mark.rect.h});
            } else if constexpr (std::is_same_v<T, CircleItem>) {
                return near_enough(mark.center) && mark.radius <= kReachPx;
            } else if constexpr (std::is_same_v<T, PathItem>) {
                for (const SubPath& run : mark.subpaths) {
                    if (!near_enough(run.start)) return false;
                    for (const PathSegment& step : run.segments)
                        if (!near_enough(step.to) ||
                            (step.curve && (!near_enough(step.c1) || !near_enough(step.c2))))
                            return false;
                }
                return true;
            } else if constexpr (std::is_same_v<T, TextItem>) {
                return near_enough(mark.pos);
            } else {
                return true; // sectors and pictures are placed on the canvas
            }
        },
        item);
}

/// The parts of one mark that are within reach.
void cut(SceneItem& item, std::vector<SceneItem>& out) {
    if (auto* line = std::get_if<LineItem>(&item)) {
        const Point ends[] = {line->a, line->b};
        for (const std::vector<Point>& part : clip_polyline(ends, kReach))
            if (part.size() == 2) out.emplace_back(LineItem{part[0], part[1], line->style});
    } else if (auto* polyline = std::get_if<PolylineItem>(&item)) {
        for (std::vector<Point>& part : clip_polyline(polyline->points, kReach))
            if (part.size() > 1) out.emplace_back(PolylineItem{std::move(part), polyline->style});
    } else if (auto* polygon = std::get_if<PolygonItem>(&item)) {
        std::vector<Point> shape = clip_polygon(std::move(polygon->points));
        if (shape.size() > 2) out.emplace_back(PolygonItem{std::move(shape), polygon->style});
    } else if (auto* rect = std::get_if<RectItem>(&item)) {
        const RectF& r = rect->rect;
        const double right = held(r.x + r.w);
        const double bottom = held(r.y + r.h);
        if (std::isnan(right) || std::isnan(bottom) || std::isnan(r.x) || std::isnan(r.y)) return;
        const RectF box{held(r.x), held(r.y), right - held(r.x), bottom - held(r.y)};
        if (box.w != 0.0 && box.h != 0.0) out.emplace_back(RectItem{box, rect->style});
    } else if (auto* path = std::get_if<PathItem>(&item)) {
        PathItem kept;
        kept.style = path->style;
        for (const std::vector<Point>& run : flatten_path(*path)) {
            const std::vector<std::vector<Point>> parts =
                path->style.fill ? std::vector<std::vector<Point>>{clip_polygon(run)}
                                 : clip_polyline(run, kReach);
            for (const std::vector<Point>& part : parts) {
                if (part.size() < 2) continue;
                kept.move_to(part.front());
                for (std::size_t i = 1; i < part.size(); ++i) kept.line_to(part[i]);
                if (path->style.fill) kept.close();
            }
        }
        if (!kept.subpaths.empty()) out.emplace_back(std::move(kept));
    }
    // A disc or a label whose own place is out of reach is not on the canvas.
}

} // namespace

bool within_reach(const std::vector<Point>& points) {
    return std::all_of(points.begin(), points.end(), near_enough);
}

void keep_within_reach(std::vector<SceneItem>& marks, std::size_t first) {
    const auto begin = marks.begin() + static_cast<std::ptrdiff_t>(first);
    const auto outlier = std::find_if_not(begin, marks.end(), item_within_reach);
    if (outlier == marks.end()) return;
    std::vector<SceneItem> kept(std::make_move_iterator(marks.begin()), std::make_move_iterator(outlier));
    for (auto it = outlier; it != marks.end(); ++it) {
        if (item_within_reach(*it))
            kept.push_back(std::move(*it));
        else
            cut(*it, kept);
    }
    marks = std::move(kept);
}

} // namespace cplot::detail
