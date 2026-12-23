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
//   * no arrowhead is hidden under a node;
//   * a connection can be followed from end to end: at both ends, and so at
//     every mark drawn there, begins a piece of line long enough to see, and
//     where the line is interrupted for a text it goes on beyond the text in
//     the direction it had before;
//   * two connections do not run side by side closer than the eye can keep them
//     apart, except for a short piece;
//   * an arrowhead stands at the end of a line that leads into it, whether or
//     not the diagram reports its connections.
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
#include <map>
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

/// A line by the distance from its start.
class Track {
public:
    explicit Track(const std::vector<cplot::Point>& points) : points_(points), at_{0.0} {
        for (std::size_t i = 0; i + 1 < points_.size(); ++i)
            at_.push_back(at_.back() + distance(points_[i], points_[i + 1]));
    }
    static double distance(cplot::Point p, cplot::Point q) {
        return std::sqrt((q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y));
    }
    double length() const { return at_.back(); }
    cplot::Point at(double s) const {
        std::size_t i = 0;
        while (i + 2 < points_.size() && at_[i + 1] < s) ++i;
        const double step = at_[i + 1] - at_[i];
        const double t = step > 0.0 ? std::clamp((s - at_[i]) / step, 0.0, 1.0) : 0.0;
        return {points_[i].x + (points_[i + 1].x - points_[i].x) * t,
                points_[i].y + (points_[i + 1].y - points_[i].y) * t};
    }
    /// How far `p` is from the line.
    struct Foot {
        double away = 1e300;
        double s = 0.0;  ///< the nearest place on the line
    };
    Foot foot(cplot::Point p) const {
        Foot best;
        for (std::size_t i = 0; i + 1 < points_.size(); ++i) {
            const double dx = points_[i + 1].x - points_[i].x, dy = points_[i + 1].y - points_[i].y;
            const double square = dx * dx + dy * dy;
            const double t =
                square > 0.0 ? std::clamp(((p.x - points_[i].x) * dx + (p.y - points_[i].y) * dy) / square, 0.0, 1.0)
                             : 0.0;
            const double away = distance(p, {points_[i].x + dx * t, points_[i].y + dy * t});
            if (away < best.away) best = {away, at_[i] + (at_[i + 1] - at_[i]) * t};
        }
        return best;
    }

private:
    std::vector<cplot::Point> points_;
    std::vector<double> at_;
};

/// A visible piece of a line, from and to a distance from its start.
struct Piece {
    double from = 0.0;
    double to = 0.0;
};

/// The parts of `track` that are drawn: the strokes that lie on it.
inline std::vector<Piece> visible_pieces(const Track& track, const std::vector<Stroke>& strokes) {
    constexpr double kOn = 0.75;    // a stroke lies on the line
    constexpr double kJoin = 1.0;   // two strokes touch
    std::vector<Piece> pieces;
    for (const Stroke& stroke : strokes) {
        Piece piece{1e300, -1e300};
        bool on = true;
        const auto look = [&](cplot::Point p) {
            const Track::Foot foot = track.foot(p);
            on = on && foot.away <= kOn;
            piece = {std::min(piece.from, foot.s), std::max(piece.to, foot.s)};
        };
        for (std::size_t i = 0; i < stroke.points.size() && on; ++i) {
            look(stroke.points[i]);
            if (i > 0) look({(stroke.points[i - 1].x + stroke.points[i].x) / 2.0,
                             (stroke.points[i - 1].y + stroke.points[i].y) / 2.0});
        }
        if (on) pieces.push_back(piece);
    }
    std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.from < b.from; });
    std::vector<Piece> joined;
    for (const Piece& piece : pieces) {
        if (!joined.empty() && piece.from <= joined.back().to + kJoin)
            joined.back().to = std::max(joined.back().to, piece.to);
        else
            joined.push_back(piece);
    }
    return joined;
}

/// The angle between two directions, in degrees from 0 to 180.
inline double turn(cplot::Point u, cplot::Point v) {
    const double cross = u.x * v.y - u.y * v.x, dot = u.x * v.x + u.y * v.y;
    return std::abs(std::atan2(cross, dot)) * 180.0 / 3.14159265358979323846;
}

inline cplot::Point from_to(cplot::Point p, cplot::Point q) { return {q.x - p.x, q.y - p.y}; }

/// How much of a line has to be seen beyond a mark: 12 px, but for the one that
/// the mark covers.
constexpr double kLeast = 11.0;

/// What keeps a reader from following a connection from end to end.
inline std::vector<std::string> broken_line(const Track& track, const std::vector<Stroke>& strokes) {
    constexpr double kLongestMark = 24.0; // the line proper begins behind it
    constexpr double kStraight = 12.0;    // degrees a line may seem to turn under a text
    std::vector<std::string> problems;
    const auto say = [&](const char* format, double a, double b) {
        char text[160];
        std::snprintf(text, sizeof text, format, a, b);
        problems.emplace_back(text);
    };
    const std::vector<Piece> pieces = visible_pieces(track, strokes);
    if (pieces.empty()) return {"is not drawn"};
    const Piece first = pieces.front(), last = pieces.back();
    if (first.from > kLongestMark) say("begins with %.0f px that are not drawn", first.from, 0.0);
    if (track.length() - last.to > kLongestMark)
        say("ends with %.0f px that are not drawn", track.length() - last.to, 0.0);
    // A line in one piece may be as short as the gap it bridges.
    if (pieces.size() > 1 && first.to - first.from < kLeast)
        say("shows only %.1f px of line at its start", first.to - first.from, 0.0);
    if (pieces.size() > 1 && last.to - last.from < kLeast)
        say("shows only %.1f px of line at its end", last.to - last.from, 0.0);
    for (std::size_t i = 0; i + 1 < pieces.size(); ++i) {
        const double a = pieces[i].to, b = pieces[i + 1].from;
        const cplot::Point across = from_to(track.at(a), track.at(b));
        const double before = turn(from_to(track.at(std::max(a - 3.0, pieces[i].from)), track.at(a)), across);
        const double after = turn(across, from_to(track.at(b), track.at(std::min(b + 3.0, pieces[i + 1].to))));
        if (before > kStraight || after > kStraight)
            say("goes on out of line behind a text, %.0f and %.0f degrees off", before, after);
    }
    return problems;
}

/// Connections that run so close to each other that they look like one line.
/// `dots` are nodes too small for the lines to stand apart at their side, such
/// as a junction or the start of a state diagram: there they meet, and may
/// before it. Lines that all leave it, or all arrive, are one stream until each
/// has turned off.
inline std::vector<std::string> merged_lines(const std::vector<cdiagram::DrawnRegion>& paths,
                                             const std::vector<cplot::RectF>& dots) {
    constexpr double kApart = 5.5;     // closer than this they merge
    constexpr double kShort = 24.0;    // which they may do for so long
    constexpr double kParallel = 8.0;  // degrees between two that run side by side
    constexpr double kStep = 2.0;
    constexpr double kMeeting = 45.0;  // of a line before a dot
    constexpr double kStream = 130.0;  // and with others that go the same way
    const auto dot_at = [&](cplot::Point p) {
        for (std::size_t i = 0; i < dots.size(); ++i)
            if (holds(grown(dots[i], 2.0), p)) return static_cast<int>(i);
        return -1;
    };
    struct Sample {
        std::size_t path;
        double s;
        cplot::Point at, along;
        int dot;       ///< from which it comes or to which it goes, or -1
        double to_dot;  ///< how far along the line that is
        bool leaves;
    };
    std::map<std::pair<long, long>, std::vector<Sample>> grid;
    std::vector<std::vector<Sample>> samples(paths.size());
    const auto cell = [&](cplot::Point p) {
        return std::pair{static_cast<long>(std::floor(p.x / kApart)), static_cast<long>(std::floor(p.y / kApart))};
    };
    for (std::size_t k = 0; k < paths.size(); ++k) {
        if (paths[k].path.size() < 2) continue;
        const Track track(paths[k].path);
        const int first = dot_at(paths[k].path.front()), last = dot_at(paths[k].path.back());
        for (double s = kStep / 2.0; s < track.length(); s += kStep) {
            const double rest = track.length() - s;
            const bool leaves = first >= 0 && (last < 0 || s < rest);
            samples[k].push_back({k, s, track.at(s), from_to(track.at(s - 1.0), track.at(s + 1.0)),
                                  leaves ? first : last, leaves ? s : rest, leaves});
            grid[cell(samples[k].back().at)].push_back(samples[k].back());
        }
    }
    std::vector<std::string> problems;
    for (std::size_t k = 0; k < paths.size(); ++k) {
        struct Run {
            double from = 0.0, to = -1e300, longest = 0.0;
            cplot::Point where;
        };
        std::map<std::size_t, Run> beside;
        for (const Sample& here : samples[k]) {
            const auto [x, y] = cell(here.at);
            for (long i = x - 1; i <= x + 1; ++i)
                for (long j = y - 1; j <= y + 1; ++j) {
                    const auto found = grid.find({i, j});
                    if (found == grid.end()) continue;
                    for (const Sample& other : found->second) {
                        if (other.path <= k || Track::distance(here.at, other.at) >= kApart) continue;
                        if (here.dot >= 0 && here.dot == other.dot &&
                            std::max(here.to_dot, other.to_dot) < (here.leaves == other.leaves ? kStream : kMeeting))
                            continue;
                        const double angle = turn(here.along, other.along);
                        if (std::min(angle, 180.0 - angle) > kParallel) continue;
                        Run& run = beside[other.path];
                        if (here.s > run.to + kStep * 1.5) run.from = here.s;
                        run.to = here.s;
                        if (run.to - run.from > run.longest) {
                            run.longest = run.to - run.from;
                            run.where = here.at;
                        }
                    }
                }
        }
        for (const auto& [other, run] : beside)
            if (run.longest > kShort) {
                char text[96];
                std::snprintf(text, sizeof text, " over %.0f px, up to %.0f %.0f", run.longest, run.where.x,
                              run.where.y);
                problems.push_back("connections " + paths[k].key + " and " + paths[other].key +
                                   " run on top of each other" + text);
            }
    }
    return problems;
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
    std::vector<std::vector<cplot::Point>> triangles;  // of the heads
    std::vector<cdiagram::DrawnRegion> paths;
    constexpr double kMark = 6.0, kDot = 10.0;  // the radius of a circle at the end of a line, and of a dot
    std::vector<cplot::RectF> dots;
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
        } else if (const auto* circle = std::get_if<cplot::CircleItem>(&*placed.item)) {
            // The start and the end of a state diagram: no object reports them.
            const double r = circle->radius;
            if (r > kMark && r < kDot)
                dots.push_back(ctm.apply_bounds({circle->center.x - r, circle->center.y - r, 2.0 * r, 2.0 * r}));
        } else if (const auto* poly = std::get_if<cplot::PolygonItem>(&*placed.item)) {
            // Canvas::arrow_head: a small filled triangle.
            if (poly->points.size() != 3 || !poly->style.fill) continue;
            double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
            for (const cplot::Point p : moved(poly->points)) {
                x0 = std::min(x0, p.x); y0 = std::min(y0, p.y);
                x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
            }
            if (x1 - x0 < 20.0 && y1 - y0 < 20.0) {
                heads.push_back({"arrowhead", {x0, y0, x1 - x0, y1 - y0}, order});
                triangles.push_back(moved(poly->points));
            }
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
    for (const cdiagram::DrawnRegion& path : paths)
        for (const std::string& what : broken_line(Track(path.path), strokes))
            problems.push_back("connection " + path.key + " " + what);
    // A circle inside a node, such as the head of a person, is no dot.
    std::erase_if(dots, [&](const cplot::RectF& dot) {
        return std::any_of(nodes.begin(), nodes.end(), [&](const Named& node) { return holds(node.box, dot, 0.5); });
    });
    for (const Named& node : nodes)
        if (std::max(node.box.w, node.box.h) < 2.0 * kDot) dots.push_back(node.box);
    for (std::string& what : merged_lines(paths, dots)) problems.push_back(std::move(what));
    for (std::size_t h = 0; h < heads.size(); ++h) {
        // The tip is the corner between the two long sides.
        const std::vector<cplot::Point>& t = triangles[h];
        std::size_t tip = 0;
        double shortest = 1e300;
        for (std::size_t i = 0; i < 3; ++i)
            if (const double side = Track::distance(t[(i + 1) % 3], t[(i + 2) % 3]); side < shortest) {
                shortest = side;
                tip = i;
            }
        const cplot::Point base{(t[(tip + 1) % 3].x + t[(tip + 2) % 3].x) / 2.0,
                                (t[(tip + 1) % 3].y + t[(tip + 2) % 3].y) / 2.0};
        const Track axis({base, t[tip]});
        bool led = false;
        for (const Stroke& stroke : strokes) {
            const std::vector<cplot::Point>& p = stroke.points;
            if (p.size() < 2 || Track(p).length() < kLeast) continue;
            for (const bool front : {true, false}) {
                const cplot::Point end = front ? p.front() : p.back(), before = front ? p[1] : p[p.size() - 2];
                led = led || (axis.foot(end).away <= 2.0 && turn(from_to(before, end), from_to(base, t[tip])) <= 20.0);
            }
        }
        if (!led) problems.push_back(heads[h].name + at(heads[h].box) + " stands at no line");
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
