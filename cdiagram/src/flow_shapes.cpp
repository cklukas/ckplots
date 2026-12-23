// ckplots cdiagram — the shapes of flowchart nodes
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "flow_shapes.hpp"

#include <algorithm>
#include <type_traits>
#include <utility>

#include <ckplots/math.hpp>

namespace cdiagram::detail::flow {

namespace {

struct Name {
    std::string_view name;
    Shape shape;
};

/// The names of Mermaid's documentation, short name first, aliases after it.
constexpr Name kNames[] = {
    {"bang", Shape::Bang},
    {"bolt", Shape::Bolt}, {"com-link", Shape::Bolt}, {"lightning-bolt", Shape::Bolt},
    {"bow-rect", Shape::BowRect}, {"bow-tie-rectangle", Shape::BowRect}, {"stored-data", Shape::BowRect},
    {"brace", Shape::Brace}, {"brace-l", Shape::Brace}, {"comment", Shape::Brace},
    {"brace-r", Shape::BraceRight},
    {"braces", Shape::Braces},
    {"browser", Shape::Browser},
    {"bucket", Shape::Bucket},
    {"circle", Shape::Circle}, {"circ", Shape::Circle},
    {"cloud", Shape::Cloud},
    {"console", Shape::Console},
    {"cross-circ", Shape::CrossedCircle}, {"crossed-circle", Shape::CrossedCircle}, {"summary", Shape::CrossedCircle},
    {"curv-trap", Shape::CurvedTrapezoid}, {"curved-trapezoid", Shape::CurvedTrapezoid},
    {"display", Shape::CurvedTrapezoid},
    {"cyl", Shape::Cylinder}, {"cylinder", Shape::Cylinder}, {"database", Shape::Cylinder}, {"db", Shape::Cylinder},
    {"datastore", Shape::Datastore}, {"data-store", Shape::Datastore},
    {"dbl-circ", Shape::DoubleCircle}, {"double-circle", Shape::DoubleCircle},
    {"delay", Shape::Delay}, {"half-rounded-rectangle", Shape::Delay},
    {"diam", Shape::Diamond}, {"decision", Shape::Diamond}, {"diamond", Shape::Diamond}, {"question", Shape::Diamond},
    {"div-rect", Shape::DividedRect}, {"div-proc", Shape::DividedRect}, {"divided-process", Shape::DividedRect},
    {"divided-rectangle", Shape::DividedRect},
    {"doc", Shape::Document}, {"document", Shape::Document},
    {"docs", Shape::Documents}, {"documents", Shape::Documents}, {"st-doc", Shape::Documents},
    {"stacked-document", Shape::Documents},
    {"ellipse", Shape::Ellipse},
    {"f-circ", Shape::FilledCircle}, {"filled-circle", Shape::FilledCircle}, {"junction", Shape::FilledCircle},
    {"flag", Shape::PaperTape}, {"paper-tape", Shape::PaperTape},
    {"flip-tri", Shape::FlippedTriangle}, {"flipped-triangle", Shape::FlippedTriangle},
    {"manual-file", Shape::FlippedTriangle},
    {"folder", Shape::Folder}, {"directory", Shape::Folder},
    {"fork", Shape::Fork}, {"join", Shape::Fork},
    {"fr-circ", Shape::FramedCircle}, {"framed-circle", Shape::FramedCircle}, {"stop", Shape::FramedCircle},
    {"fr-rect", Shape::Subroutine}, {"framed-rectangle", Shape::Subroutine}, {"subproc", Shape::Subroutine},
    {"subprocess", Shape::Subroutine}, {"subroutine", Shape::Subroutine},
    {"h-cyl", Shape::HorizontalCylinder}, {"das", Shape::HorizontalCylinder},
    {"horizontal-cylinder", Shape::HorizontalCylinder},
    {"hex", Shape::Hexagon}, {"hexagon", Shape::Hexagon}, {"prepare", Shape::Hexagon},
    {"hourglass", Shape::Hourglass}, {"collate", Shape::Hourglass},
    {"lean-l", Shape::LeanLeft}, {"lean-left", Shape::LeanLeft}, {"out-in", Shape::LeanLeft},
    {"lean-r", Shape::LeanRight}, {"in-out", Shape::LeanRight}, {"lean-right", Shape::LeanRight},
    {"lin-cyl", Shape::LinedCylinder}, {"disk", Shape::LinedCylinder}, {"lined-cylinder", Shape::LinedCylinder},
    {"lin-doc", Shape::LinedDocument}, {"lined-document", Shape::LinedDocument},
    {"lin-rect", Shape::LinedRect}, {"lin-proc", Shape::LinedRect}, {"lined-process", Shape::LinedRect},
    {"lined-rectangle", Shape::LinedRect}, {"shaded-process", Shape::LinedRect},
    {"notch-pent", Shape::NotchedPentagon}, {"loop-limit", Shape::NotchedPentagon},
    {"notched-pentagon", Shape::NotchedPentagon},
    {"notch-rect", Shape::Card}, {"card", Shape::Card}, {"notched-rectangle", Shape::Card},
    {"odd", Shape::Odd},
    {"person", Shape::Person},
    {"rect", Shape::Rect}, {"proc", Shape::Rect}, {"process", Shape::Rect}, {"rectangle", Shape::Rect},
    {"rounded", Shape::Rounded}, {"event", Shape::Rounded},
    {"sl-rect", Shape::SlopedRect}, {"manual-input", Shape::SlopedRect}, {"sloped-rectangle", Shape::SlopedRect},
    {"sm-circ", Shape::SmallCircle}, {"small-circle", Shape::SmallCircle}, {"start", Shape::SmallCircle},
    {"st-rect", Shape::StackedRect}, {"processes", Shape::StackedRect}, {"procs", Shape::StackedRect},
    {"stacked-rectangle", Shape::StackedRect},
    {"stadium", Shape::Stadium}, {"pill", Shape::Stadium}, {"terminal", Shape::Stadium},
    {"tag-doc", Shape::TaggedDocument}, {"tagged-document", Shape::TaggedDocument},
    {"tag-rect", Shape::TaggedRect}, {"tag-proc", Shape::TaggedRect}, {"tagged-process", Shape::TaggedRect},
    {"tagged-rectangle", Shape::TaggedRect},
    {"text", Shape::Text},
    {"trap-b", Shape::Trapezoid}, {"priority", Shape::Trapezoid}, {"trapezoid", Shape::Trapezoid},
    {"trapezoid-bottom", Shape::Trapezoid},
    {"trap-t", Shape::InvTrapezoid}, {"inv-trapezoid", Shape::InvTrapezoid}, {"manual", Shape::InvTrapezoid},
    {"trapezoid-top", Shape::InvTrapezoid},
    {"tri", Shape::Triangle}, {"extract", Shape::Triangle}, {"triangle", Shape::Triangle},
    {"win-pane", Shape::WindowPane}, {"internal-storage", Shape::WindowPane}, {"window-pane", Shape::WindowPane},
};

constexpr double kQuarter = 0.5522847498307936; ///< cubic control length for a quarter circle

using cplot::PathItem;

/// A path that also knows quarters of an ellipse: from the current point to
/// `to`, leaving along the x axis or along the y axis.
class Pen {
public:
    explicit Pen(Point start) : at_(start) { path_.move_to(start); }
    Pen& line(double x, double y) {
        path_.line_to({x, y});
        at_ = {x, y};
        return *this;
    }
    Pen& curve(Point c1, Point c2, Point to) {
        path_.curve_to(c1, c2, to);
        at_ = to;
        return *this;
    }
    Pen& quarter(double x, double y, bool along_x_first) {
        const double dx = (x - at_.x) * kQuarter, dy = (y - at_.y) * kQuarter;
        if (along_x_first) return curve({at_.x + dx, at_.y}, {x, y - dy}, {x, y});
        return curve({at_.x, at_.y + dy}, {x - dx, y}, {x, y});
    }
    /// A wave to `to`: one crest before the middle, one trough after it.
    Pen& wave(double x, double y, double amplitude) {
        const double third = (x - at_.x) / 3.0, swing = amplitude * 3.0;
        return curve({at_.x + third, at_.y - swing}, {x - third, y + swing}, {x, y});
    }
    Pen& move(double x, double y) {
        path_.move_to({x, y});
        at_ = {x, y};
        return *this;
    }
    PathItem closed() {
        path_.close();
        return path_;
    }
    PathItem open() const { return path_; }

private:
    PathItem path_{};
    Point at_{};
};

std::vector<Point> flattened(const PathItem& path) {
    std::vector<Point> out;
    if (path.subpaths.empty()) return out;
    const cplot::SubPath& sub = path.subpaths.front();
    out.push_back(sub.start);
    for (const cplot::PathSegment& segment : sub.segments) {
        if (segment.curve) {
            const Point p = out.back();
            constexpr int kSteps = 24;
            for (int i = 1; i < kSteps; ++i) {
                const double t = static_cast<double>(i) / kSteps, u = 1.0 - t;
                const double a = u * u * u, b = 3.0 * u * u * t, c = 3.0 * u * t * t, d = t * t * t;
                out.push_back({a * p.x + b * segment.c1.x + c * segment.c2.x + d * segment.to.x,
                               a * p.y + b * segment.c1.y + c * segment.c2.y + d * segment.to.y});
            }
        }
        out.push_back(segment.to);
    }
    return out;
}

RectF box(double w, double h) { return {-w / 2.0, -h / 2.0, w, h}; }

PathItem line(Point a, Point b) { return Pen(a).line(b.x, b.y).open(); }

/// A sheet with a wavy lower edge, filling w × h.
PathItem sheet(double w, double h, double wave, double dx = 0.0, double dy = 0.0) {
    const double hw = w / 2.0, hh = h / 2.0;
    return Pen({dx - hw, dy - hh}).line(dx + hw, dy - hh).line(dx + hw, dy + hh - wave)
        .wave(dx - hw, dy + hh - wave, wave).closed();
}

/// A tube standing upright, its caps `ry` high above and below their middle.
PathItem tube(double w, double h, double ry) {
    const double hw = w / 2.0, hh = h / 2.0;
    return Pen({-hw, -hh + ry}).quarter(0.0, -hh, false).quarter(hw, -hh + ry, true)
        .line(hw, hh - ry).quarter(0.0, hh, false).quarter(-hw, hh - ry, true).closed();
}

/// The rim of that tube seen from above, `down` below the top.
PathItem rim(double w, double h, double ry, double down) {
    const double hw = w / 2.0, y = -h / 2.0 + ry + down;
    return Pen({-hw, y}).quarter(0.0, y + ry, false).quarter(hw, y, true).open();
}

/// A curly brace of the given height whose point is at `x`, opening towards
/// `dir` (1 = to the right, 〈{〉).
PathItem brace(double x, double h, double dir) {
    const double hh = h / 2.0, r = 5.0;
    const double stem = x + dir * r, tip = x + dir * 2.0 * r;
    return Pen({tip, -hh}).quarter(stem, -hh + r, true).line(stem, -r).quarter(x, 0.0, false)
        .quarter(stem, r, true).line(stem, hh - r).quarter(tip, hh, false).open();
}

/// A ring of bumps around an ellipse that fills w × h: round ones make a
/// cloud, pointed ones a bang.
PathItem bumps(double w, double h, int count, bool pointed) {
    const double depth = pointed ? 0.16 : 0.12;
    const auto at = [&](double turn, double share) {
        const double angle = 360.0 * turn / count;
        return Point{w / 2.0 * share * ckplots::math::cos_deg(angle),
                     h / 2.0 * share * ckplots::math::sin_deg(angle)};
    };
    Pen pen(at(0.0, 1.0 - depth));
    for (int i = 0; i < count; ++i) {
        const Point to = at(i + 1.0, 1.0 - depth);
        if (pointed) {
            const Point tip = at(i + 0.5, 1.0);
            pen.line(tip.x, tip.y).line(to.x, to.y);
        } else {
            // The middle of this curve lies on the ellipse itself.
            const double reach = (1.0 - (1.0 - depth) * 0.25) / 0.75;
            pen.curve(at(i + 0.12, reach), at(i + 0.88, reach), to);
        }
    }
    return pen.closed();
}

} // namespace

std::optional<Shape> shape_by_name(std::string_view name) {
    for (const Name& entry : kNames)
        if (entry.name == name) return entry.shape;
    return std::nullopt;
}

const std::vector<std::string>& shape_names() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> all;
        for (const Name& entry : kNames) all.emplace_back(entry.name);
        return all;
    }();
    return names;
}

Figure figure_of(Shape shape, DagNodeSize text, Padding padding, FlowDir flow) {
    Figure f;
    const double plain_w = text.w + 2.0 * padding.x, plain_h = text.h + 2.0 * padding.y;
    double w = plain_w, h = plain_h;
    double hw = w / 2.0, hh = h / 2.0;
    const auto sized = [&](double width, double height) {
        w = width;
        h = height;
        hw = w / 2.0;
        hh = h / 2.0;
        f.size = {w, h};
    };
    const auto draw = [&](auto form, Ink ink = Ink::Body) { f.parts.push_back({std::move(form), ink}); };
    const auto polygon = [&](std::vector<Point> points) {
        f.outline = points;
        draw(std::move(points));
    };
    const auto path = [&](PathItem item) {
        f.outline = flattened(item);
        draw(std::move(item));
    };
    const auto symbol = [&](double width, double height) {
        f.holds_text = false;
        sized(width, height);
    };
    const auto disc = [&](double radius, Ink ink = Ink::Body) { draw(Disc{{}, radius}, ink); };
    sized(w, h);

    switch (shape) {
    case Shape::Rect:
        draw(box(w, h));
        break;
    case Shape::Rounded:
        path(cplot::rounded_rect_path(box(w, h), 10.0, {}));
        break;
    case Shape::Stadium:
        path(cplot::rounded_rect_path(box(w, h), hh, {}));
        break;
    case Shape::Subroutine:
        sized(plain_w + 6.0, plain_h);
        draw(box(w, h));
        draw(line({-hw + 6.0, -hh}, {-hw + 6.0, hh}), Ink::Line);
        draw(line({hw - 6.0, -hh}, {hw - 6.0, hh}), Ink::Line);
        break;
    case Shape::Cylinder:
    case Shape::LinedCylinder: {
        const double ry = 7.0, line_gap = shape == Shape::LinedCylinder ? 6.0 : 0.0;
        sized(plain_w, plain_h + 2.0 * ry + line_gap);
        path(tube(w, h, ry));
        draw(rim(w, h, ry, 0.0), Ink::Line);
        if (line_gap > 0.0) draw(rim(w, h, ry, line_gap), Ink::Line);
        // Between the lower edge of the lid and that of the tube.
        f.text = {0.0, (ry + line_gap) / 2.0};
        break;
    }
    case Shape::HorizontalCylinder: {
        const double rx = 7.0;
        sized(plain_w + 3.0 * rx, plain_h);
        path(Pen({-hw + rx, -hh}).line(hw - rx, -hh).quarter(hw, 0.0, true).quarter(hw - rx, hh, false)
                 .line(-hw + rx, hh).quarter(-hw, 0.0, true).quarter(-hw + rx, -hh, false).closed());
        draw(Pen({hw - rx, -hh}).quarter(hw - 2.0 * rx, 0.0, true).quarter(hw - rx, hh, false).open(), Ink::Line);
        f.text = {-rx / 2.0, 0.0};
        break;
    }
    case Shape::Circle:
    case Shape::DoubleCircle: {
        // The text inscribes in the circle only if the diameter spans its
        // diagonal; the second ring needs room of its own.
        const double ring = shape == Shape::DoubleCircle ? 10.0 : 0.0;
        const double d = ckplots::math::hypot(text.w, text.h) + 2.0 * padding.x + ring;
        sized(d, d);
        disc(hw);
        if (ring > 0.0) disc(hw - 4.0, Ink::Line);
        f.outline = circle_outline({}, hw);
        break;
    }
    case Shape::Ellipse: {
        // A w×h text fits an ellipse √2 times as large.
        constexpr double kFit = 1.4142135623730951;
        sized(text.w * kFit + 2.0 * padding.x, text.h * kFit + 2.0 * padding.y);
        path(cplot::ellipse_path(box(w, h), {}));
        break;
    }
    case Shape::Odd: {
        // The notch on the left takes from the room of the text.
        const double k = std::min(12.0, hh);
        sized(plain_w + k, plain_h);
        polygon({{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}, {-hw + k, 0.0}});
        f.text = {k / 2.0, 0.0};
        break;
    }
    case Shape::Diamond: {
        // A w×h text fits a rhombus when w/W + h/H <= 1; making each side
        // w + h guarantees that, with the padding as slack.
        const double reach = text.w + text.h;
        sized(std::max(reach + 2.0 * padding.x, 66.0), std::max(reach + 2.0 * padding.y, 44.0));
        polygon(diamond_outline({}, w, h));
        break;
    }
    case Shape::Hexagon:
    case Shape::LeanRight:
    case Shape::LeanLeft:
    case Shape::Trapezoid:
    case Shape::InvTrapezoid: {
        // A side that slants by k takes k·(text height / height) from each
        // end of the first and the last line.
        const double k = 14.0;
        sized(plain_w + 2.0 * k * (text.h / plain_h), plain_h);
        if (shape == Shape::Hexagon)
            polygon({{-hw + k, -hh}, {hw - k, -hh}, {hw, 0.0}, {hw - k, hh}, {-hw + k, hh}, {-hw, 0.0}});
        else if (shape == Shape::LeanRight)
            polygon({{-hw + k, -hh}, {hw, -hh}, {hw - k, hh}, {-hw, hh}});
        else if (shape == Shape::LeanLeft)
            polygon({{-hw, -hh}, {hw - k, -hh}, {hw, hh}, {-hw + k, hh}});
        else if (shape == Shape::Trapezoid)
            polygon({{-hw + k, -hh}, {hw - k, -hh}, {hw, hh}, {-hw, hh}});
        else
            polygon({{-hw, -hh}, {hw, -hh}, {hw - k, hh}, {-hw + k, hh}});
        break;
    }
    case Shape::Card: {
        const double k = 12.0;
        sized(plain_w + k / 2.0, plain_h);
        polygon({{-hw + k, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}, {-hw, -hh + k}});
        break;
    }
    case Shape::SlopedRect: {
        const double k = 12.0;
        sized(plain_w, plain_h + k);
        polygon({{-hw, -hh + k}, {hw, -hh}, {hw, hh}, {-hw, hh}});
        f.text = {0.0, k / 2.0};
        break;
    }
    case Shape::NotchedPentagon: {
        const double k = 12.0;
        sized(plain_w, plain_h + k / 2.0);
        polygon({{-hw + k, -hh}, {hw - k, -hh}, {hw, -hh + k}, {hw, hh}, {-hw, hh}, {-hw, -hh + k}});
        f.text = {0.0, k / 4.0};
        break;
    }
    case Shape::Triangle:
    case Shape::FlippedTriangle: {
        // The text stands on the base, where the triangle is wide: its upper
        // corners just touch the sides. The height is 0.8 of the base.
        const double base = text.w + 12.0 + (text.h + padding.y) / 0.8;
        sized(std::max(base, 40.0), std::max(base, 40.0) * 0.8);
        const double y = hh - padding.y - text.h / 2.0;
        if (shape == Shape::Triangle) polygon({{0.0, -hh}, {hw, hh}, {-hw, hh}});
        else polygon({{-hw, -hh}, {hw, -hh}, {0.0, hh}});
        f.text = {0.0, shape == Shape::Triangle ? y : -y};
        break;
    }
    case Shape::LinedRect:
        sized(plain_w + 8.0, plain_h);
        draw(box(w, h));
        draw(line({-hw + 8.0, -hh}, {-hw + 8.0, hh}), Ink::Line);
        f.text = {4.0, 0.0};
        break;
    case Shape::DividedRect:
        sized(plain_w, plain_h + 9.0);
        draw(box(w, h));
        draw(line({-hw, -hh + 9.0}, {hw, -hh + 9.0}), Ink::Line);
        f.text = {0.0, 4.5};
        break;
    case Shape::WindowPane:
        sized(plain_w + 8.0, plain_h + 8.0);
        draw(box(w, h));
        draw(line({-hw + 8.0, -hh}, {-hw + 8.0, hh}), Ink::Line);
        draw(line({-hw, -hh + 8.0}, {hw, -hh + 8.0}), Ink::Line);
        f.text = {4.0, 4.0};
        break;
    case Shape::StackedRect: {
        const double k = 5.0;
        sized(plain_w + 2.0 * k, plain_h + 2.0 * k);
        for (const double shift : {2.0, 1.0, 0.0})
            draw(RectF{-hw + shift * k, -hh + (2.0 - shift) * k, plain_w, plain_h});
        f.text = {-k, k};
        break;
    }
    case Shape::TaggedRect: {
        const double k = 12.0;
        sized(plain_w, plain_h + 4.0);
        draw(box(w, h));
        draw(Pen({hw - k * 1.4, hh}).quarter(hw, hh - k, true).open(), Ink::Line);
        f.text = {0.0, -2.0};
        break;
    }
    case Shape::Document:
    case Shape::LinedDocument:
    case Shape::TaggedDocument: {
        const double wave = 5.0;
        const double margin = shape == Shape::LinedDocument ? 8.0 : 0.0;
        sized(plain_w + margin, plain_h + 2.0 * wave);
        path(sheet(w, h, wave));
        if (margin > 0.0) draw(line({-hw + margin, -hh}, {-hw + margin, hh - wave * 0.35}), Ink::Line);
        if (shape == Shape::TaggedDocument)
            draw(Pen({hw - 17.0, hh - wave * 1.7}).quarter(hw, hh - wave - 13.0, true).open(), Ink::Line);
        f.text = {margin / 2.0, -wave};
        break;
    }
    case Shape::Documents: {
        const double wave = 5.0, k = 5.0;
        const double sheet_h = plain_h + 2.0 * wave;
        sized(plain_w + 2.0 * k, sheet_h + 2.0 * k);
        for (const double shift : {1.0, 0.0, -1.0}) draw(sheet(plain_w, sheet_h, wave, shift * k, -shift * k));
        f.text = {-k, k - wave};
        break;
    }
    case Shape::PaperTape: {
        const double wave = 5.0;
        sized(plain_w, plain_h + 4.0 * wave);
        path(Pen({-hw, -hh + wave}).wave(hw, -hh + wave, -wave).line(hw, hh - wave).wave(-hw, hh - wave, wave)
                 .closed());
        break;
    }
    case Shape::Delay: {
        const double r = hh;
        sized(text.w + 2.0 * padding.x + r * 0.5, plain_h);
        path(Pen({-hw, -hh}).line(hw - r, -hh).quarter(hw, 0.0, true).quarter(hw - r, hh, false).line(-hw, hh)
                 .closed());
        f.text = {-r * 0.25, 0.0};
        break;
    }
    case Shape::CurvedTrapezoid: {
        const double k = 14.0, r = hh * 0.6;
        sized(plain_w + k * 0.6 + r * 0.5, plain_h);
        path(Pen({-hw + k, -hh}).line(hw - r, -hh).quarter(hw, 0.0, true).quarter(hw - r, hh, false)
                 .line(-hw + k, hh).line(-hw, 0.0).closed());
        f.text = {k * 0.3 - r * 0.25, 0.0};
        break;
    }
    case Shape::BowRect: {
        const double r = 8.0;
        sized(plain_w + 2.0 * r, plain_h);
        path(Pen({-hw + r, -hh}).line(hw, -hh).quarter(hw - r, 0.0, true).quarter(hw, hh, false)
                 .line(-hw + r, hh).quarter(-hw, 0.0, true).quarter(-hw + r, -hh, false).closed());
        break;
    }
    case Shape::Datastore: {
        // Open at its sides: only the upper and the lower line are drawn.
        cplot::PathItem lines = Pen({-hw, -hh}).line(hw, -hh).move(-hw, hh).line(hw, hh).open();
        draw(box(w, h), Ink::Body);
        f.parts.back().edgeless = true;
        draw(std::move(lines), Ink::Line);
        break;
    }
    case Shape::Brace:
    case Shape::BraceRight:
    case Shape::Braces: {
        const bool left = shape != Shape::BraceRight, right = shape != Shape::Brace;
        const double room = 14.0;
        sized(text.w + (left ? room : 4.0) + (right ? room : 4.0), std::max(text.h + 8.0, 24.0));
        f.text_on_fill = false;
        if (left) draw(brace(-hw, h, 1.0), Ink::Line);
        if (right) draw(brace(hw, h, -1.0), Ink::Line);
        f.text = {((left ? room : 4.0) - (right ? room : 4.0)) / 2.0, 0.0};
        break;
    }
    case Shape::Text:
        sized(text.w + 8.0, text.h + 8.0);
        f.text_on_fill = false;
        break;
    case Shape::Cloud:
        sized(text.w * 1.35 + 40.0, text.h * 1.5 + 34.0);
        path(bumps(w, h, 9, false));
        break;
    case Shape::Bang:
        sized(text.w * 1.45 + 44.0, text.h * 1.6 + 38.0);
        path(bumps(w, h, 14, true));
        break;
    case Shape::Bolt:
        symbol(30.0, 40.0);
        polygon({{4.0, -hh}, {-hw, 5.0}, {-2.0, 5.0}, {-6.0, hh}, {hw, -6.0}, {2.0, -6.0}, {9.0, -hh}});
        f.outline = box_outline({}, w, h);
        break;
    case Shape::Hourglass:
        symbol(30.0, 34.0);
        polygon({{-hw, -hh}, {hw, -hh}, {-hw, hh}, {hw, hh}});
        f.outline = box_outline({}, w, h);
        break;
    case Shape::Fork: {
        const bool upright = flow == FlowDir::Right || flow == FlowDir::Left;
        symbol(upright ? 8.0 : 70.0, upright ? 70.0 : 8.0);
        draw(box(w, h), Ink::Solid);
        break;
    }
    case Shape::SmallCircle:
        symbol(16.0, 16.0);
        disc(hw);
        f.outline = circle_outline({}, hw);
        break;
    case Shape::FilledCircle:
        symbol(14.0, 14.0);
        disc(hw, Ink::Solid);
        f.outline = circle_outline({}, hw);
        break;
    case Shape::FramedCircle:
        symbol(20.0, 20.0);
        disc(hw);
        disc(hw - 4.0, Ink::Solid);
        f.outline = circle_outline({}, hw);
        break;
    case Shape::CrossedCircle: {
        symbol(32.0, 32.0);
        disc(hw);
        const double k = hw * 0.7071067811865476;
        draw(Pen({-k, -k}).line(k, k).move(k, -k).line(-k, k).open(), Ink::Line);
        f.outline = circle_outline({}, hw);
        break;
    }
    case Shape::Browser:
    case Shape::Console: {
        const double bar = shape == Shape::Browser ? 14.0 : 0.0, prompt = shape == Shape::Console ? 16.0 : 0.0;
        sized(std::max(plain_w + prompt, 60.0), plain_h + bar);
        path(cplot::rounded_rect_path(box(w, h), 4.0, {}));
        if (bar > 0.0) {
            draw(line({-hw, -hh + bar}, {hw, -hh + bar}), Ink::Line);
            for (int i = 0; i < 3; ++i) draw(Disc{{-hw + 9.0 + 8.0 * i, -hh + bar / 2.0}, 2.0}, Ink::Solid);
        } else {
            // A prompt, `>_`, in front of the text.
            draw(Pen({-hw + 9.0, -4.0}).line(-hw + 14.0, 0.0).line(-hw + 9.0, 4.0).move(-hw + 16.0, 5.0)
                     .line(-hw + 22.0, 5.0).open(),
                 Ink::Line);
        }
        f.text = {prompt / 2.0, bar / 2.0};
        break;
    }
    case Shape::Bucket: {
        const double ry = 6.0, k = 10.0;
        sized(plain_w + 2.0 * k, plain_h + 3.0 * ry);
        path(Pen({-hw, -hh + ry}).quarter(0.0, -hh, false).quarter(hw, -hh + ry, true).line(hw - k, hh - ry * 0.6)
                 .quarter(0.0, hh, false).quarter(-hw + k, hh - ry * 0.6, true).closed());
        draw(rim(w, h, ry, 0.0), Ink::Line);
        f.text = {0.0, ry * 0.7};
        break;
    }
    case Shape::Folder: {
        const double tab = 8.0;
        sized(std::max(plain_w, 48.0), plain_h + tab);
        polygon({{-hw, -hh}, {-hw + 20.0, -hh}, {-hw + 26.0, -hh + tab}, {hw, -hh + tab}, {hw, hh}, {-hw, hh}});
        f.text = {0.0, tab / 2.0};
        break;
    }
    case Shape::Person: {
        // Head and shoulders; the text stands in the body.
        const double r = 12.0;
        sized(std::max(plain_w, 54.0), plain_h + 2.0 * r);
        const double top = -hh + 2.0 * r - 3.0, round = std::min(16.0, plain_h / 2.0);
        draw(Pen({-hw, hh}).line(-hw, top + round).quarter(-hw + round, top, false).line(hw - round, top)
                 .quarter(hw, top + round, true).line(hw, hh).closed());
        draw(Disc{{0.0, -hh + r}, r});
        f.text = {0.0, r - 1.5};
        break;
    }
    }
    if (f.outline.empty()) f.outline = box_outline({}, w, h);
    return f;
}

Figure figure_of(const Picture& picture, DagNodeSize text) {
    // Mermaid draws an icon at least 48 high; an image without a size gets
    // that of a small picture. A single given side is that of a square icon,
    // or of an image in the usual proportion of 3 to 2.
    const double ratio = picture.image ? 1.5 : 1.0;
    double h = picture.h > 0.0 ? picture.h : picture.w > 0.0 && picture.image ? picture.w / ratio : 0.0;
    h = std::max(h > 0.0 ? h : picture.image ? 64.0 : 48.0, picture.image ? 24.0 : 48.0);
    const double w = picture.image && picture.w > 0.0 ? picture.w : h * ratio;
    const double gap = text.h > 0.0 ? 4.0 : 0.0;

    Figure f;
    f.text_on_fill = false;
    f.size = {std::max(w, text.w + 8.0), h + gap + text.h};
    const double side = picture.label_above ? 1.0 : -1.0;
    const Point middle{0.0, side * (gap + text.h) / 2.0};
    f.text = {0.0, -side * (h + gap) / 2.0};
    const RectF frame{middle.x - w / 2.0, middle.y - h / 2.0, w, h};
    const auto at = [&](double x, double y) { return Point{frame.x + x * w, frame.y + y * h}; };
    if (picture.form == "circle") f.parts.push_back({Disc{middle, h / 2.0}, Ink::Body});
    else if (picture.form == "rounded") f.parts.push_back({cplot::rounded_rect_path(frame, 8.0, {}), Ink::Body});
    else f.parts.push_back({frame, Ink::Body});
    if (picture.image) {
        // A landscape, the usual sign for "a picture goes here".
        const Point left = at(0.12, 0.82), peak = at(0.38, 0.42), dip = at(0.56, 0.68), hill = at(0.68, 0.54),
                    right = at(0.88, 0.82);
        f.parts.push_back({std::vector<Point>{left, peak, dip, hill, right}, Ink::Line});
        f.parts.push_back({Disc{at(0.72, 0.28), h * 0.08}, Ink::Line});
    } else {
        // A square, a triangle and a circle: "a symbol goes here".
        const double r = h * 0.11;
        const Point box_at = at(0.36, 0.63), disc_at = at(0.64, 0.63), top = at(0.5, 0.25);
        f.parts.push_back({RectF{box_at.x - r, box_at.y - r, 2.0 * r, 2.0 * r}, Ink::Line});
        f.parts.push_back({Disc{disc_at, r}, Ink::Line});
        f.parts.push_back(
            {std::vector<Point>{top, {top.x + r * 1.15, top.y + 2.0 * r}, {top.x - r * 1.15, top.y + 2.0 * r}}, Ink::Line});
    }
    f.outline = box_outline({}, f.size.w, f.size.h);
    return f;
}

void draw_figure(Canvas& canvas, const Figure& figure, Point center, const ShapeStyle& style) {
    const auto moved = [&](Point p) { return Point{p.x + center.x, p.y + center.y}; };
    for (const Part& part : figure.parts) {
        ShapeStyle ink = style;
        if (part.ink == Ink::Line) ink.fill.reset();
        if (part.ink == Ink::Solid) ink.fill = style.stroke;
        if (part.edgeless) ink.stroke.reset();
        std::visit(
            [&](const auto& form) {
                using Form = std::decay_t<decltype(form)>;
                if constexpr (std::is_same_v<Form, RectF>) {
                    canvas.rect({form.x + center.x, form.y + center.y, form.w, form.h}, ink);
                } else if constexpr (std::is_same_v<Form, Disc>) {
                    canvas.circle(moved(form.center), form.radius, ink);
                } else if constexpr (std::is_same_v<Form, PathItem>) {
                    PathItem item = form;
                    item.style = ink;
                    for (cplot::SubPath& sub : item.subpaths) {
                        sub.start = moved(sub.start);
                        for (cplot::PathSegment& segment : sub.segments) {
                            segment.to = moved(segment.to);
                            if (!segment.curve) continue;
                            segment.c1 = moved(segment.c1);
                            segment.c2 = moved(segment.c2);
                        }
                    }
                    canvas.path(std::move(item));
                } else {
                    std::vector<Point> points = form;
                    for (Point& p : points) p = moved(p);
                    canvas.polygon(std::move(points), ink);
                }
            },
            part.form);
    }
}

std::vector<Point> outline_at(const Figure& figure, Point center) {
    std::vector<Point> points = figure.outline;
    for (Point& p : points) p = {p.x + center.x, p.y + center.y};
    return points;
}

} // namespace cdiagram::detail::flow
