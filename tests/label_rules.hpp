// ckplots tests — the rules every name at a mark keeps, checked on a picture
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A name lies inside the picture and on no mark, no other text and no line.
// Without a connector it stands closer to its own mark than to any other, by a
// clear margin; with one, the connector leads from the mark to the name and
// touches nothing on its way. A connector is no longer than it has to be.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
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
            if (gap(d, box) <= 0.0) wrong("'" + one.name + "' covers a mark");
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
            if (own < 6.4) wrong("'" + one.name + "' has a connector too short to be seen");
            if (nearest < 1.9) wrong("'" + one.name + "' is joined, but touches another mark");
        } else if (!on_mark && nearest < own + 2.9) { // on its mark it names that one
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

/// The names with a long connector although a much shorter one would do: a
/// place with a third less way that is well clear of every mark and text and
/// of the other connectors, found by trying them all, in steps of 3 px. For
/// pictures without lines of data; `area` is where names may stand.
inline std::vector<std::string> roundabout(const cplot::Scene& scene,
                                           const std::vector<Named>& named,
                                           const std::vector<Disc>& discs, const RectF& area,
                                           double connector_width = 0.8) {
    std::vector<std::pair<std::string, RectF>> texts;
    std::vector<cplot::LineItem> connectors;
    for (const cplot::PlacedItem& placed : cplot::collect_items(scene.root)) {
        if (const auto* text = std::get_if<cplot::TextItem>(placed.item))
            texts.emplace_back(text->text,
                               cplot::text_bounds(*text, cplot::default_text_measurer()));
        if (const auto* line = std::get_if<cplot::LineItem>(placed.item);
            line != nullptr && line->style.cap == cplot::LineCap::Round &&
            std::abs(line->style.stroke_width - connector_width) < 1e-9)
            connectors.push_back(*line);
    }
    const auto grown = [](const RectF& r, double by) {
        return RectF{r.x - by, r.y - by, r.w + 2.0 * by, r.h + 2.0 * by};
    };
    std::vector<std::string> out;
    for (const Named& one : named) {
        const auto at = std::find_if(texts.begin(), texts.end(),
                                     [&](const auto& t) { return t.first == one.name; });
        if (at == texts.end()) continue;
        const RectF now = at->second;
        const double way = gap(one.mark, now);
        const double enough = way * 0.66 - 4.0;
        if (enough < 9.0) continue;
        const Point c = one.mark.center;
        const double reach = one.mark.radius + enough;
        const auto free = [&](const RectF& box) {
            const double own = gap(one.mark, box);
            if (own < 9.0 || own > enough || box.x < area.x + 2.0 || box.y < area.y + 2.0 ||
                box.x + box.w > area.x + area.w - 2.0 || box.y + box.h > area.y + area.h - 2.0)
                return false;
            const Point end{std::clamp(c.x, box.x, box.x + box.w),
                            std::clamp(c.y, box.y, box.y + box.h)};
            const double length = between(c, end);
            const Point start{c.x + (end.x - c.x) * one.mark.radius / length,
                              c.y + (end.y - c.y) * one.mark.radius / length};
            for (const Disc& d : discs) {
                if (between(d.center, c) <= 0.5 && std::abs(d.radius - one.mark.radius) <= 1.0)
                    continue;
                if (gap(d, box) < 10.0 || to_line(d.center, start, end) < d.radius + 4.0) return false;
            }
            for (const auto& [text, other] : texts)
                if (text != one.name &&
                    (overlap(grown(box, 5.0), other) || passes(start, end, grown(other, 4.0))))
                    return false;
            for (const cplot::LineItem& line : connectors) {
                if (between(line.a, c) <= one.mark.radius + 3.0 && to_box(line.b, now) <= 2.5)
                    continue; // its own
                if (passes(line.a, line.b, grown(box, 4.0)) || to_line(line.a, start, end) < 4.0 ||
                    to_line(line.b, start, end) < 4.0 || to_line(start, line.a, line.b) < 4.0 ||
                    to_line(end, line.a, line.b) < 4.0 || cross(line, {start, end, {}}))
                    return false;
            }
            return true;
        };
        double best = way;
        for (double x = c.x - reach - now.w; x <= c.x + reach; x += 3.0)
            for (double y = c.y - reach - now.h; y <= c.y + reach; y += 3.0)
                if (const RectF box{x, y, now.w, now.h}; free(box))
                    best = std::min(best, gap(one.mark, box));
        if (best < way)
            out.push_back("'" + one.name + "' is " + std::to_string(way) + " away, where " +
                          std::to_string(best) + " would do");
    }
    return out;
}

} // namespace label_rules
