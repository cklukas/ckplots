// ckplots cdiagram — the shapes of flowchart nodes
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A shape is right when its text has room in it, nothing of it lies outside
// the size it states, and an edge that ends at its outline ends at something
// that is drawn. That is checked for every shape with texts of several
// proportions; what a shape looks like is a matter for the golden files.

#include <algorithm>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "cdiagram/render.hpp"
#include "cworks/microtest.hpp"
#include "flow_shapes.hpp"
#include "scene_overlap.hpp"

using namespace cdiagram;
using namespace cdiagram::detail;
using namespace cdiagram::detail::flow;

namespace {

std::vector<Shape> all_shapes() {
    std::vector<Shape> shapes;
    std::set<Shape> seen;
    for (const std::string& name : shape_names())
        if (const std::optional<Shape> shape = shape_by_name(name); shape && seen.insert(*shape).second)
            shapes.push_back(*shape);
    return shapes;
}

std::string name_of(Shape shape) {
    for (const std::string& name : shape_names())
        if (shape_by_name(name) == shape) return name;
    return "?";
}

bool inside(const std::vector<Point>& polygon, Point p) {
    bool in = false;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const Point a = polygon[i], b = polygon[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

/// The strokes of a part as polylines.
std::vector<std::vector<Point>> strokes(const Part& part) {
    if (const auto* r = std::get_if<RectF>(&part.form))
        return {{{r->x, r->y}, {r->x + r->w, r->y}, {r->x + r->w, r->y + r->h}, {r->x, r->y + r->h}, {r->x, r->y}}};
    if (const auto* d = std::get_if<Disc>(&part.form)) {
        std::vector<Point> ring = circle_outline(d->center, d->radius);
        ring.push_back(ring.front());
        return {ring};
    }
    if (const auto* polygon = std::get_if<std::vector<Point>>(&part.form)) {
        std::vector<Point> ring = *polygon;
        ring.push_back(ring.front());
        return {ring};
    }
    return cplot::flatten_path(std::get<cplot::PathItem>(part.form));
}

/// Whether the segment touches the inside of `r`.
bool crosses(Point a, Point b, const RectF& r) {
    double t0 = 0.0, t1 = 1.0;
    const auto clip = [&](double p, double q) {
        if (p == 0.0) return q > 0.0;
        const double t = q / p;
        if (p < 0.0) t0 = std::max(t0, t);
        else t1 = std::min(t1, t);
        return t0 < t1;
    };
    const double dx = b.x - a.x, dy = b.y - a.y;
    return clip(-dx, a.x - r.x) && clip(dx, r.x + r.w - a.x) && clip(-dy, a.y - r.y) && clip(dy, r.y + r.h - a.y);
}

const std::vector<DagNodeSize> kTexts{{8.0, 16.0}, {60.0, 16.0}, {200.0, 16.0}, {120.0, 65.0}, {30.0, 160.0}};

} // namespace

TEST_CASE("every shape has room for its text") {
    for (const Shape shape : all_shapes()) {
        for (const DagNodeSize& text : kTexts) {
            const Figure f = figure_of(shape, text, {}, FlowDir::Down);
            if (!f.holds_text) continue;
            const RectF r{f.text.x - text.w / 2.0, f.text.y - text.h / 2.0, text.w, text.h};
            // The corners of the text lie in the outline.
            bool fits = true;
            for (const Point p : {Point{r.x, r.y}, Point{r.x + r.w, r.y}, Point{r.x, r.y + r.h}, Point{r.x + r.w, r.y + r.h}})
                fits = fits && inside(f.outline, p);
            // And no line of the shape runs through it.
            for (const Part& part : f.parts)
                for (const std::vector<Point>& line : strokes(part)) {
                    // The sheets behind the first one are covered by it.
                    if ((shape == Shape::StackedRect || shape == Shape::Documents) && &part != &f.parts.back()) continue;
                    for (std::size_t i = 0; i + 1 < line.size(); ++i) fits = fits && !crosses(line[i], line[i + 1], r);
                }
            const std::string what = name_of(shape) + " has room for a text of " + std::to_string(text.w) + " x " +
                                     std::to_string(text.h);
            microtest::check(fits, __FILE__, __LINE__, what.c_str());
        }
    }
}

TEST_CASE("every shape stays inside the size it states") {
    for (const Shape shape : all_shapes()) {
        for (const DagNodeSize& text : kTexts) {
            for (const FlowDir flow : {FlowDir::Down, FlowDir::Right}) {
                const Figure f = figure_of(shape, text, {}, flow);
                double lo_x = 0.0, hi_x = 0.0, lo_y = 0.0, hi_y = 0.0;
                for (const Part& part : f.parts)
                    for (const std::vector<Point>& line : strokes(part))
                        for (const Point p : line) {
                            lo_x = std::min(lo_x, p.x);
                            hi_x = std::max(hi_x, p.x);
                            lo_y = std::min(lo_y, p.y);
                            hi_y = std::max(hi_y, p.y);
                        }
                const double hw = f.size.w / 2.0 + 0.51, hh = f.size.h / 2.0 + 0.51;
                const bool fits = lo_x >= -hw && hi_x <= hw && lo_y >= -hh && hi_y <= hh;
                microtest::check(fits, __FILE__, __LINE__, (name_of(shape) + " stays inside its size").c_str());
            }
        }
    }
}

TEST_CASE("a fork lies across the flow") {
    const Figure down = figure_of(Shape::Fork, {}, {}, FlowDir::Down);
    CHECK(down.size.w > 4.0 * down.size.h);
    const Figure right = figure_of(Shape::Fork, {}, {}, FlowDir::Right);
    CHECK(right.size.h > 4.0 * right.size.w);
}

TEST_CASE("a placeholder has the size the picture asks for") {
    Picture image;
    image.image = true;
    image.w = 120.0;
    image.h = 80.0;
    const Figure f = figure_of(image, {40.0, 16.0});
    CHECK_EQ(f.size.w, 120.0);
    CHECK_EQ(f.size.h, 100.0);
    CHECK(f.text.y > 0.0);
    image.label_above = true;
    CHECK(figure_of(image, {40.0, 16.0}).text.y < 0.0);
    Picture icon;
    icon.h = 20.0; // Mermaid's least size of an icon is 48
    CHECK_EQ(figure_of(icon, {}).size.h, 48.0);
}

TEST_CASE("every shape is drawn clear of its edges, in every direction") {
    for (const char* dir : {"TD", "LR"}) {
        for (const Shape shape : all_shapes()) {
            const std::string name = name_of(shape);
            CHECK_NO_OVERLAPS("flowchart " + std::string(dir) + "\n A[from] -->|to it| N@{ shape: " + name +
                              ", label: \"Some text\" } --> B[to]\n A --> B\n N --o N\n");
        }
    }
}
