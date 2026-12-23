// ckplots tests — is anything in a finished diagram on top of something else?
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A checker for whole drawings of the diagram types that consist of boxes and
// connections and report them (RenderOptions::regions, with the roles node,
// edge and group). It looks at the finished scene the way a reader does, so
// it needs no knowledge of the layout and stays true when the layout changes:
//
//   * a text lies inside a node completely or outside it completely;
//   * no text lies on another text, on an arrowhead or outside the canvas;
//   * no node lies on another node, and none crosses a frame;
//   * a frame lies inside another frame or beside it;
//   * no line runs through a text, not even through its own label: it has to
//     stop beside it, or the text has to have an opaque backdrop;
//   * a connection runs through no node but the two it joins;
//   * no arrowhead is hidden under a node.
//
// Usage:
//
//     CHECK_NO_OVERLAPS("flowchart TD\n  A -->|a label| B\n");
//
// or, for a scene at hand, overlap_problems(scene, regions), which returns one
// sentence per problem.
#pragma once

#include <cworks/microtest.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <cplot/scene.hpp>
#include <cplot/text.hpp>

#include "cdiagram/render.hpp"

namespace cdiagram_test {

namespace overlap_detail {

struct Named {
    std::string name;
    cplot::RectF box;
    std::size_t order = 0;  ///< when it was painted
};

struct Stroke {
    std::vector<cplot::Point> points;
    std::size_t order = 0;
};

inline cplot::RectF grown(cplot::RectF r, double by) {
    return {r.x - by, r.y - by, r.w + 2.0 * by, r.h + 2.0 * by};
}

/// Do they share more than a rim of `slack`?
inline bool meet(const cplot::RectF& a, const cplot::RectF& b, double slack) {
    return std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x) > slack &&
           std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y) > slack;
}

inline bool holds(const cplot::RectF& outer, const cplot::RectF& inner, double slack) {
    return inner.x >= outer.x - slack && inner.y >= outer.y - slack &&
           inner.x + inner.w <= outer.x + outer.w + slack &&
           inner.y + inner.h <= outer.y + outer.h + slack;
}

inline bool holds(const cplot::RectF& r, cplot::Point p) {
    return p.x >= r.x && p.x <= r.x + r.w && p.y >= r.y && p.y <= r.y + r.h;
}

/// Does the segment run through the inside of the box?
inline bool runs_through(cplot::Point p, cplot::Point q, const cplot::RectF& r) {
    if (r.w <= 0.0 || r.h <= 0.0) return false;
    double t0 = 0.0, t1 = 1.0;
    const auto clip = [&](double from, double delta, double lo, double hi) {
        if (delta == 0.0) return from > lo && from < hi;
        double a = (lo - from) / delta, b = (hi - from) / delta;
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
        return t0 < t1;
    };
    return clip(p.x, q.x - p.x, r.x, r.x + r.w) && clip(p.y, q.y - p.y, r.y, r.y + r.h);
}

inline std::string at(const cplot::RectF& r) {
    char text[96];
    std::snprintf(text, sizeof text, " [%.0f %.0f %.0fx%.0f]", r.x, r.y, r.w, r.h);
    return text;
}

} // namespace overlap_detail

/// What lies on what in `scene`, one sentence each; empty when nothing does.
/// `regions` is what the builder reported while drawing it.
inline std::vector<std::string> overlap_problems(const cplot::Scene& scene,
                                                 const std::vector<cdiagram::DrawnRegion>& regions) {
    using namespace overlap_detail;
    std::vector<std::string> problems;
    std::vector<Named> texts, nodes, frames, heads, backdrops;
    std::vector<Stroke> strokes;
    std::vector<cdiagram::DrawnRegion> paths;
    for (const cdiagram::DrawnRegion& region : regions) {
        if (region.role == 0) nodes.push_back({"node '" + region.key + "'", region.bounds});
        else if (region.role == 2) frames.push_back({"frame '" + region.key + "'", region.bounds});
        else if (region.role == 1 && region.path.size() > 1) paths.push_back(region);
    }
    std::size_t order = 0;
    for (const cplot::PlacedItem& placed : cplot::collect_items(scene.root)) {
        ++order;
        const cplot::Transform& ctm = placed.ctm; // a title moves the whole diagram down
        const auto moved = [&](std::vector<cplot::Point> points) {
            for (cplot::Point& p : points) p = ctm.apply(p);
            return points;
        };
        if (const auto* text = std::get_if<cplot::TextItem>(&*placed.item)) {
            if (text->text.empty() || text->rotation != 0.0) continue;
            const cplot::TextMetrics m =
                cplot::default_text_measurer().measure(text->text, text->font);
            // The letters themselves: capitals above the baseline, and as far
            // around the middle as a small letter is high.
            const double h = text->font.size * 0.72;
            double x = text->pos.x, y = text->pos.y - h;
            if (text->halign == cplot::HAlign::Center) x -= m.width / 2.0;
            else if (text->halign == cplot::HAlign::Right) x -= m.width;
            if (text->valign == cplot::VAlign::Middle) y = text->pos.y - h / 2.0;
            else if (text->valign == cplot::VAlign::Top) y = text->pos.y;
            texts.push_back({"text '" + text->text + "'", ctm.apply_bounds({x, y, m.width, h}), order});
        } else if (const auto* line = std::get_if<cplot::PolylineItem>(&*placed.item)) {
            if (line->style.stroke) strokes.push_back({moved(line->points), order});
        } else if (const auto* segment = std::get_if<cplot::LineItem>(&*placed.item)) {
            if (segment->style.stroke) strokes.push_back({moved({segment->a, segment->b}), order});
        } else if (const auto* rect = std::get_if<cplot::RectItem>(&*placed.item)) {
            if (rect->style.fill && rect->style.fill->a >= 0.999)
                backdrops.push_back({"backdrop", ctm.apply_bounds(rect->rect), order});
        } else if (const auto* poly = std::get_if<cplot::PolygonItem>(&*placed.item)) {
            // Canvas::arrow_head: a small filled triangle.
            if (poly->points.size() != 3 || !poly->style.fill) continue;
            double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
            for (const cplot::Point p : moved(poly->points)) {
                x0 = std::min(x0, p.x); y0 = std::min(y0, p.y);
                x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
            }
            if (x1 - x0 < 20.0 && y1 - y0 < 20.0)
                heads.push_back({"arrowhead", {x0, y0, x1 - x0, y1 - y0}, order});
        }
    }
    const auto report = [&](const Named& a, const char* what, const Named& b) {
        problems.push_back(a.name + at(a.box) + " " + what + " " + b.name + at(b.box));
    };
    const Named canvas{"the canvas", {0.0, 0.0, scene.width, scene.height}};

    for (const std::vector<Named>* list : {&texts, &nodes, &frames, &heads})
        for (const Named& item : *list)
            if (!holds(canvas.box, item.box, 0.01)) report(item, "sticks out of", canvas);
    for (const cdiagram::DrawnRegion& path : paths)
        for (const cplot::Point p : path.path)
            if (!holds(canvas.box, p)) {
                problems.push_back("connection " + path.key + " leaves the canvas");
                break;
            }

    std::vector<Named> labels;  // the texts outside nodes
    for (const Named& text : texts) {
        bool in_node = false;
        for (const Named& node : nodes) {
            if (holds(node.box, text.box, 0.5)) in_node = true;
            else if (meet(node.box, text.box, 0.5)) report(text, "lies on the edge of", node);
        }
        if (!in_node) labels.push_back(text);
    }
    for (std::size_t i = 0; i < texts.size(); ++i)
        for (std::size_t j = i + 1; j < texts.size(); ++j)
            if (meet(texts[i].box, texts[j].box, 0.5)) report(texts[i], "lies on", texts[j]);
    for (const Named& head : heads) {
        for (const Named& text : texts)
            if (meet(head.box, text.box, 0.5)) report(head, "lies on", text);
        const cplot::Point middle{head.box.x + head.box.w / 2.0, head.box.y + head.box.h / 2.0};
        // A head at a slanted or round outline lies in the corner of the
        // node's box, so only its nearness to the middle tells.
        for (const Named& node : nodes)
            if (holds(grown(node.box, -std::min(node.box.w, node.box.h) * 0.3), middle))
                report(head, "is hidden under", node);
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        for (std::size_t j = i + 1; j < nodes.size(); ++j)
            if (meet(nodes[i].box, nodes[j].box, 0.5)) report(nodes[i], "lies on", nodes[j]);
        for (const Named& frame : frames)
            if (meet(nodes[i].box, frame.box, 0.5) && !holds(frame.box, nodes[i].box, 0.5))
                report(nodes[i], "crosses", frame);
    }
    for (std::size_t i = 0; i < frames.size(); ++i)
        for (std::size_t j = i + 1; j < frames.size(); ++j)
            if (meet(frames[i].box, frames[j].box, 0.5) && !holds(frames[i].box, frames[j].box, 0.5) &&
                !holds(frames[j].box, frames[i].box, 0.5))
                report(frames[i], "crosses", frames[j]);
    for (const Named& label : labels)
        for (const Named& frame : frames)
            if (meet(label.box, frame.box, 0.5) && !holds(frame.box, label.box, 0.5))
                report(label, "crosses", frame);

    for (const cdiagram::DrawnRegion& path : paths) {
        const std::vector<cplot::Point>& p = path.path;
        const auto crosses = [&](const cplot::RectF& box) {
            for (std::size_t i = 0; i + 1 < p.size(); ++i)
                if (runs_through(p[i], p[i + 1], box)) return true;
            return false;
        };
        for (const Named& node : nodes) {
            const cplot::RectF rim = grown(node.box, 1.5);
            if (holds(rim, p.front()) || holds(rim, p.back())) continue;
            if (crosses(grown(node.box, -1.0)))
                problems.push_back("connection " + path.key + " runs through " + node.name + at(node.box));
        }
    }
    for (const Named& text : texts) {
        std::size_t hidden = 0;  // what was painted before this is under a backdrop
        for (const Named& backdrop : backdrops)
            if (backdrop.order < text.order && holds(backdrop.box, text.box, 0.5))
                hidden = std::max(hidden, backdrop.order);
        const cplot::RectF box = grown(text.box, -0.5);
        for (const Stroke& stroke : strokes) {
            if (stroke.order < hidden) continue;
            bool through = false;
            for (std::size_t i = 0; i + 1 < stroke.points.size() && !through; ++i)
                through = runs_through(stroke.points[i], stroke.points[i + 1], box);
            if (through) problems.push_back("a line runs through " + text.name + at(text.box));
        }
    }
    return problems;
}

/// The same for a source: render it and look.
inline std::vector<std::string> overlap_problems(std::string_view source,
                                                 cdiagram::RenderOptions options = {}) {
    std::vector<cdiagram::DrawnRegion> regions;
    options.regions = &regions;
    const cplot::Scene scene = cdiagram::render(source, options);
    return overlap_problems(scene, regions);
}

inline void check_no_overlaps(std::string_view source, const char* file, int line) {
    const std::vector<std::string> problems = overlap_problems(source);
    std::string all;
    for (const std::string& problem : problems) all += "\n  " + problem;
    microtest::check(problems.empty(), file, line,
                     ("nothing overlaps in\n" + std::string(source) + all).c_str());
}

} // namespace cdiagram_test

#define CHECK_NO_OVERLAPS(source) ::cdiagram_test::check_no_overlaps((source), __FILE__, __LINE__)
