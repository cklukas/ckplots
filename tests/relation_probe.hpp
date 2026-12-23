// ckplots tests — what a class or ER diagram says about its relations
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A relation says what stands at which of its ends, and a drawing that shows
// the right mark at the wrong end is as wrong as one without it. relation(…)
// follows the line of one relation in a finished drawing and names, for each
// end, the box it touches and the mark that is drawn there, recognised by its
// geometry alone.
#pragma once

#include <cworks/microtest.hpp>

#include <cmath>
#include <string>
#include <string_view>

#include "scene_overlap.hpp"
#include "scene_probe.hpp"

namespace probe {

struct RelationEnd {
    std::string box;  ///< the key of the box or frame whose outline it touches
    /// "", "arrow", "triangle", "diamond", "open diamond" or "ring" of a class
    /// diagram; "||", "|o", "|{" or "o{" of an ER diagram; else what was found.
    std::string mark;
    cplot::Point at;   ///< on the outline
    cplot::Point out;  ///< away from the box along the line, length 1
};

struct Relation {
    bool drawn = false;
    RelationEnd from, to;
    bool dashed = false;
};

inline double distance(cplot::Point a, cplot::Point b) { return std::hypot(a.x - b.x, a.y - b.y); }

/// How far `p` is from the outline of `r`.
inline double from_outline(const cplot::RectF& r, cplot::Point p) {
    const double dx = std::max({r.x - p.x, p.x - r.x - r.w, 0.0});
    const double dy = std::max({r.y - p.y, p.y - r.y - r.h, 0.0});
    if (dx > 0.0 || dy > 0.0) return std::hypot(dx, dy);
    return std::min({p.x - r.x, r.x + r.w - p.x, p.y - r.y, r.y + r.h - p.y});
}

inline RelationEnd relation_end(const Drawing& d, cplot::Point at, cplot::Point next) {
    RelationEnd end;
    end.at = at;
    const double length = std::max(1e-9, distance(at, next));
    end.out = {(next.x - at.x) / length, (next.y - at.y) / length};
    for (const cdiagram::DrawnRegion& region : d.regions)
        if (region.role != 1 && from_outline(region.bounds, at) < 0.05) end.box = region.key;

    // Everything near the end in its own axes: along the line and beside it.
    const auto own = [&](cplot::Point p) {
        const double dx = p.x - at.x, dy = p.y - at.y;
        return cplot::Point{dx * end.out.x + dy * end.out.y, dy * end.out.x - dx * end.out.y};
    };
    int bars = 0, toes = 0, rings = 0;
    std::string figure;
    for (const Shape& shape : d.shapes) {
        const auto near = [&](double reach) {
            for (const cplot::Point& p : shape.points) {
                const cplot::Point q = own(p);
                if (q.x < -0.05 || q.x > reach || std::abs(q.y) > 7.0) return false;
            }
            return true;
        };
        if (shape.kind == "polygon" && near(17.0) && distance(shape.points[0], at) < 0.05) {
            const bool filled = shape.style.fill.has_value();
            if (shape.points.size() == 3) figure += filled ? "arrow" : "triangle";
            if (shape.points.size() == 4) figure += filled ? "diamond" : "open diamond";
        } else if (shape.kind == "circle") {
            const cplot::Point middle = own({shape.box.x + shape.box.w / 2.0, shape.box.y + shape.box.h / 2.0});
            if (std::abs(middle.y) < 0.05 && middle.x > 0.0 && middle.x < 25.0) ++rings;
            // A lollipop's ring is a box of its own, behind the end.
            if (std::abs(middle.y) < 0.05 && std::abs(middle.x + shape.box.w / 2.0) < 0.05) figure += "ring";
        } else if (shape.kind == "line" && near(18.0)) {
            const cplot::Point a = own(shape.points[0]), b = own(shape.points[1]);
            if (std::abs(a.x - b.x) < 0.05 && std::abs(a.y + b.y) < 0.05) ++bars;
            else if (std::abs(a.y) < 0.05 && std::abs(b.y) > 5.0 && b.x < 0.05) ++toes;
        }
    }
    if (figure.empty() && bars + toes + rings > 0) {
        if (bars == 2 && toes == 0 && rings == 0) figure = "||";
        else if (bars == 1 && toes == 0 && rings == 1) figure = "|o";
        else if (bars == 1 && toes == 2 && rings == 0) figure = "|{";
        else if (bars == 0 && toes == 2 && rings == 1) figure = "o{";
        else
            figure = std::to_string(bars) + " bars, " + std::to_string(toes) + " toes, " +
                     std::to_string(rings) + " rings";
    }
    end.mark = figure;
    return end;
}

/// Relation number `k` of the source, counted from 0.
inline Relation relation(const Drawing& d, std::size_t k) {
    Relation out;
    for (const cdiagram::DrawnRegion& region : d.regions) {
        if (region.role != 1 || region.key != "#" + std::to_string(k) || region.path.size() < 2) continue;
        const std::vector<cplot::Point>& path = region.path;
        out.drawn = true;
        out.from = relation_end(d, path.front(), path[1]);
        out.to = relation_end(d, path.back(), path[path.size() - 2]);
        // A piece of its line: a polyline that begins on the path.
        for (const Shape& shape : d.shapes) {
            if (shape.kind != "polyline") continue;
            for (std::size_t i = 0; i + 1 < path.size(); ++i) {
                const cplot::Point a = path[i], b = path[i + 1], p = shape.points[0];
                if (std::abs(distance(a, p) + distance(p, b) - distance(a, b)) < 1e-6)
                    out.dashed = !shape.style.dash.empty();
            }
        }
    }
    return out;
}

/// "from mark -> to mark" with the names of the boxes, for one comparison.
inline std::string ends(const Relation& r) {
    if (!r.drawn) return "not drawn";
    return r.from.box + " [" + r.from.mark + "] " + (r.dashed ? ".." : "--") + " [" + r.to.mark + "] " +
           r.to.box;
}

/// Is `word` beside the line at `end`: nearer to it than to the other end, and
/// no further from it than a mark and a gap?
inline bool beside(const Word* word, const RelationEnd& end, const RelationEnd& other) {
    if (word == nullptr) return false;
    const cplot::Point middle{word->box.x + word->box.w / 2.0, word->box.y + word->box.h / 2.0};
    return distance(middle, end.at) < distance(middle, other.at) &&
           from_outline(word->box, end.at) < 45.0;
}

inline const cplot::RectF* region(const Drawing& d, std::string_view key, int role = 0) {
    for (const cdiagram::DrawnRegion& r : d.regions)
        if (r.role == role && r.key == key) return &r.bounds;
    return nullptr;
}

inline bool inside(const Word* word, const cplot::RectF* box) {
    return word != nullptr && box != nullptr && word->box.x >= box->x && word->box.y >= box->y &&
           word->box.x + word->box.w <= box->x + box->w && word->box.y + word->box.h <= box->y + box->h;
}

/// `source` with a `direction` statement behind its header line, which is the
/// first one that begins with `header`. It takes the place of the one that
/// stands there already.
inline std::string turned(std::string source, std::string_view header, std::string_view direction) {
    const std::size_t at = source.find('\n', source.find(header)) + 1;
    const std::size_t word = source.find_first_not_of(' ', at);
    const bool stands = word != std::string::npos && source.compare(word, 10, "direction ") == 0;
    const std::size_t end = stands ? source.find('\n', word) + 1 : at;
    return source.replace(at, end - at, "  direction " + std::string(direction) + "\n");
}

} // namespace probe
