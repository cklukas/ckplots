// ckplots cplot — bounded, deterministic placement of labels around fixed points
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "label_layout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <tuple>
#include <ckplots/math.hpp>

namespace cplot::detail {
namespace {

double overlap(const RectF& a, const RectF& b) {
    return std::max(0.0, std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x)) *
           std::max(0.0, std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y));
}

struct Candidate {
    Point position;
    RectF bounds;
};

struct Segment {
    Point a;
    Point b;
};

double dist_sq(Point p, Point q) {
    const double dx = p.x - q.x;
    const double dy = p.y - q.y;
    return dx * dx + dy * dy;
}

double point_to_segment_dist_sq(Point p, Point a, Point b) {
    const double vx = b.x - a.x;
    const double vy = b.y - a.y;
    const double len2 = vx * vx + vy * vy;
    if (len2 <= 1e-12) return dist_sq(p, a);
    const double t = std::clamp(((p.x - a.x) * vx + (p.y - a.y) * vy) / len2, 0.0, 1.0);
    return dist_sq(p, {a.x + t * vx, a.y + t * vy});
}

double cross2d(Point a, Point b, Point c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool on_segment_bbox(Point p, Point a, Point b) {
    constexpr double kEps = 1e-9;
    return p.x >= std::min(a.x, b.x) - kEps && p.x <= std::max(a.x, b.x) + kEps &&
           p.y >= std::min(a.y, b.y) - kEps && p.y <= std::max(a.y, b.y) + kEps;
}

bool segments_intersect(Point a, Point b, Point c, Point d) {
    constexpr double kEps = 1e-9;
    const double d1 = cross2d(c, d, a);
    const double d2 = cross2d(c, d, b);
    const double d3 = cross2d(a, b, c);
    const double d4 = cross2d(a, b, d);
    if (((d1 > kEps && d2 < -kEps) || (d1 < -kEps && d2 > kEps)) &&
        ((d3 > kEps && d4 < -kEps) || (d3 < -kEps && d4 > kEps)))
        return true;
    if (std::abs(d1) <= kEps && on_segment_bbox(a, c, d)) return true;
    if (std::abs(d2) <= kEps && on_segment_bbox(b, c, d)) return true;
    if (std::abs(d3) <= kEps && on_segment_bbox(c, a, b)) return true;
    if (std::abs(d4) <= kEps && on_segment_bbox(d, a, b)) return true;
    return false;
}

double segment_distance_sq(Point a, Point b, Point c, Point d) {
    if (segments_intersect(a, b, c, d)) return 0.0;
    return std::min({point_to_segment_dist_sq(a, c, d), point_to_segment_dist_sq(b, c, d),
                     point_to_segment_dist_sq(c, a, b), point_to_segment_dist_sq(d, a, b)});
}

RectF inflate_rect(const RectF& r, double pad) {
    return {r.x - pad, r.y - pad, r.w + 2.0 * pad, r.h + 2.0 * pad};
}

bool point_in_rect(Point p, const RectF& r) {
    return p.x >= r.x && p.x <= r.x + r.w && p.y >= r.y && p.y <= r.y + r.h;
}

bool segment_intersects_rect(Point a, Point b, const RectF& r) {
    if (point_in_rect(a, r) || point_in_rect(b, r)) return true;
    const Point tl{r.x, r.y};
    const Point tr{r.x + r.w, r.y};
    const Point br{r.x + r.w, r.y + r.h};
    const Point bl{r.x, r.y + r.h};
    return segments_intersect(a, b, tl, tr) || segments_intersect(a, b, tr, br) ||
           segments_intersect(a, b, br, bl) || segments_intersect(a, b, bl, tl);
}

Point closest_point_on_rect(Point p, const RectF& r) {
    return {std::clamp(p.x, r.x, r.x + r.w), std::clamp(p.y, r.y, r.y + r.h)};
}

std::optional<Segment> make_leader_segment(Point anchor, double clearance, const RectF& tight_box,
                                           double min_gap) {
    const Point target = closest_point_on_rect(anchor, tight_box);
    const double dx = target.x - anchor.x;
    const double dy = target.y - anchor.y;
    const double dist = ckplots::math::hypot(dx, dy);
    const double start_offset = clearance + 1.5;
    const double end_gap = 1.5;
    if (dist <= clearance + min_gap || dist <= start_offset + end_gap + 1.5) return std::nullopt;
    const double ux = dx / dist;
    const double uy = dy / dist;
    return Segment{{anchor.x + ux * start_offset, anchor.y + uy * start_offset},
                   {target.x - ux * end_gap, target.y - uy * end_gap}};
}

bool box_or_link_hits_stroke(Point anchor, double clearance, const RectF& box,
                             const std::vector<std::pair<Point, Point>>& stroke_segments) {
    const Point target = closest_point_on_rect(anchor, box);
    const double dx = target.x - anchor.x;
    const double dy = target.y - anchor.y;
    const double dist = ckplots::math::hypot(dx, dy);
    const Point link_start =
        dist > clearance + 0.5
            ? Point{anchor.x + (dx / dist) * (clearance + 0.5),
                    anchor.y + (dy / dist) * (clearance + 0.5)}
            : anchor;
    const double incident_r2 = (clearance + 1.5) * (clearance + 1.5);
    for (const auto& d : stroke_segments) {
        // Never place a label box on top of any data line.
        if (segment_intersects_rect(d.first, d.second, box)) return true;
        // Never allow a non-incident data line to separate a dot from its label.
        if (point_to_segment_dist_sq(anchor, d.first, d.second) <= incident_r2) continue;
        if (segments_intersect(link_start, target, d.first, d.second)) return true;
    }
    return false;
}

} // namespace

LabelPlacement point_label(TextItem text, Point anchor, double radius,
                           RectF viewport, const TextMeasurer& measurer) {
    LabelPlacement label{std::move(text), viewport, {}};
    // Padding tolerates small font-metric differences; gap preserves the dot.
    const RectF relative = text_bounds(label.text, measurer, 2.0);
    const std::array<Point, 8> directions{{{1, 0}, {-1, 0}, {0, -1}, {0, 1},
                                         {1, -1}, {-1, -1}, {1, 1}, {-1, 1}}};
    for (const Point d : directions) {
        const double clearance = radius + 4.0;
        const double x = anchor.x + d.x * (clearance + relative.w / 2.0) - relative.w / 2.0;
        const double y = anchor.y + d.y * (clearance + relative.h / 2.0) - relative.h / 2.0;
        label.positions.push_back({label.text.pos.x + x - relative.x,
                                   label.text.pos.y + y - relative.y});
    }
    return label;
}

void place_labels(std::vector<LabelPlacement>& labels,
                  const std::vector<LabelObstacle>& obstacles,
                  const TextMeasurer& measurer) {
    // Measure once, then only rectangle arithmetic. No chart-wide font shrinking.
    std::vector<std::vector<Candidate>> candidates(labels.size());
    std::vector<std::size_t> chosen(labels.size(), 0);
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const auto& label = labels[i];
        const RectF relative = text_bounds(label.text, measurer, 2.0);
        const auto append = [&](Point p) {
            candidates[i].push_back({p, {relative.x + p.x - label.text.pos.x,
                                         relative.y + p.y - label.text.pos.y,
                                         relative.w, relative.h}});
        };
        for (Point p : label.positions) append(p);
        if (candidates[i].empty()) append(label.text.pos);
    }

    // Lexicographic cost: prefer fitting text on the canvas, then minimizing
    // covered markers, other covered area, then the direction preference. Pair costs are
    // symmetric, so each accepted move lowers the global objective.
    using Cost = std::tuple<double, double, double, std::size_t>;
    std::size_t remaining = 4000000;
    bool exhausted = false;
    const auto cost = [&](std::size_t i, std::size_t j) {
        const RectF& box = candidates[i][j].bounds;
        const double clipped = std::max(0.0, box.w * box.h - overlap(box, labels[i].viewport));
        const double outside = clipped < 1e-7 ? 0.0 : clipped;
        double covered = 0.0, markers = 0.0;
        for (const LabelObstacle& obstacle : obstacles) {
            if (remaining == 0) { exhausted = true; break; }
            --remaining;
            const double area = obstacle.weight * overlap(box, obstacle.bounds);
            if (obstacle.marker) markers += area;
            else covered += area;
        }
        for (std::size_t k = 0; k < labels.size() && !exhausted; ++k) {
            if (i == k) continue;
            if (remaining == 0) { exhausted = true; break; }
            --remaining;
            covered += overlap(box, candidates[k][chosen[k]].bounds);
        }
        return Cost{outside, markers, covered, j};
    };
    for (int pass = 0; pass < 12 && !exhausted; ++pass) {
        bool moved = false;
        for (std::size_t i = 0; i < labels.size() && !exhausted; ++i) {
            std::size_t best = chosen[i];
            Cost best_cost = cost(i, best);
            for (std::size_t j = 0; j < candidates[i].size() && !exhausted; ++j) {
                if (j == chosen[i]) continue;
                const Cost next = cost(i, j);
                if (!exhausted && next < best_cost) {
                    best_cost = next;
                    best = j;
                }
            }
            if (best != chosen[i]) { chosen[i] = best; moved = true; }
        }
        if (!moved) break;
    }
    for (std::size_t i = 0; i < labels.size(); ++i)
        labels[i].text.pos = candidates[i][chosen[i]].position;
}

PlacedPointLabels place_point_labels(const std::vector<PointLabelRequest>& requests,
                                     const std::vector<RectF>& markers,
                                     const std::vector<RectF>& strokes,
                                     const std::vector<std::pair<Point, Point>>& stroke_segments,
                                     RectF plot,
                                     const Font& font, Color color,
                                     const PointLabelLayout& options,
                                     Color default_leader_color,
                                     const TextMeasurer& measurer) {
    if (requests.empty()) return {};
    std::vector<LabelPlacement> labels;
    labels.reserve(requests.size());
    for (const PointLabelRequest& request : requests) {
        const Font req_font = request.bold ? font.with_weight(FontWeight::Bold) : font;
        TextItem text{request.anchor, request.text, req_font, color, HAlign::Left, VAlign::Middle};
        labels.push_back(point_label(std::move(text), request.anchor, request.clearance, plot,
                                     measurer));
    }
    std::vector<LabelObstacle> obstacles;
    obstacles.reserve(markers.size() + strokes.size());
    for (const RectF& marker : markers) obstacles.push_back({marker, 1.0, true});
    for (const RectF& stroke : strokes) obstacles.push_back({stroke, 1.0, false});
    place_labels(labels, obstacles, measurer);

    // The box a label covers at each of its positions, the position
    // place_labels chose first and the others in their preference order.
    const auto box_at = [&](const LabelPlacement& label, const RectF& relative, Point p) {
        return RectF{relative.x + p.x - label.text.pos.x, relative.y + p.y - label.text.pos.y,
                     relative.w, relative.h};
    };
    const auto inside = [&](const RectF& box) {
        constexpr double kSlack = 1e-7;
        return box.x >= plot.x - kSlack && box.y >= plot.y - kSlack &&
               box.x + box.w <= plot.x + plot.w + kSlack &&
               box.y + box.h <= plot.y + plot.h + kSlack;
    };
    const auto overlaps = [](const RectF& a, const RectF& b) {
        return overlap(a, b) > 1e-7;
    };

    std::vector<std::size_t> order;
    order.reserve(labels.size());
    for (std::size_t i = 0; i < requests.size(); ++i)
        if (requests[i].required) order.push_back(i);
    for (std::size_t i = 0; i < requests.size(); ++i)
        if (!requests[i].required) order.push_back(i);

    std::vector<RectF> relatives;
    std::vector<RectF> tight_relatives;
    relatives.reserve(labels.size());
    tight_relatives.reserve(labels.size());
    for (const LabelPlacement& label : labels) {
        relatives.push_back(text_bounds(label.text, measurer, 2.0));
        tight_relatives.push_back(text_bounds(label.text, measurer, 0.0));
    }

    std::vector<RectF> kept_boxes;
    std::vector<std::size_t> kept;
    std::vector<Point> kept_positions;
    std::vector<std::optional<Segment>> kept_leaders;
    std::vector<std::size_t> unplaced;
    std::size_t remaining = 4000000;

    const auto leader_clear = [&](const Segment& seg, const PointLabelRequest& req) {
        const double own_incident_r2 = (req.clearance + 2.0) * (req.clearance + 2.0);
        if (std::any_of(kept_leaders.begin(), kept_leaders.end(),
                        [&](const std::optional<Segment>& l) {
                            constexpr double kLeaderClearanceSq = 2.0 * 2.0;
                            return l && segment_distance_sq(seg.a, seg.b, l->a, l->b) <
                                            kLeaderClearanceSq;
                        }))
            return false;
        if (std::any_of(kept_boxes.begin(), kept_boxes.end(), [&](const RectF& k) {
                return segment_intersects_rect(seg.a, seg.b, inflate_rect(k, 1.5));
            }))
            return false;
        if (std::any_of(markers.begin(), markers.end(), [&](const RectF& m) {
                if (point_in_rect(req.anchor, inflate_rect(m, 1.0))) return false;
                return segment_intersects_rect(seg.a, seg.b, inflate_rect(m, 1.0));
            }))
            return false;
        if (std::any_of(stroke_segments.begin(), stroke_segments.end(),
                        [&](const std::pair<Point, Point>& d) {
                            if (point_to_segment_dist_sq(req.anchor, d.first, d.second) <=
                                own_incident_r2)
                                return false;
                            return segments_intersect(seg.a, seg.b, d.first, d.second);
                        }))
            return false;
        return true;
    };

    // Phase 1: keep every label that fits cleanly in one of its eight adjacent
    // (Ring 0) positions without touching any marker, kept label, kept leader,
    // or data line (and without a data line separating the dot from its label).
    // Diagonal or above/below Ring-0 placements whose visual gap is large also
    // get a short non-crossing connector line when leader_lines is enabled.
    for (const std::size_t i : order) {
        const PointLabelRequest& req = requests[i];
        const LabelPlacement& label = labels[i];
        const RectF& relative = relatives[i];
        const RectF& tight_rel = tight_relatives[i];
        std::vector<Point> tries{label.text.pos};
        for (const Point p : label.positions)
            if (p.x != label.text.pos.x || p.y != label.text.pos.y) tries.push_back(p);
        // Prefer tight left/right (connector-free) Ring-0 slots before
        // diagonal/vertical slots when both are clear of kept obstacles.
        std::optional<Point> best_p;
        std::optional<RectF> best_box;
        std::optional<Segment> best_leader;
        bool placed = false;
        for (const Point p : tries) {
            const RectF box = box_at(label, relative, p);
            if (!inside(box)) continue;
            const std::size_t cost =
                markers.size() + kept_boxes.size() + kept_leaders.size() + stroke_segments.size();
            if (cost > remaining) {
                remaining = 0;
                break;
            }
            remaining -= cost;
            const RectF tight_box = box_at(label, tight_rel, p);
            const RectF box_pad = inflate_rect(box, 1.5);
            const bool clear =
                std::none_of(markers.begin(), markers.end(),
                             [&](const RectF& m) { return overlaps(box, m); }) &&
                std::none_of(kept_boxes.begin(), kept_boxes.end(),
                             [&](const RectF& k) { return overlaps(box, k); }) &&
                std::none_of(kept_leaders.begin(), kept_leaders.end(),
                             [&](const std::optional<Segment>& l) {
                                 return l && segment_intersects_rect(l->a, l->b, box_pad);
                             }) &&
                !box_or_link_hits_stroke(req.anchor, req.clearance, inflate_rect(tight_box, 0.8),
                                         stroke_segments);
            if (!clear) continue;

            std::optional<Segment> short_leader;
            if (options.leader_lines) {
                const Point target = closest_point_on_rect(req.anchor, tight_box);
                const double dx = std::abs(target.x - req.anchor.x);
                const double dy = std::abs(target.y - req.anchor.y);
                const bool needs_connector =
                    (dy > 1e-3 && dx > 1e-3) || (dx < 1e-3 && dy >= req.clearance + 1.5);
                if (needs_connector) {
                    short_leader = make_leader_segment(req.anchor, req.clearance, tight_box, 1.5);
                    if (short_leader && !leader_clear(*short_leader, req)) continue;
                }
            }

            if (!short_leader) {
                best_p = p;
                best_box = box;
                best_leader = std::nullopt;
                break;
            }
            if (!best_p) {
                best_p = p;
                best_box = box;
                best_leader = short_leader;
            }
        }
        if (best_p) {
            kept_boxes.push_back(*best_box);
            kept.push_back(i);
            kept_positions.push_back(*best_p);
            kept_leaders.push_back(best_leader);
            placed = true;
        }
        if (!placed) unplaced.push_back(i);
    }

    // Phase 2: for labels that had no clean adjacent slot, search concentric
    // outer rings and connect to the dot with a non-crossing leader line.
    const bool try_leaders = options.leader_lines && options.max_distance > 0.0;
    std::vector<double> rings;
    if (try_leaders) {
        constexpr std::array<double, 7> kSteps{4.0, 10.0, 18.0, 30.0, 44.0, 60.0, 76.0};
        for (double d : kSteps)
            if (d <= options.max_distance + 1e-6) rings.push_back(d);
        if (rings.empty() || rings.back() < options.max_distance - 4.0)
            rings.push_back(options.max_distance);
    }
    static const std::array<Point, 24> kDirections{{
        {1, 0}, {-1, 0}, {0, -1}, {0, 1},
        {1, -1}, {-1, -1}, {1, 1}, {-1, 1},
        {2, -1}, {-2, -1}, {1, -2}, {-1, -2},
        {2, 1}, {-2, 1}, {1, 2}, {-1, 2},
        {3, -1}, {-3, -1}, {1, -3}, {-1, -3},
        {3, 1}, {-3, 1}, {1, 3}, {-1, 3},
    }};

    for (const std::size_t i : unplaced) {
        const PointLabelRequest& req = requests[i];
        const LabelPlacement& label = labels[i];
        const RectF& relative = relatives[i];
        const RectF& tight_rel = tight_relatives[i];
        bool placed = false;

        // Before jumping to outer rings, try a slightly tighter cardinal/diagonal
        // nudge (including left/right-shifted above/below positions) for dots
        // wedged in a narrow gap between a data line and a neighbour.
        if (!placed && remaining > 0) {
            const double tight_clear = req.clearance + 1.5;
            const double shift = std::min(tight_rel.w * 0.35, 36.0);
            struct Nudge {
                double dx;
                double dy;
                double x_shift;
            };
            const std::array<Nudge, 12> kNudges{{
                {0, -1, 0.0},   {0, -1, -shift}, {0, -1, shift},
                {0, 1, 0.0},    {0, 1, -shift},  {0, 1, shift},
                {1, 0, 0.0},    {-1, 0, 0.0},    {1, -1, 0.0},
                {-1, -1, 0.0},  {1, 1, 0.0},     {-1, 1, 0.0},
            }};
            for (const Nudge n : kNudges) {
                const double x = req.anchor.x + n.dx * (tight_clear + tight_rel.w / 2.0) -
                                 tight_rel.w / 2.0 + n.x_shift;
                const double y = req.anchor.y + n.dy * (tight_clear + tight_rel.h / 2.0) -
                                 tight_rel.h / 2.0;
                const Point pos{label.text.pos.x + x - tight_rel.x,
                                label.text.pos.y + y - tight_rel.y};
                const RectF box = box_at(label, relative, pos);
                if (!inside(box)) continue;
                const RectF tight_box = box_at(label, tight_rel, pos);
                const RectF box_pad = inflate_rect(box, 1.5);
                const bool clear =
                    std::none_of(markers.begin(), markers.end(),
                                 [&](const RectF& m) { return overlaps(tight_box, m); }) &&
                    std::none_of(kept_boxes.begin(), kept_boxes.end(),
                                 [&](const RectF& k) { return overlaps(box, k); }) &&
                    std::none_of(kept_leaders.begin(), kept_leaders.end(),
                                 [&](const std::optional<Segment>& l) {
                                     return l && segment_intersects_rect(l->a, l->b, box_pad);
                                 }) &&
                    !box_or_link_hits_stroke(req.anchor, req.clearance,
                                             inflate_rect(tight_box, 0.8), stroke_segments);
                if (!clear) continue;
                kept_boxes.push_back(box);
                kept.push_back(i);
                kept_positions.push_back(pos);
                kept_leaders.push_back(std::nullopt);
                placed = true;
                break;
            }
        }

        if (!placed && try_leaders && remaining > 0) {
            for (const double ring_d : rings) {
                bool found_on_ring = false;
                double best_stroke = std::numeric_limits<double>::infinity();
                double best_len = std::numeric_limits<double>::infinity();
                Point best_pos{};
                RectF best_box{};
                Segment best_leader{};

                for (const Point dir_raw : kDirections) {
                    const double dlen = ckplots::math::hypot(dir_raw.x, dir_raw.y);
                    const double ux = dir_raw.x / dlen;
                    const double uy = dir_raw.y / dlen;
                    const double tip_x = req.anchor.x + ux * (req.clearance + ring_d);
                    const double tip_y = req.anchor.y + uy * (req.clearance + ring_d);
                    const double raw_bx = ux > 0.25    ? tip_x
                                          : ux < -0.25 ? tip_x - relative.w
                                                       : tip_x - relative.w / 2.0;
                    const double raw_by = uy > 0.5    ? tip_y
                                          : uy < -0.5 ? tip_y - relative.h
                                                      : tip_y - relative.h / 2.0;
                    const double raw_cx = raw_bx + relative.w / 2.0;
                    const double raw_cy = raw_by + relative.h / 2.0;
                    const double min_cx = plot.x + relative.w / 2.0 + 1.0;
                    const double max_cx = plot.x + plot.w - relative.w / 2.0 - 1.0;
                    const double min_cy = plot.y + relative.h / 2.0 + 1.0;
                    const double max_cy = plot.y + plot.h - relative.h / 2.0 - 1.0;
                    if (min_cx > max_cx || min_cy > max_cy) continue;

                    // Test the natural ray position first, then a plot-clamped
                    // shift (helps dots close to the right/top plot border).
                    std::array<Point, 2> centers{{{raw_cx, raw_cy},
                                                  {std::clamp(raw_cx, min_cx, max_cx),
                                                   std::clamp(raw_cy, min_cy, max_cy)}}};
                    const std::size_t n_centers =
                        (std::abs(centers[0].x - centers[1].x) < 0.5 &&
                         std::abs(centers[0].y - centers[1].y) < 0.5)
                            ? 1
                            : 2;

                    for (std::size_t ci = 0; ci < n_centers; ++ci) {
                        const double bx = centers[ci].x - relative.w / 2.0;
                        const double by = centers[ci].y - relative.h / 2.0;
                        const Point pos{label.text.pos.x + bx - relative.x,
                                        label.text.pos.y + by - relative.y};
                        const RectF box = box_at(label, relative, pos);
                        if (!inside(box)) continue;

                        const RectF tight_box = box_at(label, tight_rel, pos);
                        const std::optional<Segment> seg =
                            make_leader_segment(req.anchor, req.clearance, tight_box, 1.5);
                        if (!seg) continue;
                        const double seg_len =
                            ckplots::math::hypot(seg->b.x - seg->a.x, seg->b.y - seg->a.y);
                        if (seg_len > options.max_distance + 12.0) continue;

                        const std::size_t work =
                            markers.size() * 2 + kept_boxes.size() * 2 + kept_leaders.size() * 2 +
                            stroke_segments.size() * 2;
                        if (work > remaining) {
                            remaining = 0;
                            break;
                        }
                        remaining -= work;

                        // 1. Label box must clear all markers, kept labels, kept leaders,
                        //    and data lines (and no data line may separate dot and label).
                        if (std::any_of(markers.begin(), markers.end(),
                                        [&](const RectF& m) { return overlaps(box, m); }))
                            continue;
                        if (std::any_of(kept_boxes.begin(), kept_boxes.end(),
                                        [&](const RectF& k) { return overlaps(box, k); }))
                            continue;
                        const RectF box_pad = inflate_rect(box, 1.5);
                        if (std::any_of(kept_leaders.begin(), kept_leaders.end(),
                                        [&](const std::optional<Segment>& l) {
                                            return l && segment_intersects_rect(l->a, l->b, box_pad);
                                        }))
                            continue;
                        if (box_or_link_hits_stroke(req.anchor, req.clearance,
                                                    inflate_rect(tight_box, 0.8), stroke_segments))
                            continue;

                        // 2. Leader line must never cross other leaders, other labels,
                        //    other markers, or non-incident data-line segments.
                        if (!leader_clear(*seg, req)) continue;

                        double stroke_ov = 0.0;
                        for (const RectF& sb : strokes) stroke_ov += overlap(box, sb);
                        if (!found_on_ring ||
                            std::tie(stroke_ov, seg_len) < std::tie(best_stroke, best_len)) {
                            found_on_ring = true;
                            best_stroke = stroke_ov;
                            best_len = seg_len;
                            best_pos = pos;
                            best_box = box;
                            best_leader = *seg;
                        }
                    }
                    if (remaining == 0) break;
                }
                if (found_on_ring) {
                    kept_boxes.push_back(best_box);
                    kept.push_back(i);
                    kept_positions.push_back(best_pos);
                    kept_leaders.push_back(best_leader);
                    placed = true;
                    break;
                }
                if (remaining == 0) break;
            }
        }

        // Required labels always show, falling back to their best Ring-0 slot.
        if (!placed && req.required) {
            kept_boxes.push_back(box_at(label, relative, label.text.pos));
            kept.push_back(i);
            kept_positions.push_back(label.text.pos);
            kept_leaders.push_back(std::nullopt);
        }
    }

    // Drawn in request order, so the scene does not depend on the order in
    // which labels were considered.
    std::vector<std::size_t> by_request(kept.size());
    for (std::size_t k = 0; k < kept.size(); ++k) by_request[k] = k;
    std::sort(by_request.begin(), by_request.end(),
              [&](std::size_t a, std::size_t b) { return kept[a] < kept[b]; });

    ShapeStyle leader_style;
    leader_style.stroke = options.leader_color.value_or(default_leader_color);
    leader_style.stroke_width = options.leader_width > 0.0 ? options.leader_width : 0.8;
    leader_style.dash = options.leader_dash;
    leader_style.cap = LineCap::Round;

    PlacedPointLabels out;
    out.labels.reserve(kept.size());
    for (const std::size_t k : by_request) {
        if (kept_leaders[k])
            out.leaders.push_back(LineItem{kept_leaders[k]->a, kept_leaders[k]->b, leader_style});
        TextItem text = labels[kept[k]].text;
        text.pos = kept_positions[k];
        out.labels.push_back(std::move(text));
    }
    return out;
}

} // namespace cplot::detail
