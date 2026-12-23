// ckplots tests — what a text of a finished picture stands on
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// For the middle of every text, the colours painted there before it are mixed
// as a viewer would mix them.
#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include <cplot/color.hpp>
#include <cplot/scene.hpp>

#include "chart_probe.hpp"

namespace chart_test {

inline bool inside_polygon(const std::vector<cplot::Point>& shape, cplot::Point p) {
    bool in = false;
    for (std::size_t i = 0, j = shape.size() - 1; i < shape.size(); j = i++)
        if ((shape[i].y > p.y) != (shape[j].y > p.y) &&
            p.x < (shape[j].x - shape[i].x) * (p.y - shape[i].y) / (shape[j].y - shape[i].y) +
                      shape[i].x)
            in = !in;
    return in;
}

/// The fill `item` paints at `p`, if any.
inline std::optional<cplot::Color> paint_at(const cplot::SceneItem& item, cplot::Point p) {
    if (const auto* rect = std::get_if<cplot::RectItem>(&item)) {
        const cplot::RectF& r = rect->rect;
        if (rect->style.fill && p.x >= r.x && p.x <= r.x + r.w && p.y >= r.y && p.y <= r.y + r.h)
            return rect->style.fill;
    } else if (const auto* circle = std::get_if<cplot::CircleItem>(&item)) {
        if (circle->style.fill &&
            std::hypot(p.x - circle->center.x, p.y - circle->center.y) <= circle->radius)
            return circle->style.fill;
    } else if (const auto* polygon = std::get_if<cplot::PolygonItem>(&item)) {
        if (polygon->style.fill && inside_polygon(polygon->points, p)) return polygon->style.fill;
    } else if (const auto* sector = std::get_if<cplot::SectorItem>(&item)) {
        const double dx = p.x - sector->center.x, dy = p.y - sector->center.y;
        const double r = std::hypot(dx, dy);
        double angle = std::atan2(dx, -dy) * 180.0 / 3.14159265358979323846;
        while (angle < sector->start_angle) angle += 360.0;
        if (sector->style.fill && r >= sector->radius_inner && r <= sector->radius_outer &&
            angle <= sector->end_angle)
            return sector->style.fill;
    } else if (const auto* path = std::get_if<cplot::PathItem>(&item)) {
        bool in = false; // of an odd number of its outlines: a hole is not painted
        if (path->style.fill)
            for (const std::vector<cplot::Point>& outline : cplot::flatten_path(*path))
                if (outline.size() > 2 && inside_polygon(outline, p)) in = !in;
        if (in) return path->style.fill;
    }
    return std::nullopt;
}

struct ReadText {
    std::string text;
    cplot::Color ink;         ///< of the text, as seen on `behind`
    cplot::Color behind;
    bool on_marks = false;    ///< something other than the `plain` colours is behind it
    double ratio = 21.0;      ///< WCAG contrast of the two
};

/// Every text of `scene` on a page of the colour `page`. Areas in a colour of
/// `plain` are part of the background, not marks.
inline std::vector<ReadText> read_texts(const cplot::Scene& scene, cplot::Color page,
                                        const std::vector<cplot::Color>& plain) {
    std::vector<ReadText> out;
    const std::vector<cplot::PlacedItem> drawn = cplot::collect_items(scene.root);
    for (std::size_t t = 0; t < drawn.size(); ++t) {
        const auto* label = std::get_if<cplot::TextItem>(drawn[t].item);
        if (label == nullptr || label->text.find_first_not_of(' ') == std::string::npos) continue;
        const cplot::RectF box = text_box(*label);
        const cplot::Point middle{box.x + box.w / 2.0, box.y + box.h / 2.0};
        ReadText read;
        read.text = label->text;
        read.behind = cplot::composite(scene.background, page);
        for (std::size_t i = 0; i < t; ++i) {
            const std::optional<cplot::Color> paint = paint_at(*drawn[i].item, middle);
            if (!paint || paint->a <= 0.0) continue;
            read.behind = cplot::composite(*paint, read.behind);
            read.on_marks = std::find(plain.begin(), plain.end(), *paint) == plain.end();
        }
        read.ink = cplot::composite(label->color, read.behind);
        read.ratio = cplot::contrast_ratio(read.ink, read.behind);
        out.push_back(std::move(read));
    }
    return out;
}

} // namespace chart_test
