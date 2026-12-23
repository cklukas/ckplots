// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "architecture_icons.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace cdiagram::detail {

namespace {

constexpr double kRound = cplot::kBezierKappa;

/// A pen for one icon, in units of a square of 40 with the origin in its
/// middle.
class Pen {
public:
    Pen(Canvas& canvas, Point center, double size, Color ink, Color body)
        : canvas_(canvas), center_(center), unit_(size / 40.0) {
        outline_.stroke = ink;
        outline_.stroke_width = std::max(1.0, 1.6 * unit_);
        outline_.join = cplot::LineJoin::Round;
        filled_ = outline_;
        filled_.fill = body;
        solid_.fill = ink;
    }

    Point at(double x, double y) const { return {center_.x + x * unit_, center_.y + y * unit_}; }
    RectF box(double x, double y, double w, double h) const {
        const Point p = at(x, y);
        return {p.x, p.y, w * unit_, h * unit_};
    }
    void line(Point a, Point b) { canvas_.line(a, b, outline_); }
    void box_with_corners(double x, double y, double w, double h, double r) {
        canvas_.rounded_rect(box(x, y, w, h), r * unit_, filled_);
    }
    void dashed_box(double x, double y, double w, double h, double r) {
        ShapeStyle style = filled_;
        style.dash = cplot::DashPattern{{3.0, 2.5}};
        canvas_.rounded_rect(box(x, y, w, h), r * unit_, style);
    }
    void oval(double cx, double cy, double rx, double ry, bool fill) {
        canvas_.ellipse(box(cx - rx, cy - ry, 2.0 * rx, 2.0 * ry), fill ? filled_ : outline_);
    }
    void dot(double cx, double cy, double r) { canvas_.circle(at(cx, cy), r * unit_, solid_); }
    /// The lower half of an ellipse, from its left to its right.
    void bowl(double cx, double cy, double rx, double ry) {
        cplot::PathItem path;
        path.style = outline_;
        path.move_to(at(cx - rx, cy));
        half(path, cx, cy, rx, ry);
        canvas_.path(std::move(path));
    }
    void half(cplot::PathItem& path, double cx, double cy, double rx, double ry) const {
        path.curve_to(at(cx - rx, cy + kRound * ry), at(cx - kRound * rx, cy + ry), at(cx, cy + ry));
        path.curve_to(at(cx + kRound * rx, cy + ry), at(cx + rx, cy + kRound * ry), at(cx + rx, cy));
    }
    /// A filled outline from `start`. It is given as a whole: where one grows
    /// step by step, GCC 14 warns in an optimized build of a write behind its
    /// end, which there is not.
    void shape(Point start, std::vector<cplot::PathSegment> steps, bool closed) {
        cplot::PathItem path;
        path.subpaths.push_back({start, std::move(steps), closed});
        path.style = filled_;
        canvas_.path(std::move(path));
    }
    double unit() const { return unit_; }

private:
    Canvas& canvas_;
    Point center_;
    double unit_;
    ShapeStyle outline_, filled_, solid_;
};

void draw_cloud(Pen& pen) {
    using Step = cplot::PathSegment;
    pen.shape(pen.at(-11, 11),
              {Step::curve_to(pen.at(-16.5, 11), pen.at(-19, 7.5), pen.at(-19, 4)),
               Step::curve_to(pen.at(-19, 0), pen.at(-16, -3), pen.at(-12.5, -3)),
               Step::curve_to(pen.at(-12, -8.5), pen.at(-7.5, -12), pen.at(-2, -12)),
               Step::curve_to(pen.at(3, -12), pen.at(7, -9.5), pen.at(8.5, -5)),
               Step::curve_to(pen.at(14.5, -5.5), pen.at(19, -2), pen.at(19, 3)),
               Step::curve_to(pen.at(19, 7.5), pen.at(15.5, 11), pen.at(11, 11))},
              true);
}

void draw_database(Pen& pen) {
    using Step = cplot::PathSegment;
    pen.shape(pen.at(13, -12),
              {Step::line_to(pen.at(13, 12)),
               Step::curve_to(pen.at(13, 12 + kRound * 5), pen.at(kRound * 13, 17), pen.at(0, 17)),
               Step::curve_to(pen.at(-kRound * 13, 17), pen.at(-13, 12 + kRound * 5), pen.at(-13, 12)),
               Step::line_to(pen.at(-13, -12))},
              false);
    pen.oval(0, -12, 13, 5, true);
    pen.bowl(0, -4, 13, 5);
    pen.bowl(0, 4, 13, 5);
}

void draw_disk(Pen& pen) {
    pen.box_with_corners(-13, -18, 26, 36, 3);
    pen.oval(0, -4, 9.5, 9.5, false);
    pen.dot(0, -4, 2.2);
    pen.line(pen.at(-8.5, 13), pen.at(-2.5, 1.5));
    pen.dot(-8.5, 13, 1.8);
    pen.dot(8.5, 13, 1.3);
}

void draw_internet(Pen& pen) {
    pen.oval(0, 0, 17, 17, true);
    pen.oval(0, 0, 7.5, 17, false);
    pen.line(pen.at(-17, 0), pen.at(17, 0));
    pen.line(pen.at(-14.7, -8.5), pen.at(14.7, -8.5));
    pen.line(pen.at(-14.7, 8.5), pen.at(14.7, 8.5));
}

void draw_server(Pen& pen) {
    for (const double y : {-17.0, -5.0, 7.0}) {
        pen.box_with_corners(-16, y, 32, 10, 2);
        pen.dot(-11, y + 5, 1.5);
        pen.dot(-6.5, y + 5, 1.5);
        pen.line(pen.at(2, y + 5), pen.at(12, y + 5));
    }
}

} // namespace

bool is_architecture_icon(std::string_view name) {
    return name == "cloud" || name == "database" || name == "disk" || name == "internet" ||
           name == "server";
}

void draw_architecture_icon(Canvas& canvas, std::string_view name, Point center, double size,
                            Color ink, Color body) {
    Pen pen(canvas, center, size, ink, body);
    if (name == "cloud") {
        draw_cloud(pen);
    } else if (name == "database") {
        draw_database(pen);
    } else if (name == "disk") {
        draw_disk(pen);
    } else if (name == "internet") {
        draw_internet(pen);
    } else if (name == "server") {
        draw_server(pen);
    } else {
        pen.dashed_box(-15, -15, 30, 30, 4);
        pen.oval(0, 0, 6, 6, false);
        pen.dot(0, 0, 1.6);
    }
}

} // namespace cdiagram::detail
