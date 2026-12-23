// ckplots tests — the rules every name at a mark keeps, checked on a picture
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A name lies inside the picture and on no mark, no other text and no line.
// Without a connector it stands closer to its own mark than to any other, by a
// clear margin; with one, the connector leads from the mark to the name and
// touches nothing on its way, and the name keeps off all other marks.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include <cplot/scene.hpp>
#include <cplot/text.hpp>

namespace label_rules {

using cplot::Point;
using cplot::RectF;

struct Disc {
    Point center;
    double radius;
};

/// A mark and the name it was given.
struct Named {
    std::string name;
    Disc mark;
};

inline double between(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }

inline double to_box(Point p, const RectF& r) {
    return between(p, {std::clamp(p.x, r.x, r.x + r.w), std::clamp(p.y, r.y, r.y + r.h)});
}

inline double gap(const Disc& d, const RectF& r) {
    return std::max(0.0, to_box(d.center, r) - d.radius);
}

inline double to_line(Point p, Point a, Point b) {
    const double vx = b.x - a.x, vy = b.y - a.y, length2 = vx * vx + vy * vy;
    const double t =
        length2 > 0.0 ? std::clamp(((p.x - a.x) * vx + (p.y - a.y) * vy) / length2, 0.0, 1.0) : 0.0;
    return between(p, {a.x + t * vx, a.y + t * vy});
}

inline bool overlap(const RectF& a, const RectF& b) {
    return std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x) > 1e-6 &&
           std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y) > 1e-6;
}

/// Whether the line from a to b passes through the box: by cutting the line
/// at each of its sides in turn.
inline bool passes(Point a, Point b, const RectF& r) {
    double from = 0.0, to = 1.0;
    const auto cut = [&](double start, double step, double lo, double hi) {
        if (std::abs(step) < 1e-12) return start >= lo && start <= hi;
        const double s = (lo - start) / step, t = (hi - start) / step;
        from = std::max(from, std::min(s, t));
        to = std::min(to, std::max(s, t));
        return from <= to;
    };
    return cut(a.x, b.x - a.x, r.x, r.x + r.w) && cut(a.y, b.y - a.y, r.y, r.y + r.h);
}

inline bool cross(const cplot::LineItem& p, const cplot::LineItem& q) {
    const auto side = [](Point a, Point b, Point c) {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    };
    return side(p.a, p.b, q.a) * side(p.a, p.b, q.b) < 0.0 &&
           side(q.a, q.b, p.a) * side(q.a, q.b, p.b) < 0.0;
}

struct Report {
    std::vector<std::string> broken; ///< what is wrong, in words
    std::size_t drawn = 0;           ///< names in the picture
    std::size_t joined = 0;          ///< of them, joined to their mark by a connector
};

/// Look at every name of `named`. Connectors are the straight lines with round
/// ends of the width `connector_width`; `discs` are all marks of the picture,
/// named or not. Names must differ. One that is not drawn has to be listed in
/// Scene::unplaced_labels.
inline Report check(const cplot::Scene& scene, const std::vector<Named>& named,
                    const std::vector<Disc>& discs, double connector_width = 0.8) {
    Report out;
    struct Text {
        std::string text;
        RectF box;
    };
    std::vector<Text> texts;
    std::vector<cplot::LineItem> connectors;
    for (const cplot::PlacedItem& placed : cplot::collect_items(scene.root)) {
        if (const auto* text = std::get_if<cplot::TextItem>(placed.item))
            texts.push_back({text->text, cplot::text_bounds(*text, cplot::default_text_measurer())});
        if (const auto* line = std::get_if<cplot::LineItem>(placed.item);
            line != nullptr && line->style.cap == cplot::LineCap::Round &&
            std::abs(line->style.stroke_width - connector_width) < 1e-9)
            connectors.push_back(*line);
    }
    const auto wrong = [&](const std::string& what) { out.broken.push_back(what); };
    std::vector<bool> used(connectors.size(), false);
    for (const Named& one : named) {
        const auto at = std::find_if(texts.begin(), texts.end(),
                                     [&](const Text& t) { return t.text == one.name; });
        const bool listed = std::find(scene.unplaced_labels.begin(), scene.unplaced_labels.end(),
                                      one.name) != scene.unplaced_labels.end();
        if (at == texts.end()) {
            if (!listed) wrong("'" + one.name + "' is lost without a word");
            continue;
        }
        if (listed) wrong("'" + one.name + "' is drawn and said to be missing");
        ++out.drawn;
        const RectF& box = at->box;
        if (box.x < 0.0 || box.y < 0.0 || box.x + box.w > scene.width ||
            box.y + box.h > scene.height)
            wrong("'" + one.name + "' leaves the picture");
        for (const Text& other : texts)
            if (&other != &*at && overlap(other.box, box))
                wrong("'" + one.name + "' lies on '" + other.text + "'");

        const double own = gap(one.mark, box);
        const bool on_mark = to_box(one.mark.center, box) == 0.0;
        double nearest = 1e300;
        for (const Disc& d : discs) {
            const bool same = between(d.center, one.mark.center) <= 0.5 &&
                              std::abs(d.radius - one.mark.radius) <= 1.0;
            if (same) continue;
            nearest = std::min(nearest, gap(d, box));
            if (!on_mark && gap(d, box) <= 0.0) wrong("'" + one.name + "' covers a mark");
        }
        if (!on_mark && own <= 0.0) wrong("'" + one.name + "' covers its own mark");

        std::optional<std::size_t> joined;
        for (std::size_t i = 0; i < connectors.size(); ++i)
            if (!used[i] &&
                std::abs(between(connectors[i].a, one.mark.center) - one.mark.radius) <= 3.0 &&
                to_box(connectors[i].b, box) <= 2.5)
                joined = i;
        if (joined) {
            used[*joined] = true;
            ++out.joined;
            if (nearest < 3.9) wrong("'" + one.name + "' is joined, but stands at another mark");
        } else if (nearest < own + 2.9) {
            wrong("'" + one.name + "' is " + std::to_string(own) +
                  " from its mark and " + std::to_string(nearest) + " from another");
        } else if (own > 8.5) {
            wrong("'" + one.name + "' is " + std::to_string(own) + " from its mark, with no line");
        }
    }
    for (std::size_t i = 0; i < connectors.size(); ++i) {
        const cplot::LineItem& line = connectors[i];
        if (!used[i]) wrong("a connector leads from no mark to its name");
        for (const Text& text : texts)
            if (passes(line.a, line.b, text.box)) wrong("a connector crosses '" + text.text + "'");
        for (std::size_t j = 0; j < i; ++j)
            if (cross(line, connectors[j])) wrong("two connectors cross");
        for (const Disc& d : discs) // one it starts in is its own, or overlaps it
            if (between(line.a, d.center) > d.radius + 3.0 && to_line(d.center, line.a, line.b) < d.radius)
                wrong("a connector crosses a mark");
    }
    return out;
}

} // namespace label_rules
