// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "canvas.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>

#include <ckplots/math.hpp>
#include <cplot/text.hpp>

namespace cdiagram::detail {

double text_width(std::string_view text, const Font& font) {
    return cplot::default_text_measurer().measure(text, font).width;
}

Color palette_color(const cplot::Theme& theme, std::size_t index) {
    if (!theme.palette.empty()) return theme.palette[index % theme.palette.size()];
    // A calm, print-friendly categorical fallback (used when a theme
    // ships no palette). Fixed, so colouring is deterministic.
    static const Color kFallback[] = {
        Color::rgb(0x4C78A8), Color::rgb(0xF58518), Color::rgb(0x54A24B),
        Color::rgb(0xE45756), Color::rgb(0x72B7B2), Color::rgb(0xEECA3B),
        Color::rgb(0xB279A2), Color::rgb(0xFF9DA6), Color::rgb(0x9D755D),
        Color::rgb(0xBAB0AC),
    };
    constexpr std::size_t n = sizeof(kFallback) / sizeof(kFallback[0]);
    return kFallback[index % n];
}

Point box_border(Point center, double w, double h, Point toward) {
    double dx = toward.x - center.x;
    double dy = toward.y - center.y;
    if (std::abs(dx) < 1e-9 && std::abs(dy) < 1e-9) return center;
    const double hw = w / 2.0, hh = h / 2.0;
    const double tx = std::abs(dx) < 1e-9 ? 1e18 : hw / std::abs(dx);
    const double ty = std::abs(dy) < 1e-9 ? 1e18 : hh / std::abs(dy);
    const double t = std::min(tx, ty);
    return {center.x + dx * t, center.y + dy * t};
}

std::vector<Point> box_outline(Point center, double w, double h) {
    const double hw = w / 2.0, hh = h / 2.0;
    return {{center.x - hw, center.y - hh},
            {center.x + hw, center.y - hh},
            {center.x + hw, center.y + hh},
            {center.x - hw, center.y + hh}};
}

std::vector<Point> diamond_outline(Point center, double w, double h) {
    return {{center.x, center.y - h / 2.0},
            {center.x + w / 2.0, center.y},
            {center.x, center.y + h / 2.0},
            {center.x - w / 2.0, center.y}};
}

std::vector<Point> circle_outline(Point center, double radius) {
    return pill_outline(center, 2.0 * radius, 2.0 * radius);
}

std::vector<Point> pill_outline(Point center, double w, double h) {
    const double r = std::min(w, h) / 2.0;
    const double ax = w / 2.0 - r, ay = h / 2.0 - r;
    constexpr int kSteps = 24;  // per quarter: off by less than r/1800
    std::vector<Point> outline;
    outline.reserve(4 * (kSteps + 1));
    for (int quarter = 0; quarter < 4; ++quarter) {
        const double cx = center.x + (quarter == 0 || quarter == 3 ? ax : -ax);
        const double cy = center.y + (quarter < 2 ? ay : -ay);
        for (int i = 0; i <= kSteps; ++i) {
            const double angle = 90.0 * quarter + 90.0 * i / kSteps;
            outline.push_back({cx + r * ckplots::math::cos_deg(angle),
                               cy + r * ckplots::math::sin_deg(angle)});
        }
    }
    return outline;
}

std::vector<Point> retract_end(std::vector<Point> route, double dist) {
    if (route.size() < 2 || dist <= 0.0) return route;
    double remaining = dist;
    while (route.size() >= 2) {
        const Point end = route.back();
        const Point prev = route[route.size() - 2];
        const double dx = end.x - prev.x, dy = end.y - prev.y;
        const double len = ckplots::math::hypot(dx, dy);
        if (len >= remaining) {
            const double t = remaining / len;
            route.back() = {end.x - dx * t, end.y - dy * t};
            return route;
        }
        remaining -= len;
        route.pop_back();
    }
    return route;
}

Point polyline_midpoint(const std::vector<Point>& points) {
    double total = 0.0;
    for (std::size_t i = 1; i < points.size(); ++i)
        total += ckplots::math::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y);
    const double half = total / 2.0;
    double acc = 0.0;
    for (std::size_t i = 1; i < points.size(); ++i) {
        const double seg =
            ckplots::math::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y);
        if (acc + seg >= half) {
            const double t = seg > 1e-9 ? (half - acc) / seg : 0.0;
            return {points[i - 1].x + (points[i].x - points[i - 1].x) * t,
                    points[i - 1].y + (points[i].y - points[i - 1].y) * t};
        }
        acc += seg;
    }
    return points.empty() ? Point{} : points.back();
}

namespace {

bool inside(const std::vector<Point>& outline, Point p) {
    bool in = false;
    for (std::size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
        const Point a = outline[i], b = outline[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x)
            in = !in;
    }
    return in;
}

/// Where on the way from `p` to `q` (0 to 1) the outline is crossed last;
/// negative when it is not crossed.
double last_crossing(const std::vector<Point>& outline, Point p, Point q) {
    constexpr double kSlack = 1e-9;
    double best = -1.0;
    const double dx = q.x - p.x, dy = q.y - p.y;
    for (std::size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
        const Point a = outline[j], b = outline[i];
        const double ex = b.x - a.x, ey = b.y - a.y;
        const double cross = dx * ey - dy * ex;
        if (std::abs(cross) < 1e-12) continue;
        const double t = ((a.x - p.x) * ey - (a.y - p.y) * ex) / cross;
        const double u = ((a.x - p.x) * dy - (a.y - p.y) * dx) / cross;
        if (t < -kSlack || t > 1.0 + kSlack || u < -kSlack || u > 1.0 + kSlack) continue;
        best = std::max(best, std::clamp(t, 0.0, 1.0));
    }
    return best;
}

/// Drop the part of `route` before it leaves `outline`.
void leave_outline(std::vector<Point>& route, const std::vector<Point>& outline) {
    if (route.size() < 2 || outline.size() < 3 || !inside(outline, route.front())) return;
    for (std::size_t i = 0; i + 1 < route.size(); ++i) {
        if (inside(outline, route[i + 1])) continue;
        const double t = last_crossing(outline, route[i], route[i + 1]);
        const Point p = route[i], q = route[i + 1];
        const Point at = t < 0.0 ? q : Point{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
        route.erase(route.begin(), route.begin() + static_cast<std::ptrdiff_t>(i));
        route.front() = at;
        // A marker takes its direction from the first segment, which must
        // therefore be one.
        while (route.size() > 2 &&
               ckplots::math::hypot(route[1].x - at.x, route[1].y - at.y) < 0.5)
            route.erase(route.begin() + 1);
        return;
    }
}

} // namespace

std::vector<Point> clip_route(std::vector<Point> route, const std::vector<Point>& from_outline,
                              const std::vector<Point>& to_outline) {
    leave_outline(route, from_outline);
    std::reverse(route.begin(), route.end());
    leave_outline(route, to_outline);
    std::reverse(route.begin(), route.end());
    return route;
}

std::vector<Point> clip_route(std::vector<Point> route, Point a, double aw, double ah,
                              Point b, double bw, double bh) {
    return clip_route(std::move(route), box_outline(a, aw, ah),
                      box_outline(b, bw, bh));
}

namespace {

/// Which part of the way from `p` to `q` (0 to 1) runs inside the box.
bool stretch_inside(Point p, Point q, const RectF& box, double& t0, double& t1) {
    t0 = 0.0;
    t1 = 1.0;
    const auto clip = [&](double from, double delta, double lo, double hi) {
        if (delta == 0.0) return from > lo && from < hi;
        double a = (lo - from) / delta, b = (hi - from) / delta;
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
        return t0 < t1;
    };
    return clip(p.x, q.x - p.x, box.x, box.x + box.w) && clip(p.y, q.y - p.y, box.y, box.y + box.h);
}

} // namespace

namespace {

/// One straight stretch of a route, and what the gaps have left of it.
class Leg {
public:
    struct Part {
        Point from, to;
    };

    Leg(Point p, Point q)
        : upright_(std::abs(q.y - p.y) > std::abs(q.x - p.x)),
          sign_(upright_ ? (q.y < p.y ? -1.0 : 1.0) : (q.x < p.x ? -1.0 : 1.0)), whole_{p, q} {}

    /// Take away what lies in `box`. Tells whether that reaches the point
    /// where the stretch begins, and the one where it ends.
    void cut(const RectF& box, bool& at_begin, bool& at_end) {
        const double lo = upright_ ? box.y : box.x, hi = lo + (upright_ ? box.h : box.w);
        const double before = sign_ > 0.0 ? lo : -hi, behind = sign_ > 0.0 ? hi : -lo;
        if (!std::exchange(cut_, true)) parts_.push_back(whole_);
        // The parts lie one behind the other, so only those beside the box
        // have to be looked at: a line may cross a thousand others.
        auto part = std::partition_point(parts_.begin(), parts_.end(),
                                         [&](const Part& one) { return along(one.to) < before; });
        while (part != parts_.end() && along(part->from) <= behind) {
            const Point p = part->from, q = part->to;
            double t0 = 0.0, t1 = 1.0;
            if (!stretch_inside(p, q, box, t0, t1)) {
                ++part;
                continue;
            }
            const auto at = [&](double t) { return Point{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t}; };
            const bool front = t0 > 0.0, back = t1 < 1.0;
            if (!front && part == parts_.begin() && begins_) at_begin = true, begins_ = false;
            if (!back && part + 1 == parts_.end() && ends_) at_end = true, ends_ = false;
            if (front && back) {
                part->to = at(t0);
                part = parts_.insert(part + 1, {at(t1), q}) + 1;
            } else if (front) {
                (part++)->to = at(t0);
            } else if (back) {
                (part++)->from = at(t1);
            } else {
                part = parts_.erase(part);
            }
        }
    }

    std::span<const Part> parts() const {
        return cut_ ? std::span<const Part>(parts_) : std::span<const Part>(&whole_, 1);
    }

private:
    double along(Point at) const { return sign_ * (upright_ ? at.y : at.x); }

    bool upright_;
    double sign_;
    Part whole_;
    bool cut_ = false;         ///< a gap was near it; of a hundred stretches one or two are
    std::vector<Part> parts_;  ///< from then on
    bool begins_ = true, ends_ = true;  ///< the first part begins, the last one ends, where the stretch does
};

} // namespace

std::vector<std::vector<Point>> split_route(const std::vector<Point>& route,
                                            const std::vector<RectF>& gaps, double pad) {
    if (route.size() < 2) return {};  // a point is no line
    Point low = route.front(), high = low;
    for (const Point& p : route) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y)};
    }
    std::vector<Leg> legs;
    // Whether the line still goes on from each stretch to the next one.
    std::vector<bool> goes_on(route.size(), true);
    for (const RectF& gap : gaps) {
        if (gap.w <= 0.0 || gap.h <= 0.0) continue;
        const RectF box{gap.x - pad, gap.y - pad, gap.w + 2.0 * pad, gap.h + 2.0 * pad};
        // Of all the gaps of a picture few are near one of its lines.
        if (high.x < box.x || low.x > box.x + box.w || high.y < box.y || low.y > box.y + box.h) continue;
        if (legs.empty()) {
            legs.reserve(route.size());
            for (std::size_t i = 0; i + 1 < route.size(); ++i) legs.emplace_back(route[i], route[i + 1]);
        }
        for (std::size_t i = 0; i < legs.size(); ++i) {
            const auto [left, right] = std::minmax(route[i].x, route[i + 1].x);
            const auto [top, bottom] = std::minmax(route[i].y, route[i + 1].y);
            if (right < box.x || left > box.x + box.w || bottom < box.y || top > box.y + box.h) continue;
            bool at_begin = false, at_end = false;
            legs[i].cut(box, at_begin, at_end);
            if (at_begin) goes_on[i] = false;
            if (at_end) goes_on[i + 1] = false;
        }
    }
    std::vector<std::vector<Point>> pieces;
    if (legs.empty()) pieces.push_back(route);
    for (std::size_t i = 0; i < legs.size(); ++i)
        for (std::size_t k = 0; k < legs[i].parts().size(); ++k) {
            const Leg::Part& part = legs[i].parts()[k];
            if (k > 0 || i == 0 || !goes_on[i]) pieces.push_back({part.from});
            pieces.back().push_back(part.to);
        }
    for (std::vector<Point>& piece : pieces) piece.shrink_to_fit();  // the picture keeps them
    return pieces;
}

void Canvas::line(Point a, Point b, ShapeStyle style) {
    items_.emplace_back(std::in_place_type<cplot::LineItem>, cplot::LineItem{a, b, std::move(style)});
}

void Canvas::polyline(std::vector<Point> points, ShapeStyle style) {
    items_.emplace_back(std::in_place_type<cplot::PolylineItem>, cplot::PolylineItem{std::move(points), std::move(style)});
}

void Canvas::polyline_around(const std::vector<Point>& points, const std::vector<RectF>& gaps,
                             const ShapeStyle& style) {
    for (std::vector<Point>& piece : split_route(points, gaps)) polyline(std::move(piece), style);
}

void Canvas::text_in(const RectF& rect, std::string str, const Font& font, Color color) {
    if (str.empty()) return;
    text({rect.x + rect.w / 2.0, rect.y + rect.h / 2.0}, std::move(str), font, color, HAlign::Center,
         VAlign::Middle);
}

void Canvas::polygon(std::vector<Point> points, ShapeStyle style) {
    items_.emplace_back(std::in_place_type<cplot::PolygonItem>, cplot::PolygonItem{std::move(points), std::move(style)});
}

void Canvas::rect(RectF box, ShapeStyle style) {
    items_.emplace_back(std::in_place_type<cplot::RectItem>, cplot::RectItem{box, std::move(style)});
}

void Canvas::rounded_rect(RectF box, double radius, ShapeStyle style) {
    if (!(radius > 0.0)) {
        rect(box, std::move(style));
        return;
    }
    items_.emplace_back(std::in_place_type<cplot::PathItem>, cplot::rounded_rect_path(box, radius, std::move(style)));
}

void Canvas::path(cplot::PathItem item) { items_.emplace_back(std::in_place_type<cplot::PathItem>, std::move(item)); }

void Canvas::circle(Point center, double radius, ShapeStyle style) {
    items_.emplace_back(std::in_place_type<cplot::CircleItem>, cplot::CircleItem{center, radius, std::move(style)});
}

void Canvas::ellipse(RectF box, ShapeStyle style) {
    items_.emplace_back(std::in_place_type<cplot::PathItem>, cplot::ellipse_path(box, std::move(style)));
}

void Canvas::sector(Point center, double radius_inner, double radius_outer,
                    double start_deg, double end_deg, ShapeStyle style) {
    items_.emplace_back(std::in_place_type<cplot::SectorItem>, cplot::SectorItem{center, radius_inner, radius_outer, start_deg,
                                       end_deg, std::move(style)});
}

void Canvas::masked_text(Point pos, std::string content, Font font, Color color,
                         HAlign halign, VAlign valign, Color mask) {
    cplot::TextItem item;
    item.pos = pos;
    item.text = std::move(content);
    item.font = std::move(font);
    item.color = color;
    item.halign = halign;
    item.valign = valign;
    ShapeStyle backdrop;
    backdrop.fill = mask.with_alpha(0.75);
    std::visit([&](auto&& shape) {
        items_.emplace_back(std::in_place_type<std::decay_t<decltype(shape)>>, std::move(shape));
    }, cplot::text_halo(item, cplot::default_text_measurer(), 3.0, backdrop));
    items_.emplace_back(std::in_place_type<cplot::TextItem>, std::move(item));
}

void Canvas::text(Point pos, std::string content, Font font, Color color, HAlign halign,
                  VAlign valign, double rotation) {
    cplot::TextItem item;
    item.pos = pos;
    item.text = std::move(content);
    item.font = std::move(font);
    item.color = color;
    item.halign = halign;
    item.valign = valign;
    item.rotation = rotation;
    items_.emplace_back(std::in_place_type<cplot::TextItem>, std::move(item));
}

double Canvas::text_block(Point top, const std::vector<std::string>& lines, Font font,
                          Color color, HAlign halign, double line_height) {
    // Each line is vertically centred within its own line-height slot, so
    // the whole block is centred about top + N*line_height/2 — a single
    // line then sits exactly on the box centre, not shifted up.
    for (std::size_t i = 0; i < lines.size(); ++i) {
        text({top.x, top.y + (static_cast<double>(i) + 0.5) * line_height}, lines[i], font,
             color, halign, VAlign::Middle);
    }
    return static_cast<double>(lines.size()) * line_height;
}

void Canvas::arrow_head(Point tip, Point from, double length, double spread, Color fill) {
    double dx = tip.x - from.x;
    double dy = tip.y - from.y;
    const double len = ckplots::math::hypot(dx, dy);
    if (len < 1e-9) {
        dx = 1.0;
        dy = 0.0;
    } else {
        dx /= len;
        dy /= len;
    }
    const Point base{tip.x - dx * length, tip.y - dy * length};
    const double px = -dy;  // unit perpendicular
    const double py = dx;
    const double half = spread / 2.0;
    ShapeStyle style;
    style.fill = fill;
    style.stroke = fill;
    style.stroke_width = 0.0;
    polygon({tip, {base.x + px * half, base.y + py * half}, {base.x - px * half, base.y - py * half}},
            std::move(style));
}

void Canvas::add_link(RectF box, std::string href, std::string link_title, std::string target) {
    if (href.empty()) return;
    // More than a source has room for, when it writes every address once.
    constexpr std::size_t kMostLinkText = 1000000;
    const std::size_t size = href.size() + link_title.size() + target.size();
    if (links_left_out_ > 0 || size > kMostLinkText - link_text_) {
        ++links_left_out_;
        return;
    }
    link_text_ += size;
    links_.push_back(
        cplot::LinkRegion{box, std::move(href), std::move(link_title), std::move(target)});
}

cplot::Scene Canvas::bake() {
    cplot::Scene scene;
    scene.width = width;
    scene.height = height;
    scene.background = background;
    scene.meta_title = std::move(title);
    scene.meta_description = std::move(description);
    scene.meta_generator = "cdiagram";

    // A diagram is one drawing surface, not a plot: no clip, no bands, just
    // the items in the order they were drawn.
    scene.root.add(std::exchange(items_, {}));
    scene.root.link_regions = std::exchange(links_, {});
    if (links_left_out_ > 0)
        scene.diagnostics.push_back(
            {cworks::Diagnostic::Severity::Warning,
             "the addresses and tooltips of all links together take more than 1 MB; the last " +
                 std::to_string(links_left_out_) + " of the elements have no link"});
    return scene;
}

} // namespace cdiagram::detail
