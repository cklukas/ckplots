// ckplots cplot — bounded, deterministic placement of labels around fixed points
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "label_layout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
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

/// How a label at `box` stands to the data lines around its point.
struct StrokeContact {
    bool covered = false;      ///< the text would lie on a line
    std::size_t crossings = 0; ///< lines between the point and its label
};

StrokeContact stroke_contact(Point anchor, double clearance, const RectF& box,
                             const std::vector<StrokeSegment>& segments) {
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
    StrokeContact contact;
    for (const StrokeSegment& d : segments) {
        if (segment_intersects_rect(d.a, d.b, inflate_rect(box, d.half_width))) {
            contact.covered = true;
            return contact;
        }
        // A line through the point itself does not separate it from its label.
        if (point_to_segment_dist_sq(anchor, d.a, d.b) <= incident_r2) continue;
        if (segments_intersect(link_start, target, d.a, d.b)) ++contact.crossings;
    }
    return contact;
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

namespace {

/// One place a label could stand: its text anchor, the padded box it covers,
/// the connector back to its dot (when it needs one) and how much the place
/// is worth avoiding (0 = right beside the dot).
struct Slot {
    Point pos;
    RectF box;  ///< the text with the room it keeps from other labels
    std::optional<Segment> leader;
    double cost = 0.0;
};

/// Places the point labels of one panel together.
///
/// Every label has a list of slots that are free of everything that cannot
/// move (plot edge, markers, data lines), cheapest first. Labels take their
/// cheapest free slot in turn; one that finds none makes its neighbours move
/// over (a short chain of moves), and last, labels change place wherever that
/// shortens connectors. A label once placed is moved but never given up, so
/// each step only adds labels or lowers the total cost, which makes the
/// result deterministic and the search finite. `work_` bounds it besides.
class PointLabelSolver {
public:
    PointLabelSolver(const std::vector<PointLabelRequest>& requests,
                     const std::vector<RectF>& markers,
                     const std::vector<StrokeSegment>& stroke_segments, RectF plot,
                     const PointLabelLayout& options, const std::vector<LabelPlacement>& labels,
                     const TextMeasurer& measurer)
        : requests_(requests), markers_(distinct(markers)), segments_(stroke_segments), plot_(plot),
          options_(options), labels_(labels), slots_(requests.size()), surroundings_(requests.size()),
          chosen_(requests.size()) {
        padded_.reserve(labels.size());
        tight_.reserve(labels.size());
        for (const LabelPlacement& label : labels) {
            padded_.push_back(text_bounds(label.text, measurer, 2.0));
            tight_.push_back(text_bounds(label.text, measurer, 0.0));
        }
        if (options.leader_lines && options.max_distance > 0.0)
            for (double d = 4.0, step = 6.0;; d += step, step += 2.0) {
                rings_.push_back(std::min(d, options.max_distance));
                if (d >= options.max_distance) break;
            }
    }

    /// Place these labels as well as the ones placed before. Those that find
    /// no slot even when their neighbours move are returned.
    std::vector<std::size_t> place(const std::vector<std::size_t>& order) {
        work_ = kWork;
        std::vector<std::size_t> waiting;
        for (const std::size_t i : order)
            if (!take_free_slot(i)) waiting.push_back(i);
        // Everyone looks nearby before anyone looks far away or moves others.
        const auto search = [&](std::size_t rings, int depth) {
            std::vector<std::size_t> still;
            for (const std::size_t i : waiting) {
                add_outer_slots(i, rings);
                std::vector<std::size_t> locked;
                if (!make_room(i, depth, locked)) still.push_back(i);
            }
            waiting = std::move(still);
        };
        search(kNearRings, 0);
        for (int depth = 0; depth <= kMaxChain && !waiting.empty() && work_ > 0; ++depth)
            search(rings_.size(), depth);
        if (!waiting.empty() && work_ > 0) {
            for (const std::size_t i : waiting) allow_crossings(i);
            for (int depth = 0; depth < kMaxChain && !waiting.empty() && work_ > 0; ++depth)
                search(rings_.size(), depth);
        }
        return waiting;
    }

    /// Put a label at a fixed place whatever it covers; others avoid it.
    void pin(std::size_t i, Point pos) {
        slots_[i].list.assign(1, Slot{pos, spaced(i, pos), std::nullopt, 0.0});
        slots_[i].order.assign(1, 0);
        slots_[i].adjacent = true;
        slots_[i].rings = rings_.size();
        choose(i, 0);
    }

    /// Move labels to cheaper slots, alone or with neighbours that make room,
    /// as long as the total cost falls.
    void improve() {
        work_ = kWork;
        for (int pass = 0; pass < kMaxPasses && work_ > 0; ++pass) {
            bool moved = false;
            // By index: `placed_` changes order as labels move.
            for (std::size_t i = 0; i < chosen_.size() && work_ > 0; ++i)
                if (chosen_[i] && improve_one(i)) moved = true;
            if (!moved) break;
        }
    }

    const Slot* slot(std::size_t i) const {
        return chosen_[i] ? &slots_[i].list[*chosen_[i]] : nullptr;
    }

private:
    static constexpr int kMaxChain = 3;         // longest chain of labels moving over
    static constexpr int kMaxPasses = 16;       // rounds of improvement
    static constexpr std::size_t kMaxMoves = 3; // labels one slot may push away
    static constexpr std::size_t kNearRings = 3;
    static constexpr double kCrossingCost = 40.0; // per data line a connector crosses
    // Comparisons for each placing step and for improving: a fraction of a second.
    static constexpr std::size_t kWork = 10000000;

    struct SlotList {
        std::vector<Slot> list;          // in the order they were found, never moved
        std::vector<std::size_t> order;  // indices into `list`, cheapest first
        std::vector<Slot> crossing;      // kept back: the connector crosses a data line
        bool adjacent = false;  // the slots beside the dot are in `list`
        std::size_t rings = 0;  // so many of `rings_` are in `list`
    };
    struct Surroundings { // what can touch a label or its connector, wherever it goes
        std::vector<RectF> markers;
        std::vector<StrokeSegment> segments;
        bool ready = false;
    };

    /// Points on one spot have one marker as far as labels are concerned.
    static std::vector<RectF> distinct(std::vector<RectF> markers) {
        const auto key = [](const RectF& m) { return std::tie(m.x, m.y, m.w, m.h); };
        std::sort(markers.begin(), markers.end(),
                  [&](const RectF& a, const RectF& b) { return key(a) < key(b); });
        markers.erase(std::unique(markers.begin(), markers.end(),
                                  [&](const RectF& a, const RectF& b) { return key(a) == key(b); }),
                      markers.end());
        return markers;
    }

    void spend(std::size_t n) { work_ = n < work_ ? work_ - n : 0; }

    /// The room a label keeps from others: 4 px between two on one line, and
    /// 1 px between lines, whose text bounds already include the leading.
    RectF spaced(std::size_t i, Point pos) const {
        const RectF t = box_at(i, tight_[i], pos);
        return {t.x - 2.0, t.y - 0.5, t.w + 4.0, t.h + 1.0};
    }

    RectF box_at(std::size_t i, const RectF& relative, Point pos) const {
        const Point origin = labels_[i].text.pos;
        return {relative.x + pos.x - origin.x, relative.y + pos.y - origin.y, relative.w,
                relative.h};
    }

    bool inside(const RectF& box) const {
        constexpr double kSlack = 1e-7;
        return box.x >= plot_.x - kSlack && box.y >= plot_.y - kSlack &&
               box.x + box.w <= plot_.x + plot_.w + kSlack &&
               box.y + box.h <= plot_.y + plot_.h + kSlack;
    }

    const Surroundings& surroundings(std::size_t i) {
        Surroundings& n = surroundings_[i];
        if (n.ready) return n;
        n.ready = true;
        const PointLabelRequest& req = requests_[i];
        const double reach = req.clearance + options_.max_distance + 24.0;
        const RectF area{req.anchor.x - reach - padded_[i].w, req.anchor.y - reach - padded_[i].h,
                         2.0 * (reach + padded_[i].w), 2.0 * (reach + padded_[i].h)};
        spend(markers_.size() + segments_.size());
        for (const RectF& m : markers_)
            if (m.x <= area.x + area.w && m.x + m.w >= area.x && m.y <= area.y + area.h &&
                m.y + m.h >= area.y)
                n.markers.push_back(m);
        for (const auto& s : segments_)
            if (segment_intersects_rect(s.a, s.b, area)) n.segments.push_back(s);
        return n;
    }

    // -- slots --------------------------------------------------------------

    enum class Kind { Adjacent, Nudged, Outer };

    /// Add the slot at `pos` when nothing fixed is in its way.
    void add_slot(std::size_t i, Point pos, Kind kind, double preference) {
        const PointLabelRequest& req = requests_[i];
        const RectF box = box_at(i, padded_[i], pos);
        if (!inside(box)) return;
        const Surroundings& around = surroundings(i);
        const RectF tight = box_at(i, tight_[i], pos);
        // A nudged label stands closer to its dot than the usual gap.
        const RectF& body = kind == Kind::Nudged ? tight : box;
        for (std::size_t k = 0; k < around.markers.size(); ++k)
            if (overlap(body, around.markers[k]) > 1e-7) return spend(k + 1);
        spend(2 * around.markers.size() + around.segments.size());
        const StrokeContact contact =
            stroke_contact(req.anchor, req.clearance, tight, around.segments);
        if (contact.covered || (contact.crossings > 0 && kind != Kind::Outer)) return;

        Slot slot{pos, spaced(i, pos), std::nullopt,
                  preference + kCrossingCost * static_cast<double>(contact.crossings)};
        if (kind != Kind::Nudged && options_.leader_lines) {
            const Point target = closest_point_on_rect(req.anchor, tight);
            const double dx = std::abs(target.x - req.anchor.x);
            const double dy = std::abs(target.y - req.anchor.y);
            if (kind == Kind::Outer || (dy > 1e-3 && dx > 1e-3) ||
                (dx < 1e-3 && dy >= req.clearance + 1.5))
                slot.leader = make_leader_segment(req.anchor, req.clearance, tight, 1.5);
        }
        if (kind == Kind::Outer && !slot.leader) return;
        if (slot.leader) {
            const std::optional<double> crowding = leader_crowding(i, *slot.leader);
            if (!crowding) return;
            const double run = std::abs(slot.leader->b.x - slot.leader->a.x);
            const double rise = std::abs(slot.leader->b.y - slot.leader->a.y);
            const double length = ckplots::math::hypot(run, rise);
            // A short level stroke beside the text reads as a hyphen.
            if (length < 7.0 && run > 2.0 * rise) return;
            // The square keeps one label from paying for all: two medium
            // connectors read better than a short and a very long one.
            slot.cost += *crowding + 0.10 * length + 0.0012 * length * length;
        }
        // Text right beside a foreign dot reads as that dot's name.
        for (const RectF& m : around.markers) {
            if (point_in_rect(req.anchor, inflate_rect(m, 1.0))) continue;
            if (overlap(inflate_rect(tight, 5.0), m) > 1e-7) slot.cost += slot.leader ? 2.5 : 6.0;
        }
        (contact.crossings > 0 ? slots_[i].crossing : slots_[i].list).push_back(std::move(slot));
    }

    /// Let a label use places whose connector crosses data lines.
    void allow_crossings(std::size_t i) {
        SlotList& s = slots_[i];
        s.list.insert(s.list.end(), s.crossing.begin(), s.crossing.end());
        s.crossing.clear();
        sort_slots(i);
    }

    /// How close a connector passes foreign dots (0 = well clear), or nullopt
    /// when it touches one or runs along a data line of its own.
    std::optional<double> leader_crowding(std::size_t i, const Segment& seg) {
        const PointLabelRequest& req = requests_[i];
        const Surroundings& around = surroundings(i);
        spend(around.markers.size() + around.segments.size());
        double crowding = 0.0;
        for (const RectF& m : around.markers) {
            if (point_in_rect(req.anchor, inflate_rect(m, 1.0))) {
                // Its own marker, or one overlapping it: leave that on the
                // side away from the other point, not across its middle.
                const Point middle{m.x + m.w / 2.0, m.y + m.h / 2.0};
                if (dist_sq(middle, req.anchor) > 1.0 &&
                    segment_intersects_rect(seg.a, seg.b, inflate_rect(m, -0.15 * m.w)))
                    return std::nullopt;
                continue;
            }
            if (segment_intersects_rect(seg.a, seg.b, inflate_rect(m, 0.5))) return std::nullopt;
            if (segment_intersects_rect(seg.a, seg.b, inflate_rect(m, 3.0))) crowding += 3.0;
        }
        const double own_r2 = (req.clearance + 2.0) * (req.clearance + 2.0);
        for (const auto& d : around.segments) {
            if (point_to_segment_dist_sq(req.anchor, d.a, d.b) <= own_r2 &&
                point_to_segment_dist_sq(seg.b, d.a, d.b) < 9.0)
                return std::nullopt;
        }
        return crowding;
    }

    void sort_slots(std::size_t i) {
        SlotList& s = slots_[i];
        for (std::size_t k = s.order.size(); k < s.list.size(); ++k) s.order.push_back(k);
        std::sort(s.order.begin(), s.order.end(), [&](std::size_t a, std::size_t b) {
            return s.list[a].cost != s.list[b].cost ? s.list[a].cost < s.list[b].cost : a < b;
        });
    }

    /// The eight places beside the dot, and closer ones for a narrow gap.
    void add_adjacent_slots(std::size_t i) {
        if (slots_[i].adjacent) return;
        slots_[i].adjacent = true;
        // Right, left, above, below, then the diagonals (see point_label).
        static constexpr std::array<double, 8> kPreference{0.0, 0.5, 2.5, 2.8, 3.4, 3.6, 3.8, 4.0};
        for (std::size_t k = 0; k < labels_[i].positions.size(); ++k)
            add_slot(i, labels_[i].positions[k], Kind::Adjacent,
                     kPreference[std::min(k, kPreference.size() - 1)]);
        const PointLabelRequest& req = requests_[i];
        const RectF& tight = tight_[i];
        const double gap = req.clearance + 1.5;
        const double shift = std::min(tight.w * 0.35, 36.0);
        // Above or below with the text's end over the dot, not its middle.
        const double end = std::max(shift, tight.w / 2.0 - req.clearance);
        const double rise = tight.h * 0.35;
        struct Nudge {
            double dx, dy;           // side of the dot
            double slide_x, slide_y; // shift along that side
            double cost;
        };
        const std::array<Nudge, 18> nudges{{
            {1, 0, 0, -rise, 1.5}, {1, 0, 0, rise, 1.6}, {-1, 0, 0, -rise, 2.0}, {-1, 0, 0, rise, 2.1},
            {0, -1, 0, 0, 5}, {0, -1, -shift, 0, 5}, {0, -1, shift, 0, 5},
            {0, 1, 0, 0, 5}, {0, 1, -shift, 0, 5}, {0, 1, shift, 0, 5},
            {0, -1, -end, 0, 5}, {0, -1, end, 0, 5}, {0, 1, -end, 0, 5}, {0, 1, end, 0, 5},
            {1, -1, 0, 0, 5}, {-1, -1, 0, 0, 5}, {1, 1, 0, 0, 5}, {-1, 1, 0, 0, 5},
        }};
        for (const Nudge& n : nudges) {
            const double x =
                req.anchor.x + n.dx * (gap + tight.w / 2.0) - tight.w / 2.0 + n.slide_x;
            const double y =
                req.anchor.y + n.dy * (gap + tight.h / 2.0) - tight.h / 2.0 + n.slide_y;
            add_slot(i, pos_for(i, tight, x, y), Kind::Nudged, n.cost);
        }
        sort_slots(i);
    }

    /// Places farther out in 32 directions, joined to the dot by a connector,
    /// on the first `rings` rings.
    void add_outer_slots(std::size_t i, std::size_t rings) {
        add_adjacent_slots(i);
        rings = std::min(rings, rings_.size());
        if (slots_[i].rings >= rings) return;
        // cos and sin of k * 11.25 degrees, first quadrant.
        static constexpr std::array<Point, 8> kQuadrant{{{1.0, 0.0},
                                                         {0.98078528, 0.19509032},
                                                         {0.92387953, 0.38268343},
                                                         {0.83146961, 0.55557023},
                                                         {0.70710678, 0.70710678},
                                                         {0.55557023, 0.83146961},
                                                         {0.38268343, 0.92387953},
                                                         {0.19509032, 0.98078528}}};
        const PointLabelRequest& req = requests_[i];
        const RectF& rel = padded_[i];
        const RectF centers{plot_.x + rel.w / 2.0 + 1.0, plot_.y + rel.h / 2.0 + 1.0,
                            plot_.w - rel.w - 2.0, plot_.h - rel.h - 2.0};
        if (centers.w < 0.0 || centers.h < 0.0) return;
        for (; slots_[i].rings < rings; ++slots_[i].rings) {
            const double distance = rings_[slots_[i].rings];
            for (const Point q : kQuadrant)
                for (const Point u : {q, Point{-q.y, q.x}, Point{-q.x, -q.y}, Point{q.y, -q.x}}) {
                    if (work_ == 0) return sort_slots(i);
                    const Point tip{req.anchor.x + u.x * (req.clearance + distance),
                                    req.anchor.y + u.y * (req.clearance + distance)};
                    // The label continues in the connector's direction.
                    const double cx = std::abs(u.x) > 0.25
                                          ? tip.x + (u.x > 0.0 ? rel.w : -rel.w) / 2.0
                                          : tip.x;
                    const double cy = std::abs(u.y) > 0.5
                                          ? tip.y + (u.y > 0.0 ? rel.h : -rel.h) / 2.0
                                          : tip.y;
                    add_centered(i, cx, cy);
                    // Beside the plot edge, the same place moved inside.
                    const double ix = std::clamp(cx, centers.x, centers.x + centers.w);
                    const double iy = std::clamp(cy, centers.y, centers.y + centers.h);
                    if (std::abs(ix - cx) >= 0.5 || std::abs(iy - cy) >= 0.5)
                        add_centered(i, ix, iy);
                }
        }
        sort_slots(i);
    }

    void add_centered(std::size_t i, double cx, double cy) {
        const RectF& rel = padded_[i];
        add_slot(i, pos_for(i, rel, cx - rel.w / 2.0, cy - rel.h / 2.0), Kind::Outer, 4.0);
    }

    /// The text anchor that puts the box `relative` at (x, y).
    Point pos_for(std::size_t i, const RectF& relative, double x, double y) const {
        const Point origin = labels_[i].text.pos;
        return {origin.x + x - relative.x, origin.y + y - relative.y};
    }

    // -- the search ---------------------------------------------------------

    static bool conflict(const Slot& a, const Slot& b) {
        if (overlap(a.box, b.box) > 1e-7) return true;
        if (a.leader && segment_intersects_rect(a.leader->a, a.leader->b, inflate_rect(b.box, 1.5)))
            return true;
        if (b.leader && segment_intersects_rect(b.leader->a, b.leader->b, inflate_rect(a.box, 1.5)))
            return true;
        constexpr double kGapSq = 2.0 * 2.0;
        return a.leader && b.leader &&
               segment_distance_sq(a.leader->a, a.leader->b, b.leader->a, b.leader->b) < kGapSq;
    }

    void choose(std::size_t i, std::size_t slot_index) {
        if (!chosen_[i]) placed_.push_back(i);
        chosen_[i] = slot_index;
    }
    void remove(std::size_t i) {
        if (!chosen_[i]) return;
        chosen_[i].reset();
        placed_.erase(std::find(placed_.begin(), placed_.end(), i));
    }

    /// The placed labels in the way of this slot, or nullopt when there are
    /// more than `limit`.
    std::optional<std::vector<std::size_t>> in_the_way(std::size_t i, const Slot& slot,
                                                       std::size_t limit) {
        std::vector<std::size_t> out;
        for (std::size_t n = 0; n < placed_.size(); ++n) {
            const std::size_t k = placed_[n];
            if (k == i || !conflict(slot, slots_[k].list[*chosen_[k]])) continue;
            if (out.size() == limit) {
                spend(n + 1);
                return std::nullopt;
            }
            out.push_back(k);
        }
        spend(placed_.size() + 1);
        return out;
    }

    bool take_free_slot(std::size_t i) {
        add_adjacent_slots(i);
        const std::vector<Slot>& list = slots_[i].list;
        for (const std::size_t s : slots_[i].order) {
            if (work_ == 0) break;
            if (in_the_way(i, list[s], 0)) {
                choose(i, s);
                return true;
            }
        }
        return false;
    }

    /// Place label i, moving up to kMaxMoves neighbours per slot out of its
    /// way, each of which may push others in a chain of `depth`. Labels in
    /// `locked` belong to the chain and stay. Restores everything on failure.
    bool make_room(std::size_t i, int depth, std::vector<std::size_t>& locked) {
        if (take_free_slot(i)) return true;
        if (depth == 0) return false;
        for (const std::size_t s : slots_[i].order) {
            if (work_ == 0) break;
            const auto others = in_the_way(i, slots_[i].list[s], kMaxMoves);
            if (!others || std::any_of(others->begin(), others->end(), [&](std::size_t k) {
                    return std::find(locked.begin(), locked.end(), k) != locked.end();
                }))
                continue;
            const std::vector<std::optional<std::size_t>> before = chosen_;
            const std::vector<std::size_t> placed_before = placed_;
            const std::size_t locked_before = locked.size();
            for (const std::size_t k : *others) remove(k);
            choose(i, s);
            locked.push_back(i);
            bool ok = true;
            for (const std::size_t k : *others) {
                add_outer_slots(k, rings_.size());
                if (!make_room(k, depth - 1, locked)) {
                    ok = false;
                    break;
                }
                locked.push_back(k);
            }
            if (ok) return true;
            chosen_ = before;
            placed_ = placed_before;
            locked.resize(locked_before);
        }
        return false;
    }

    double cost_of(std::size_t i) const { return slots_[i].list[*chosen_[i]].cost; }
    double total_cost() const {
        double sum = 0.0;
        for (const std::size_t k : placed_) sum += cost_of(k);
        return sum;
    }

    /// Move label i to a cheaper slot. Labels in the way take the cheapest
    /// free slot left, or push others over in turn; the move stands when all
    /// labels keep a place and their total cost falls.
    bool improve_one(std::size_t i) {
        const double cost_now = cost_of(i);
        const double total_now = total_cost();
        const std::vector<std::optional<std::size_t>> before = chosen_;
        const std::vector<std::size_t> placed_before = placed_;
        for (const std::size_t s : slots_[i].order) {
            if (cost_now - slots_[i].list[s].cost <= 1e-6 || work_ == 0) break;
            const auto others = in_the_way(i, slots_[i].list[s], kMaxMoves);
            if (!others) continue;
            for (const std::size_t k : *others) remove(k);
            choose(i, s);
            std::vector<std::size_t> locked{i};
            bool ok = true;
            for (const std::size_t k : *others) {
                add_outer_slots(k, rings_.size());
                ok = make_room(k, 1, locked);
                if (!ok) break;
                locked.push_back(k);
            }
            if (ok && total_cost() < total_now - 1e-6) return true;
            chosen_ = before;
            placed_ = placed_before;
        }
        return false;
    }

    const std::vector<PointLabelRequest>& requests_;
    const std::vector<RectF> markers_; // without repeats
    const std::vector<StrokeSegment>& segments_;
    const RectF plot_;
    const PointLabelLayout& options_;
    const std::vector<LabelPlacement>& labels_;
    std::vector<RectF> padded_, tight_;
    std::vector<double> rings_; // distances from the dot, nearest first
    std::vector<SlotList> slots_;
    std::vector<Surroundings> surroundings_;
    std::vector<std::optional<std::size_t>> chosen_;
    std::vector<std::size_t> placed_;
    std::size_t work_ = 0; // rectangle comparisons left to this step
};

} // namespace

PlacedPointLabels place_point_labels(const std::vector<PointLabelRequest>& requests,
                                     const std::vector<RectF>& markers,
                                     const std::vector<RectF>& strokes,
                                     const std::vector<StrokeSegment>& stroke_segments,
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
    PointLabelSolver solver(requests, markers, stroke_segments, plot, options, labels, measurer);

    // Required labels first, so that optional ones settle around them.
    std::vector<std::size_t> required, optional;
    for (std::size_t i = 0; i < requests.size(); ++i)
        (requests[i].required ? required : optional).push_back(i);
    const std::vector<std::size_t> homeless = solver.place(required);
    if (!homeless.empty()) {
        // They show regardless, at the position beside the dot that covers least.
        std::vector<LabelObstacle> obstacles;
        obstacles.reserve(markers.size() + strokes.size());
        for (const RectF& marker : markers) obstacles.push_back({marker, 1.0, true});
        for (const RectF& stroke : strokes) obstacles.push_back({stroke, 1.0, false});
        std::vector<LabelPlacement> best = labels;
        place_labels(best, obstacles, measurer);
        for (const std::size_t i : homeless) solver.pin(i, best[i].text.pos);
    }
    solver.place(optional);
    solver.improve();

    ShapeStyle leader_style;
    leader_style.stroke = options.leader_color.value_or(default_leader_color);
    leader_style.stroke_width = options.leader_width > 0.0 ? options.leader_width : 0.8;
    leader_style.dash = options.leader_dash;
    leader_style.cap = LineCap::Round;

    // Drawn in request order, so the scene does not depend on the search.
    PlacedPointLabels out;
    for (std::size_t i = 0; i < requests.size(); ++i) {
        const Slot* slot = solver.slot(i);
        if (slot == nullptr) continue;
        if (slot->leader) out.leaders.push_back(LineItem{slot->leader->a, slot->leader->b, leader_style});
        TextItem text = labels[i].text;
        text.pos = slot->pos;
        out.labels.push_back(std::move(text));
    }
    return out;
}

} // namespace cplot::detail
