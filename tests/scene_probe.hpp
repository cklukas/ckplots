// ckplots tests — what a rendered diagram shows
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A test of a diagram asks about its meaning: is this name drawn, inside that
// box, left of the other, in this colour, and does nothing lie on top of it?
// `drawn(source)` renders a diagram and gives its texts and shapes as plain
// lists with their final positions, and the diagnostics beside them.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <cplot/scene.hpp>
#include <cplot/text.hpp>

#include "cdiagram/render.hpp"

namespace probe {

/// One text element: its characters, the box they cover, and how they look.
struct Word {
    std::string text;
    cplot::RectF box;
    cplot::Color color;
    cplot::Font font;
};

/// One shape: the box around it and its paint. `kind` is "line", "rect",
/// "circle", "path", "polygon", "polyline" or "sector".
struct Shape {
    std::string kind;
    cplot::RectF box;
    cplot::ShapeStyle style;
    std::vector<cplot::Point> points; ///< the vertices of a line, polyline or polygon
};

struct Drawing {
    cplot::Scene scene;
    cworks::Diagnostics diagnostics;
    std::vector<cdiagram::DrawnRegion> regions;
    std::vector<Word> words;
    std::vector<Shape> shapes;

    std::vector<const Word*> all(std::string_view text) const {
        std::vector<const Word*> out;
        for (const Word& word : words)
            if (word.text == text) out.push_back(&word);
        return out;
    }
    /// The first text element that reads exactly `text`, or null.
    const Word* word(std::string_view text) const {
        const std::vector<const Word*> found = all(text);
        return found.empty() ? nullptr : found.front();
    }
    bool shows(std::string_view text) const { return word(text) != nullptr; }
    /// Whether any text element contains `part`: for what must not be shown.
    bool mentions(std::string_view part) const {
        return std::any_of(words.begin(), words.end(), [&](const Word& word) {
            return word.text.find(part) != std::string::npos;
        });
    }
    /// Whether a diagnostic contains `part`.
    bool reports(std::string_view part) const {
        return std::any_of(diagnostics.begin(), diagnostics.end(), [&](const auto& d) {
            return d.message.find(part) != std::string::npos;
        });
    }
    /// All diagnostics, one per line, for a failure message.
    std::string report() const {
        std::string out;
        for (const auto& d : diagnostics) out += d.message + "\n";
        return out;
    }
    std::size_t count(std::string_view kind) const {
        return static_cast<std::size_t>(std::count_if(
            shapes.begin(), shapes.end(), [&](const Shape& s) { return s.kind == kind; }));
    }
    /// The smallest filled shape that contains the middle of `word`.
    const Shape* box_of(std::string_view text) const {
        const Word* const target = word(text);
        if (target == nullptr) return nullptr;
        const double x = target->box.x + target->box.w / 2.0;
        const double y = target->box.y + target->box.h / 2.0;
        const Shape* best = nullptr;
        for (const Shape& shape : shapes) {
            if (!shape.style.fill || shape.style.fill->a < 0.05) continue;
            if (x < shape.box.x || x > shape.box.x + shape.box.w || y < shape.box.y ||
                y > shape.box.y + shape.box.h)
                continue;
            if (best == nullptr || shape.box.w * shape.box.h <= best->box.w * best->box.h)
                best = &shape;
        }
        return best;
    }
    /// The texts that lie on top of another text, as "a / b" pairs.
    std::string overlapping_words() const {
        std::string out;
        for (std::size_t i = 0; i < words.size(); ++i)
            for (std::size_t j = i + 1; j < words.size(); ++j)
                if (overlap(words[i].box, words[j].box))
                    out += words[i].text + " / " + words[j].text + "\n";
        return out;
    }
    /// The texts that leave the picture.
    std::string words_outside() const {
        std::string out;
        for (const Word& w : words)
            if (w.box.x < -0.5 || w.box.y < -0.5 || w.box.x + w.box.w > scene.width + 0.5 ||
                w.box.y + w.box.h > scene.height + 0.5)
                out += w.text + "\n";
        return out;
    }

    static bool overlap(const cplot::RectF& a, const cplot::RectF& b) {
        constexpr double kTouch = 1.0;
        return a.x + kTouch < b.x + b.w && b.x + kTouch < a.x + a.w && a.y + kTouch < b.y + b.h &&
               b.y + kTouch < a.y + a.h;
    }
};

inline cplot::RectF bounds_of(const std::vector<cplot::Point>& points) {
    if (points.empty()) return {};
    double x0 = points[0].x, x1 = x0, y0 = points[0].y, y1 = y0;
    for (const cplot::Point& p : points) {
        x0 = std::min(x0, p.x);
        x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y);
        y1 = std::max(y1, p.y);
    }
    return {x0, y0, x1 - x0, y1 - y0};
}

inline void take_apart(Drawing& out) {
    for (const cplot::PlacedItem& placed : cplot::collect_items(out.scene.root)) {
        const cplot::Transform& ctm = placed.ctm;
        const auto shape = [&](const char* kind, std::vector<cplot::Point> points,
                               const cplot::ShapeStyle& style) {
            for (cplot::Point& p : points) p = ctm.apply(p);
            out.shapes.push_back({kind, bounds_of(points), style, points});
        };
        std::visit(
            [&](const auto& item) {
                using Item = std::decay_t<decltype(item)>;
                if constexpr (std::is_same_v<Item, cplot::TextItem>) {
                    const double w = cplot::default_text_measurer().measure(item.text, item.font).width;
                    const double h = item.font.size;
                    double x = item.pos.x;
                    if (item.halign == cplot::HAlign::Center) x -= w / 2.0;
                    if (item.halign == cplot::HAlign::Right) x -= w;
                    double y = item.pos.y - 0.74 * h;
                    if (item.valign == cplot::VAlign::Top) y = item.pos.y;
                    if (item.valign == cplot::VAlign::Middle) y = item.pos.y - h / 2.0;
                    if (item.valign == cplot::VAlign::Bottom) y = item.pos.y - h;
                    cplot::RectF box{x, y, w, h};
                    if (item.rotation != 0.0) {
                        const cplot::Transform turn =
                            cplot::Transform::translate(-item.pos.x, -item.pos.y)
                                .then(cplot::Transform::rotate_deg(item.rotation))
                                .then(cplot::Transform::translate(item.pos.x, item.pos.y));
                        box = turn.apply_bounds(box);
                    }
                    out.words.push_back({item.text, ctm.apply_bounds(box), item.color, item.font});
                } else if constexpr (std::is_same_v<Item, cplot::LineItem>) {
                    shape("line", {item.a, item.b}, item.style);
                } else if constexpr (std::is_same_v<Item, cplot::PolylineItem>) {
                    shape("polyline", item.points, item.style);
                } else if constexpr (std::is_same_v<Item, cplot::PolygonItem>) {
                    shape("polygon", item.points, item.style);
                } else if constexpr (std::is_same_v<Item, cplot::RectItem>) {
                    const cplot::RectF& r = item.rect;
                    shape("rect", {{r.x, r.y}, {r.x + r.w, r.y + r.h}}, item.style);
                } else if constexpr (std::is_same_v<Item, cplot::CircleItem>) {
                    shape("circle",
                          {{item.center.x - item.radius, item.center.y - item.radius},
                           {item.center.x + item.radius, item.center.y + item.radius}},
                          item.style);
                } else if constexpr (std::is_same_v<Item, cplot::PathItem>) {
                    std::vector<cplot::Point> points;
                    for (const cplot::SubPath& sub : item.subpaths) {
                        points.push_back(sub.start);
                        for (const cplot::PathSegment& s : sub.segments) points.push_back(s.to);
                    }
                    shape("path", std::move(points), item.style);
                } else if constexpr (std::is_same_v<Item, cplot::SectorItem>) {
                    shape("sector",
                          {{item.center.x - item.radius_outer, item.center.y - item.radius_outer},
                           {item.center.x + item.radius_outer, item.center.y + item.radius_outer}},
                          item.style);
                }
            },
            *placed.item);
    }
}

/// Render `source` and take the picture apart.
inline Drawing drawn(std::string_view source, cdiagram::RenderOptions options = {}) {
    Drawing out;
    options.diagnostics = &out.diagnostics;
    options.regions = &out.regions;
    out.scene = cdiagram::render(source, options);
    take_apart(out);
    return out;
}

/// The contrast ratio of two opaque colours (WCAG 2).
inline double contrast(const cplot::Color& a, const cplot::Color& b) {
    const auto luminance = [](const cplot::Color& c) {
        const auto channel = [](std::uint8_t byte) {
            const double v = byte / 255.0;
            return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * channel(c.r) + 0.7152 * channel(c.g) + 0.0722 * channel(c.b);
    };
    const double la = luminance(a);
    const double lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

/// `top` painted over `below`.
inline cplot::Color over(const cplot::Color& top, const cplot::Color& below) {
    const auto mixed = [&](std::uint8_t t, std::uint8_t b) {
        return static_cast<std::uint8_t>(std::lround(t * top.a + b * (1.0 - top.a)));
    };
    cplot::Color out(mixed(top.r, below.r), mixed(top.g, below.g), mixed(top.b, below.b));
    return out;
}

} // namespace probe
