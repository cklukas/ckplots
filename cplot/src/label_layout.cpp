// ckplots cplot — bounded, deterministic placement of labels around fixed points
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "label_layout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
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

double distance(Point p, Point q) { return ckplots::math::hypot(p.x - q.x, p.y - q.y); }

Point middle(const RectF& r) { return {r.x + r.w / 2.0, r.y + r.h / 2.0}; }

/// How far apart a disc and a box are; 0 when they touch.
double disc_gap(Point center, double radius, const RectF& box) {
    return std::max(0.0, distance(center, closest_point_on_rect(center, box)) - radius);
}

/// How far apart a mark and a box are; 0 when they touch.
double mark_gap(const MarkBounds& mark, const RectF& box) {
    const RectF& m = mark.box;
    if (mark.round) return disc_gap(middle(m), m.w / 2.0, box);
    return ckplots::math::hypot(
        std::max({0.0, box.x - (m.x + m.w), m.x - (box.x + box.w)}),
        std::max({0.0, box.y - (m.y + m.h), m.y - (box.y + box.h)}));
}

/// How far apart a mark and a straight line are; 0 when they touch.
double mark_gap(const MarkBounds& mark, const Segment& line) {
    const RectF& m = mark.box;
    if (mark.round)
        return std::max(0.0, std::sqrt(point_to_segment_dist_sq(middle(m), line.a, line.b)) -
                                 m.w / 2.0);
    if (segment_intersects_rect(line.a, line.b, m)) return 0.0;
    const std::array<Point, 5> corner{{{m.x, m.y}, {m.x + m.w, m.y}, {m.x + m.w, m.y + m.h},
                                       {m.x, m.y + m.h}, {m.x, m.y}}};
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t k = 1; k < corner.size(); ++k)
        nearest = std::min(nearest, segment_distance_sq(line.a, line.b, corner[k - 1], corner[k]));
    return std::sqrt(nearest);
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
    bool on_divider = false;   ///< it would lie on one that only divides the plot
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
        if (segment_intersects_rect(d.a, d.b,
                                    inflate_rect(box, d.half_width + (d.divider ? 1.5 : 0.0)))) {
            if (!d.divider) {
                contact.covered = true;
                return contact;
            }
            contact.on_divider = true;
            continue;
        }
        // A line through the point itself does not separate it from its label.
        if (point_to_segment_dist_sq(anchor, d.a, d.b) <= incident_r2) continue;
        if (segments_intersect(link_start, target, d.a, d.b)) ++contact.crossings;
    }
    return contact;
}

} // namespace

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

/// A text this close to its mark is read as the mark's name. Farther out it
/// needs a connector.
constexpr double kBeside = 8.0;
/// So much closer to its own mark than to any other does a text without a
/// connector stand.
constexpr double kClearly = 3.0;
/// The least room between a text and its mark.
constexpr double kOffOwn = 1.0;
/// The least room between a text and a mark it does not name, and the room
/// from which on that mark no longer matters. A text with a connector keeps
/// farther off: next to a mark it would be read as that one's name in spite of
/// the connector.
constexpr double kOffMarks = 2.0;
constexpr double kOffMarksJoined = 4.0;
constexpr double kWellClear = 10.0;

/// One place a label could stand: its text anchor, the padded box it covers,
/// the connector back to its mark (when it needs one) and how much the place
/// is worth avoiding (0 = right beside the mark).
struct Slot {
    Point pos;
    RectF box;  ///< the text with the room it keeps from other labels
    std::optional<Segment> leader;
    double cost = 0.0;
    bool on_mark = false;
    RectF extent{}; ///< around the box and the connector, with their margins
};

/// The marks by where they are, so that a question about one place does not
/// look at all of them.
class MarkGrid {
public:
    MarkGrid(std::vector<MarkBounds> marks, const RectF& plot)
        : marks_(std::move(marks)), plot_(plot), columns_(cells_along(plot.w)),
          rows_(cells_along(plot.h)), cells_(columns_ * rows_), seen_(marks_.size(), 0) {
        for (std::size_t i = 0; i < marks_.size(); ++i) {
            const Span span = cells_of(marks_[i].box);
            if (span.count() > kManyCells) {
                large_.push_back(i);
                continue;
            }
            for (std::size_t row = span.row; row <= span.last_row; ++row)
                for (std::size_t column = span.column; column <= span.last_column; ++column)
                    cells_[row * columns_ + column].push_back(i);
        }
    }

    /// Call `visit` once for each mark in the cells around `area`, until it
    /// returns false. Returns how many were looked at.
    template <class Visit>
    std::size_t each_near(const RectF& area, Visit visit) const {
        ++query_;
        std::size_t looked = 1;
        const auto all = [&](const std::vector<std::size_t>& list) {
            for (const std::size_t i : list) {
                ++looked;
                if (seen_[i] == query_) continue;
                seen_[i] = query_;
                if (!visit(marks_[i])) return false;
            }
            return true;
        };
        if (!all(large_)) return looked;
        const Span span = cells_of(area);
        for (std::size_t row = span.row; row <= span.last_row; ++row)
            for (std::size_t column = span.column; column <= span.last_column; ++column, ++looked)
                if (!all(cells_[row * columns_ + column])) return looked;
        return looked;
    }

private:
    static constexpr double kCell = 24.0;          // px, in plots of the usual size
    static constexpr double kMostCells = 64.0;     // along one side
    static constexpr std::size_t kManyCells = 256; // a mark over more is always looked at

    struct Span {
        std::size_t column = 0, last_column = 0, row = 0, last_row = 0;
        std::size_t count() const {
            return (last_column - column + 1) * (last_row - row + 1);
        }
    };

    static std::size_t cells_along(double length) {
        return static_cast<std::size_t>(std::clamp(std::ceil(length / kCell), 1.0, kMostCells));
    }
    /// What lies outside the plot counts to the cells at its edge.
    static std::size_t cell_at(double offset, double length, std::size_t count) {
        const double cell = length > 0.0 ? offset / length * static_cast<double>(count) : 0.0;
        return static_cast<std::size_t>(std::clamp(cell, 0.0, static_cast<double>(count - 1)));
    }
    Span cells_of(const RectF& r) const {
        return {cell_at(r.x - plot_.x, plot_.w, columns_),
                cell_at(r.x + r.w - plot_.x, plot_.w, columns_),
                cell_at(r.y - plot_.y, plot_.h, rows_),
                cell_at(r.y + r.h - plot_.y, plot_.h, rows_)};
    }

    std::vector<MarkBounds> marks_;
    RectF plot_;
    std::size_t columns_, rows_;
    std::vector<std::vector<std::size_t>> cells_;
    std::vector<std::size_t> large_;
    mutable std::vector<std::size_t> seen_; // the last query that met each mark
    mutable std::size_t query_ = 0;
};

/// Places the point labels of one panel together.
///
/// Every label has a list of slots that are free of everything that cannot
/// move (plot edge, marks, lines, other texts) and name its own mark and no
/// other, cheapest first. Labels take their
/// cheapest free slot in turn; one that finds none makes its neighbours move
/// over (a short chain of moves), and last, labels change place wherever that
/// shortens connectors. A label once placed is moved but never given up, so
/// each step only adds labels or lowers the total cost, which makes the
/// result deterministic and the search finite. `work_` bounds it besides.
class PointLabelSolver {
public:
    PointLabelSolver(const std::vector<PointLabelRequest>& requests,
                     const LabelSurroundings& scene, const PointLabelLayout& options,
                     const std::vector<TextItem>& texts, const TextMeasurer& measurer)
        : requests_(requests), marks_(distinct(scene.marks, requests), scene.plot),
          segments_(scene.lines),
          texts_(scene.texts), plot_(scene.plot), options_(options), labels_(texts), slots_(requests.size()), surroundings_(requests.size()), chosen_(requests.size()) {
        padded_.reserve(texts.size());
        tight_.reserve(texts.size());
        for (const TextItem& text : texts) {
            padded_.push_back(text_bounds(text, measurer, 2.0));
            tight_.push_back(text_bounds(text, measurer, 0.0));
        }
        if (options.leader_lines && options.max_distance > 0.0)
            for (double d = 7.0, step = 6.0;; d += step, step += 2.0) {
                rings_.push_back(std::min(d, options.max_distance));
                if (d >= options.max_distance) break;
            }
    }

    /// Place these labels as well as the ones placed before. Those that find
    /// no slot even when their neighbours move are returned; with `anywhere`,
    /// they have looked in the whole plot.
    std::vector<std::size_t> place(const std::vector<std::size_t>& order, bool anywhere) {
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
        if (anywhere && options_.leader_lines && !waiting.empty()) {
            work_ = kWork;
            for (const std::size_t i : waiting) {
                add_slots_everywhere(i);
                allow_crossings(i);
            }
            for (int depth = 0; depth < kMaxChain && !waiting.empty() && work_ > 0; ++depth)
                search(rings_.size(), depth);
        }
        return waiting;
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
    static constexpr double kDividerCost = 30.0;  // for a text on a line that divides the plot
    // Comparisons for each placing step and for improving: a fraction of a second.
    static constexpr std::size_t kWork = 10000000;

    struct SlotList {
        std::vector<Slot> list;          // in the order they were found, never moved
        std::vector<std::size_t> order;  // indices into `list`, cheapest first
        std::vector<Slot> crossing;      // kept back: a line is crossed, or the like
        bool adjacent = false;  // the slots beside the mark are in `list`
        std::size_t rings = 0;  // so many of `rings_` are in `list`
    };
    struct Surroundings { // the lines that can touch a label or its connector
        std::vector<StrokeSegment> segments;
        bool ready = false;
        bool whole_plot = false;
    };

    /// The marks, with one at every labelled point that has none drawn: a name
    /// next to such a point is read as its name too. Points on one spot have
    /// one mark as far as labels are concerned.
    static std::vector<MarkBounds> distinct(std::vector<MarkBounds> marks,
                                            const std::vector<PointLabelRequest>& requests) {
        for (const PointLabelRequest& r : requests)
            if (!r.marked)
                marks.push_back({{r.anchor.x - r.clearance, r.anchor.y - r.clearance,
                                  2.0 * r.clearance, 2.0 * r.clearance}, true});
        const auto key = [](const MarkBounds& m) {
            return std::tie(m.box.x, m.box.y, m.box.w, m.box.h, m.round);
        };
        std::sort(marks.begin(), marks.end(),
                  [&](const MarkBounds& a, const MarkBounds& b) { return key(a) < key(b); });
        marks.erase(std::unique(marks.begin(), marks.end(),
                                [&](const MarkBounds& a, const MarkBounds& b) {
                                    return key(a) == key(b);
                                }),
                    marks.end());
        return marks;
    }

    /// The mark this label names, or one that cannot be told from it.
    static bool own_mark(const PointLabelRequest& req, const MarkBounds& mark) {
        return distance(middle(mark.box), req.anchor) <= 0.5 &&
               std::abs(std::max(mark.box.w, mark.box.h) / 2.0 - req.clearance) <= 1.0;
    }

    void spend(std::size_t n) { work_ = n < work_ ? work_ - n : 0; }

    /// The room a label keeps from others: 4 px between two on one line, and
    /// 1 px between lines, whose text bounds already include the leading.
    RectF spaced(std::size_t i, Point pos) const {
        const RectF t = box_at(i, tight_[i], pos);
        return {t.x - 2.0, t.y - 0.5, t.w + 4.0, t.h + 1.0};
    }

    RectF box_at(std::size_t i, const RectF& relative, Point pos) const {
        const Point origin = labels_[i].pos;
        return {relative.x + pos.x - origin.x, relative.y + pos.y - origin.y, relative.w,
                relative.h};
    }

    bool inside(const RectF& box) const {
        constexpr double kSlack = 1e-7;
        return box.x >= plot_.x - kSlack && box.y >= plot_.y - kSlack &&
               box.x + box.w <= plot_.x + plot_.w + kSlack &&
               box.y + box.h <= plot_.y + plot_.h + kSlack;
    }

    /// The lines around label i: within the reach of its connector, or in the
    /// whole plot.
    const Surroundings& surroundings(std::size_t i, bool whole_plot = false) {
        Surroundings& n = surroundings_[i];
        if (n.ready && (n.whole_plot || !whole_plot)) return n;
        n = {};
        n.ready = true;
        n.whole_plot = whole_plot;
        const PointLabelRequest& req = requests_[i];
        const double reach = req.clearance + options_.max_distance + 24.0;
        const RectF area{req.anchor.x - reach - padded_[i].w, req.anchor.y - reach - padded_[i].h,
                         2.0 * (reach + padded_[i].w), 2.0 * (reach + padded_[i].h)};
        spend(segments_.size());
        for (const StrokeSegment& s : segments_)
            if (whole_plot || segment_intersects_rect(s.a, s.b, area)) n.segments.push_back(s);
        return n;
    }

    // -- slots --------------------------------------------------------------

    /// The room between a text and the nearest mark of another point, or
    /// infinity when all are well clear of it.
    double room_to_marks(std::size_t i, const RectF& text) {
        double nearest = std::numeric_limits<double>::infinity();
        const double reach = std::max(kWellClear, kBeside + 2.0 * kClearly);
        spend(marks_.each_near(inflate_rect(text, reach), [&](const MarkBounds& m) {
            if (!own_mark(requests_[i], m)) nearest = std::min(nearest, mark_gap(m, text));
            return nearest >= kOffMarks;
        }));
        return nearest <= reach ? nearest : std::numeric_limits<double>::infinity();
    }

    bool touches_text(const RectF& box) const {
        return std::any_of(texts_.begin(), texts_.end(),
                           [&](const RectF& t) { return overlap(box, t) > 1e-7; });
    }

    /// Add the slot at `pos` when nothing fixed is in its way and it is clear
    /// which mark the text names: because it stands beside that one and
    /// clearly farther from any other, or because a connector leads to it.
    void add_slot(std::size_t i, Point pos, double preference) {
        const PointLabelRequest& req = requests_[i];
        const RectF tight = box_at(i, tight_[i], pos);
        const double own = disc_gap(req.anchor, req.clearance, tight);
        const bool beside = own <= kBeside;
        const RectF box = beside ? inflate_rect(tight, 1.0) : box_at(i, padded_[i], pos);
        if (own < kOffOwn || !inside(box) || touches_text(box)) return;
        const double others = room_to_marks(i, tight);
        if (others < (beside ? std::max(kOffMarks, own + kClearly) : kOffMarksJoined)) return;

        const std::vector<StrokeSegment>& lines = surroundings(i).segments;
        spend(lines.size());
        const StrokeContact contact = stroke_contact(req.anchor, req.clearance, tight, lines);
        if (contact.covered || (contact.crossings > 0 && beside)) return;
        Slot slot{pos, spaced(i, pos), std::nullopt,
                  preference + kCrossingCost * static_cast<double>(contact.crossings) +
                      (contact.on_divider ? kDividerCost : 0.0)};
        if (!beside) {
            if (!options_.leader_lines) return;
            slot.leader = make_leader_segment(req.anchor, req.clearance, tight, 1.5);
            if (!slot.leader) return;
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
        // Even so, the farther from the marks of others the better.
        if (beside && others < own + 2.0 * kClearly) slot.cost += 2.5;
        if (!beside) slot.cost += 1.5 * std::max(0.0, kWellClear - others);
        slot.extent = inflate_rect(slot.box, 2.0);
        if (slot.leader) slot.extent = around(slot.extent, *slot.leader);
        const bool kept_back = contact.crossings > 0 || contact.on_divider;
        (kept_back ? slots_[i].crossing : slots_[i].list).push_back(std::move(slot));
    }

    /// The smallest box around a box and a line with a margin of 2 px.
    static RectF around(const RectF& box, const Segment& line) {
        const double left = std::min({box.x, line.a.x - 2.0, line.b.x - 2.0});
        const double top = std::min({box.y, line.a.y - 2.0, line.b.y - 2.0});
        const double right = std::max({box.x + box.w, line.a.x + 2.0, line.b.x + 2.0});
        const double bottom = std::max({box.y + box.h, line.a.y + 2.0, line.b.y + 2.0});
        return {left, top, right - left, bottom - top};
    }

    /// The slot on the mark itself, when the text fits and no other mark lies
    /// over the text. It may stand over the edge of the plot, as its mark does.
    void add_slot_on_mark(std::size_t i) {
        const PointLabelRequest& req = requests_[i];
        if (req.on_mark == OnMark::Never) return;
        const RectF& t = tight_[i];
        const double half_line = labels_[i].font.size * 0.36; // of digits and capitals
        const double half_width = t.w / 2.0;
        if (half_width * half_width + half_line * half_line > req.clearance * req.clearance) return;
        const RectF ink{req.anchor.x - half_width, req.anchor.y - half_line, t.w, 2.0 * half_line};
        if (touches_text(ink) || room_to_marks(i, ink) < kClearly) return;
        const std::vector<StrokeSegment>& lines = surroundings(i).segments;
        spend(lines.size());
        const StrokeContact contact = stroke_contact(req.anchor, req.clearance, ink, lines);
        if (contact.covered) return;
        const Point pos = pos_for(i, t, ink.x, req.anchor.y - t.h / 2.0);
        const bool first = req.on_mark == OnMark::First && !contact.on_divider;
        (first ? slots_[i].list : slots_[i].crossing)
            .push_back(Slot{pos, spaced(i, pos), std::nullopt, first ? -10.0 : kDividerCost, true,
                            inflate_rect(spaced(i, pos), 2.0)});
    }

    /// Let a label use places whose connector crosses data lines, or where it
    /// lies on a line that divides the plot.
    void allow_crossings(std::size_t i) {
        SlotList& s = slots_[i];
        s.list.insert(s.list.end(), s.crossing.begin(), s.crossing.end());
        s.crossing.clear();
        sort_slots(i);
    }

    /// How close a connector passes the marks of others (0 = well clear), or
    /// nullopt when it touches one or a text, or runs along a data line of its
    /// own point.
    std::optional<double> leader_crowding(std::size_t i, const Segment& line) {
        const PointLabelRequest& req = requests_[i];
        const std::vector<StrokeSegment>& lines = surroundings(i).segments;
        double crowding = 0.0;
        bool blocked = false;
        const RectF beside = inflate_rect(around({line.a.x, line.a.y, 0.0, 0.0}, line), 1.0);
        spend(lines.size() + marks_.each_near(beside, [&](const MarkBounds& m) {
            if (own_mark(req, m)) return true;
            const double gap = mark_gap(m, line);
            if (gap >= 3.0) return true;
            const double radius = std::max(m.box.w, m.box.h) / 2.0;
            const double apart = distance(middle(m.box), req.anchor);
            // Of two marks that overlap, the connector of one can start on the
            // other. It then leaves on the side away from that, not across its
            // middle. Only a mark that lies wholly inside another has no such
            // side.
            const bool starts_on = apart < radius + req.clearance &&
                                   mark_gap(m, Segment{line.a, line.a}) < 0.5;
            blocked = starts_on ? apart + req.clearance > radius &&
                                      segment_intersects_rect(line.a, line.b,
                                                              inflate_rect(m.box, -0.3 * radius))
                                : gap < 0.5;
            crowding += 3.0;
            return !blocked;
        }));
        if (blocked) return std::nullopt;
        for (const RectF& t : texts_)
            if (segment_intersects_rect(line.a, line.b, inflate_rect(t, 1.5))) return std::nullopt;
        const double own_r2 = (req.clearance + 2.0) * (req.clearance + 2.0);
        for (const StrokeSegment& d : lines) {
            if (point_to_segment_dist_sq(req.anchor, d.a, d.b) <= own_r2 &&
                point_to_segment_dist_sq(line.b, d.a, d.b) < 9.0)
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

    /// The places beside the mark, at the usual distance and closer for a
    /// narrow gap: level with it, above and below it, and at its corners.
    void add_adjacent_slots(std::size_t i) {
        if (slots_[i].adjacent) return;
        slots_[i].adjacent = true;
        add_slot_on_mark(i);
        const PointLabelRequest& req = requests_[i];
        const RectF& t = tight_[i];
        const double shift = std::min(t.w * 0.35, 36.0);
        // Above or below with the text's end over the mark, not its middle.
        const double end = std::max(shift, t.w / 2.0 - req.clearance);
        const double rise = t.h * 0.35;
        struct Side {
            double x, y;             // direction, of length 1 off the axes
            double slide_x, slide_y; // shift along the side
            double cost;
        };
        constexpr double kC22 = 0.92387953, kS22 = 0.38268343, kC45 = 0.70710678;
        const std::array<Side, 28> sides{{
            {1, 0, 0, 0, 0.0}, {-1, 0, 0, 0, 0.5}, {1, 0, 0, -rise, 1.5}, {1, 0, 0, rise, 1.6},
            {-1, 0, 0, -rise, 2.0}, {-1, 0, 0, rise, 2.1},
            {0, -1, 0, 0, 2.5}, {0, 1, 0, 0, 2.8},
            {0, -1, -shift, 0, 3.2}, {0, -1, shift, 0, 3.1}, {0, 1, -shift, 0, 3.5}, {0, 1, shift, 0, 3.4},
            {0, -1, -end, 0, 3.7}, {0, -1, end, 0, 3.6}, {0, 1, -end, 0, 3.9}, {0, 1, end, 0, 3.8},
            {kC45, -kC45, 0, 0, 3.4}, {-kC45, -kC45, 0, 0, 3.6}, {kC45, kC45, 0, 0, 3.8}, {-kC45, kC45, 0, 0, 4.0},
            {kC22, -kS22, 0, 0, 2.2}, {-kC22, -kS22, 0, 0, 2.6}, {kC22, kS22, 0, 0, 2.4}, {-kC22, kS22, 0, 0, 2.8},
            {kS22, -kC22, 0, 0, 3.6}, {-kS22, -kC22, 0, 0, 3.8}, {kS22, kC22, 0, 0, 4.0}, {-kS22, kC22, 0, 0, 4.2},
        }};
        for (const auto& [gap, closer] : {std::pair{6.0, 0.0}, std::pair{3.0, 0.7}, std::pair{1.5, 1.2}})
            for (const Side& side : sides) {
                // The point of the text's box nearest to the mark.
                const Point touch{req.anchor.x + side.x * (req.clearance + gap),
                                  req.anchor.y + side.y * (req.clearance + gap)};
                const double x = side.x > 0.0   ? touch.x
                                 : side.x < 0.0 ? touch.x - t.w
                                                : touch.x - t.w / 2.0;
                const double y = side.y > 0.0   ? touch.y
                                 : side.y < 0.0 ? touch.y - t.h
                                                : touch.y - t.h / 2.0;
                add_slot(i, pos_for(i, t, x + side.slide_x, y + side.slide_y), side.cost + closer);
            }
        sort_slots(i);
    }

    /// Places farther out in 32 directions, joined to the mark by a connector,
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
            const double ring = rings_[slots_[i].rings];
            for (const Point q : kQuadrant)
                for (const Point u : {q, Point{-q.y, q.x}, Point{-q.x, -q.y}, Point{q.y, -q.x}}) {
                    if (work_ == 0) return sort_slots(i);
                    const Point tip{req.anchor.x + u.x * (req.clearance + ring),
                                    req.anchor.y + u.y * (req.clearance + ring)};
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
        add_slot(i, pos_for(i, rel, cx - rel.w / 2.0, cy - rel.h / 2.0), 4.0);
    }

    /// Places in the whole plot, in rows with room for a line of text each.
    void add_slots_everywhere(std::size_t i) {
        surroundings(i, true);
        const RectF& rel = padded_[i];
        const double free_w = plot_.w - rel.w, free_h = plot_.h - rel.h;
        if (free_w < 0.0 || free_h < 0.0) return;
        const int rows = 1 + static_cast<int>(std::min(48.0, free_h / (rel.h + 1.0)));
        const int columns = 1 + static_cast<int>(std::min(48.0, free_w / std::max(8.0, rel.w / 4.0)));
        for (int row = 0; row < rows; ++row)
            for (int column = 0; column < columns; ++column) {
                if (work_ == 0) return sort_slots(i);
                add_centered(i,
                             plot_.x + rel.w / 2.0 + (columns > 1 ? free_w * column / (columns - 1) : 0.0),
                             plot_.y + rel.h / 2.0 + (rows > 1 ? free_h * row / (rows - 1) : 0.0));
            }
        sort_slots(i);
    }

    /// The text anchor that puts the box `relative` at (x, y).
    Point pos_for(std::size_t i, const RectF& relative, double x, double y) const {
        const Point origin = labels_[i].pos;
        return {origin.x + x - relative.x, origin.y + y - relative.y};
    }

    // -- the search ---------------------------------------------------------

    static bool conflict(const Slot& a, const Slot& b) {
        if (overlap(a.extent, b.extent) <= 0.0) return false;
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
    const MarkGrid marks_; // without repeats
    const std::vector<StrokeSegment>& segments_;
    const std::vector<RectF>& texts_;
    const RectF plot_;
    const PointLabelLayout& options_;
    const std::vector<TextItem>& labels_;
    std::vector<RectF> padded_, tight_;
    std::vector<double> rings_; // distances from the mark, nearest first
    std::vector<SlotList> slots_;
    std::vector<Surroundings> surroundings_;
    std::vector<std::optional<std::size_t>> chosen_;
    std::vector<std::size_t> placed_;
    std::size_t work_ = 0; // rectangle comparisons left to this step
};

} // namespace

PlacedPointLabels place_point_labels(const std::vector<PointLabelRequest>& requests,
                                     const LabelSurroundings& scene, const Font& font, Color color,
                                     const PointLabelLayout& options, Color default_leader_color,
                                     const TextMeasurer& measurer) {
    if (requests.empty()) return {};
    std::vector<TextItem> texts;
    texts.reserve(requests.size());
    for (const PointLabelRequest& request : requests)
        texts.push_back(TextItem{request.anchor, request.text,
                                 request.bold ? font.with_weight(FontWeight::Bold) : font, color,
                                 HAlign::Left, VAlign::Middle});
    PointLabelSolver solver(requests, scene, options, texts, measurer);

    // Required labels first, so that optional ones settle around them.
    std::vector<std::size_t> required, optional;
    for (std::size_t i = 0; i < requests.size(); ++i)
        (requests[i].required ? required : optional).push_back(i);
    solver.place(required, true);
    solver.place(optional, false);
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
        if (slot == nullptr) {
            out.unplaced.push_back(requests[i].text);
            continue;
        }
        if (slot->leader) out.leaders.push_back(LineItem{slot->leader->a, slot->leader->b, leader_style});
        TextItem text = std::move(texts[i]);
        text.pos = slot->pos;
        if (slot->on_mark) text.color = requests[i].on_mark_color;
        (slot->on_mark ? out.on_marks : out.labels).push_back(std::move(text));
    }
    return out;
}

void report_unplaced(Scene& scene, std::vector<std::string> labels) {
    if (labels.empty()) return;
    constexpr std::size_t kMostNamed = 100;
    std::string text = "No room for these labels: ";
    for (std::size_t i = 0; i < std::min(labels.size(), kMostNamed); ++i)
        text += (i > 0 ? ", " : "") + labels[i];
    if (labels.size() > kMostNamed)
        text += ", and " + std::to_string(labels.size() - kMostNamed) + " more";
    if (!scene.meta_description.empty()) scene.meta_description += "\n";
    scene.meta_description += text;
    scene.unplaced_labels.insert(scene.unplaced_labels.end(),
                                 std::make_move_iterator(labels.begin()),
                                 std::make_move_iterator(labels.end()));
}

} // namespace cplot::detail
