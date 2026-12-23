// ckplots cplot — bounded, deterministic placement of labels around fixed points
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "label_layout.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <tuple>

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

/// The questions asked first, of position alone, keep this distance from the
/// limit. It is more than any rounding error of the exact comparisons, so they
/// never change the answer; they only save them for the lines nearby.
constexpr double kMargin = 0.01;

/// Whether `c` and `d` lie on one side of the line through `a` and `b`, more
/// than `gap` away from it.
bool beside_line(double gap, Point a, Point b, Point c, Point d) {
    const double of_c = cross2d(a, b, c), of_d = cross2d(a, b, d);
    const double nearer = std::min(std::abs(of_c), std::abs(of_d));
    return (of_c > 0.0) == (of_d > 0.0) && nearer * nearer > gap * gap * dist_sq(a, b);
}

/// Whether two lines come closer than `gap` to each other.
bool closer_than(double gap, Point a, Point b, Point c, Point d) {
    const double apart = gap + kMargin;
    if (std::max(a.x, b.x) + apart < std::min(c.x, d.x) ||
        std::max(c.x, d.x) + apart < std::min(a.x, b.x) ||
        std::max(a.y, b.y) + apart < std::min(c.y, d.y) ||
        std::max(c.y, d.y) + apart < std::min(a.y, b.y) || beside_line(apart, a, b, c, d) ||
        beside_line(apart, c, d, a, b))
        return false;
    return segment_distance_sq(a, b, c, d) < gap * gap;
}

RectF inflate_rect(const RectF& r, double pad) {
    return {r.x - pad, r.y - pad, r.w + 2.0 * pad, r.h + 2.0 * pad};
}

bool point_in_rect(Point p, const RectF& r) {
    return p.x >= r.x && p.x <= r.x + r.w && p.y >= r.y && p.y <= r.y + r.h;
}

/// Whether a line stays clear of a box by its position alone.
bool clear_of(Point a, Point b, const RectF& r) {
    return std::max(a.x, b.x) < r.x - kMargin || std::min(a.x, b.x) > r.x + r.w + kMargin ||
           std::max(a.y, b.y) < r.y - kMargin || std::min(a.y, b.y) > r.y + r.h + kMargin;
}

bool segment_intersects_rect(Point a, Point b, const RectF& r) {
    if (clear_of(a, b, r)) return false;
    if (point_in_rect(a, r) || point_in_rect(b, r)) return true;
    const Point tl{r.x, r.y};
    const Point tr{r.x + r.w, r.y};
    const Point br{r.x + r.w, r.y + r.h};
    const Point bl{r.x, r.y + r.h};
    // With all corners on one side the line passes the box.
    const auto [least, most] =
        std::minmax({cross2d(a, b, tl), cross2d(a, b, tr), cross2d(a, b, br), cross2d(a, b, bl)});
    if (least > kMargin || most < -kMargin) return false;
    return segments_intersect(a, b, tl, tr) || segments_intersect(a, b, tr, br) ||
           segments_intersect(a, b, br, bl) || segments_intersect(a, b, bl, tl);
}

/// The smallest box around a box and a point.
RectF box_around(const RectF& r, Point p) {
    const double left = std::min(r.x, p.x), top = std::min(r.y, p.y);
    return {left, top, std::max(r.x + r.w, p.x) - left, std::max(r.y + r.h, p.y) - top};
}

Point closest_point_on_rect(Point p, const RectF& r) {
    return {std::clamp(p.x, r.x, r.x + r.w), std::clamp(p.y, r.y, r.y + r.h)};
}

/// The length of a way within a picture. Its squares are far from the ends of
/// the range of a double, so the root of their sum is as good as math::hypot,
/// which works out the last bit and takes longer than all else done here; and
/// it is the same on every platform too.
double length_of(double dx, double dy) { return std::sqrt(dx * dx + dy * dy); }

double distance(Point p, Point q) { return length_of(p.x - q.x, p.y - q.y); }

Point middle(const RectF& r) { return {r.x + r.w / 2.0, r.y + r.h / 2.0}; }

/// Whether two boxes have room between them, at a glance.
bool clear_of(const RectF& a, const RectF& b) {
    return a.x > b.x + b.w || b.x > a.x + a.w || a.y > b.y + b.h || b.y > a.y + a.h;
}

/// How far apart a disc and a box are; 0 when they touch.
double disc_gap(Point center, double radius, const RectF& box) {
    return std::max(0.0, distance(center, closest_point_on_rect(center, box)) - radius);
}

/// How far apart a mark and a box are; 0 when they touch.
double mark_gap(const MarkBounds& mark, const RectF& box) {
    const RectF& m = mark.box;
    if (mark.round) return disc_gap(middle(m), m.w / 2.0, box);
    return length_of(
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
    const double dist = length_of(dx, dy);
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
    /// Places between the point and its label where lines are crossed. Lines
    /// that run on top of each other there are crossed in one place.
    std::size_t crossings = 0;
    std::size_t dividers = 0;  ///< lines that only divide the plot, between them
};

StrokeContact stroke_contact(Point anchor, double clearance, const RectF& box,
                             const std::vector<StrokeSegment>& segments) {
    const Point target = closest_point_on_rect(anchor, box);
    const double dx = target.x - anchor.x;
    const double dy = target.y - anchor.y;
    const double dist = length_of(dx, dy);
    const Point link_start =
        dist > clearance + 0.5
            ? Point{anchor.x + (dx / dist) * (clearance + 0.5),
                    anchor.y + (dy / dist) * (clearance + 0.5)}
            : anchor;
    const double incident_r2 = (clearance + 1.5) * (clearance + 1.5);
    StrokeContact contact;
    std::vector<double> crossed; // how far from the start, in pixels
    const RectF both = box_around(box, anchor); // the text and the way to it
    for (const StrokeSegment& d : segments) {
        if (clear_of(d.a, d.b, inflate_rect(both, d.half_width + 1.5))) continue;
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
        if (!segments_intersect(link_start, target, d.a, d.b)) continue;
        if (d.divider) {
            ++contact.dividers;
            continue;
        }
        const double from = cross2d(d.a, d.b, link_start), to = cross2d(d.a, d.b, target);
        crossed.push_back(std::abs(from - to) > 1e-9 ? from / (from - to) * dist : 0.0);
    }
    constexpr double kOnePlace = 6.0;
    std::sort(crossed.begin(), crossed.end());
    for (std::size_t i = 0; i < crossed.size(); ++i)
        if (i == 0 || crossed[i] - crossed[i - 1] > kOnePlace) ++contact.crossings;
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
/// from which on that mark no longer matters.
constexpr double kOffMarks = 2.0;
constexpr double kWellClear = 10.0;
/// The least room between a text and its mark for a connector that is seen.
constexpr double kJoined = 6.5;

// What a place costs, in one scale: a text right beside its mark costs up to
// 5, one on a short connector about 8, and from there the price grows faster
// than the length does, so that nobody pays for others with a long one.
constexpr double kConnector = 6.0;
constexpr double kUnusual = 4.5;      ///< beside the mark, but not at one of the usual places
constexpr double kNearMark = 0.8;     ///< per pixel a joined text is closer to a foreign mark
constexpr double kPassesMark = 4.0;   ///< for a connector that passes a mark or a line closely
constexpr double kCrossesLine = 30.0; ///< for each place where it crosses the data: some 50 px
constexpr double kCrossesDivider = 6.0; ///< for each line that only divides the plot
constexpr double kOnDivider = 30.0;   ///< for a text that lies on such a line
constexpr double kOnMark = 30.0;      ///< for a text on its mark, where that comes last

double connector_cost(double length) { return kConnector + 0.12 * length + 0.008 * length * length; }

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

/// The spot of a labelled point as a mark, whether one is drawn there or not.
MarkBounds mark_of(const PointLabelRequest& r) {
    return {{r.anchor.x - r.clearance, r.anchor.y - r.clearance, 2.0 * r.clearance,
             2.0 * r.clearance}, true};
}

/// Places the point labels of one panel together.
///
/// Every label has a list of slots that are free of everything that cannot
/// move (plot edge, marks, lines, other texts) and name its own mark and no
/// other, cheapest first. Labels take a cheap free slot in turn: first all
/// that find one beside their mark, then those on a short connector, then the
/// rest. One that finds none makes its neighbours move over (a short chain of
/// moves). Last, labels change place wherever that lowers the cost of all of
/// them together: one after the other, and all at once from a shaken start. An
/// arrangement is only replaced by one with a lower total cost, in which a
/// label without a place counts more than the worst place.
///
/// All steps together have one amount of work, kMostLabelWork, of which each may
/// take a share of what is left. It is counted in comparisons, each by what it
/// takes, and not in time, so the result is the same on every platform.
class PointLabelSolver {
public:
    PointLabelSolver(const std::vector<PointLabelRequest>& requests,
                     const LabelSurroundings& scene, const PointLabelLayout& options,
                     const std::vector<TextItem>& texts, const TextMeasurer& measurer)
        : requests_(requests), marks_(distinct(scene.marks, requests), scene.plot),
          segments_(scene.lines),
          texts_(scene.texts), plot_(scene.plot), options_(options),
          // No label can be farther away than from one corner to the other.
          farthest_(std::min(options.max_distance, length_of(scene.plot.w, scene.plot.h))),
          labels_(texts), slots_(requests.size()), surroundings_(requests.size()),
          blocker_(requests.size(), 0),
          now_{std::vector<std::optional<std::size_t>>(requests.size()),
               std::vector<RectF>(requests.size()), {}} {
        padded_.reserve(texts.size());
        tight_.reserve(texts.size());
        for (const TextItem& text : texts) {
            padded_.push_back(text_bounds(text, measurer, 2.0));
            tight_.push_back(text_bounds(text, measurer, 0.0));
        }
        if (options.leader_lines && farthest_ > 0.0)
            for (double d = 7.0, step = 6.0;; d += step, step += 2.0) {
                rings_.push_back(std::min(d, farthest_));
                if (d >= farthest_) break;
            }
    }

    /// Place these labels as well as the ones placed before. Those that find
    /// no slot even when their neighbours move are returned; with `anywhere`,
    /// they have looked in the whole plot.
    std::vector<std::size_t> place(const std::vector<std::size_t>& order, bool anywhere) {
        begin_step(kShareOfPlacing);
        std::vector<std::size_t> waiting = order;
        const auto search = [&](double limit, int depth) {
            std::vector<std::size_t> still;
            for (const std::size_t i : waiting) {
                add_adjacent_slots(i);
                if (limit > kConnector) add_joined_slots(i);
                std::vector<std::size_t> locked;
                if (!settle(i, 0.0, limit, depth, locked)) still.push_back(i);
            }
            waiting = std::move(still);
        };
        // Everyone looks nearby before anyone looks far away or moves others.
        search(kConnector, 0);
        search(connector_cost(kShort), 0);
        for (const std::size_t i : waiting) add_fine_slots(i);
        constexpr double kAny = std::numeric_limits<double>::infinity();
        for (int depth = 0; depth <= kMaxChain && !waiting.empty() && work_ > 0; ++depth)
            search(kAny, depth);
        if (anywhere && options_.leader_lines && !waiting.empty()) {
            begin_step(kShareOfPlacing);
            for (const std::size_t i : waiting) add_slots_everywhere(i);
            for (int depth = 0; depth < kMaxChain && !waiting.empty() && work_ > 0; ++depth)
                search(kAny, depth);
        }
        return waiting;
    }

    /// Move labels to cheaper slots as long as the total cost falls: alone,
    /// with neighbours that make room, and with theirs (up to
    /// `longest_chain` of them in a row). After each longer chain they look alone again, since places
    /// have become free. The ones with the worst places come first.
    void improve(int longest_chain) {
        std::vector<std::size_t> order;
        for (std::size_t i = 0; i < now_.chosen.size(); ++i)
            if (now_.chosen[i]) order.push_back(i);
        for (const int depth : {0, 1, 0, 2, 0}) {
            if (depth > longest_chain) break;
            begin_step(kShareOfImproving);
            for (int pass = 0; pass < kMaxPasses && work_ > 0; ++pass) {
                std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
                    return cost_of(a) > cost_of(b);
                });
                bool moved = false;
                for (const std::size_t i : order) {
                    if (work_ == 0 || cost_of(i) <= 0.0) continue; // as good as it gets
                    if (cost_of(i) > kConnector) add_joined_slots(i);
                    if (cost_of(i) > connector_cost(kShort)) add_fine_slots(i);
                    if (improve_one(i, depth)) moved = true;
                }
                if (!moved) break;
            }
        }
    }

    /// Look for a cheaper arrangement of all labels together, where moving one
    /// after the other is stuck: shake them, settle them again, and keep the
    /// result when its total cost is lower. The random numbers are the same
    /// every time.
    void rearrange() {
        begin_step(kShareOfSlots);
        bool worth_it = false;
        for (std::size_t i = 0; i < now_.chosen.size(); ++i) {
            add_joined_slots(i);
            add_fine_slots(i);
            worth_it = worth_it || !now_.chosen[i] || cost_of(i) > kConnector;
        }
        if (!worth_it) return; // every name stands beside its mark
        std::uint32_t seed = 20250131;
        const auto complete = [&] { return now_.placed.size() == now_.chosen.size(); };
        for (int round = 0; round < kRounds || (round < kMostRounds && !complete()); ++round) {
            const Places before = now_;
            const double cost_before = total_cost();
            shake(seed);
            for (const bool required : {true, false}) {
                std::vector<std::size_t> missing;
                for (std::size_t i = 0; i < now_.chosen.size(); ++i)
                    if (!now_.chosen[i] && requests_[i].required == required) missing.push_back(i);
                place(missing, required);
            }
            improve(1);
            if (total_cost() < cost_before - kLess) continue;
            now_ = before;
        }
    }

    const Slot* slot(std::size_t i) const {
        return now_.chosen[i] ? &slots_[i].list[*now_.chosen[i]] : nullptr;
    }

    std::size_t work_done() const { return kMostLabelWork - left_; }

    /// Of all labels. One without a place counts more than the worst place, and
    /// a required one more than all others together.
    double total_cost() const {
        double total = 0.0;
        for (std::size_t i = 0; i < now_.chosen.size(); ++i)
            total += now_.chosen[i]               ? cost_of(i)
                     : requests_[i].required ? kMissing * static_cast<double>(now_.chosen.size() + 1)
                                             : kMissing;
        return total;
    }

private:
    static constexpr int kMaxChain = 3;         // longest chain of labels moving over
    static constexpr int kMaxPasses = 16;       // rounds of improvement
    static constexpr std::size_t kMaxMoves = 3; // labels one slot may push away
    static constexpr double kShort = 30.0;      // px: a connector everyone gets before longer ones
    static constexpr double kLess = 1e-6;       // a smaller gain is none
    static constexpr double kMissing = 1000.0;  // for a label without a place
    // What looking at one place and at one mark takes, in comparisons of places
    // far apart; and what a connector adds to the comparison of two places.
    static constexpr std::size_t kPlace = 10;
    static constexpr std::size_t kMark = 5;
    static constexpr std::size_t kLineOnText = 3;
    static constexpr std::size_t kLineOnLine = 5;
    static constexpr int kRounds = 3;               // of shaking all labels
    static constexpr int kMostRounds = 6;           // where some still have no place
    static constexpr double kWarmest = 60.0;        // so much worse a move may be at first
    static constexpr double kClash = 120.0;         // at first, for two labels in each other's way
    static constexpr std::size_t kSteps = 1500;     // for each label and round
    // What one step may take: this part of the work that is left, 1/n.
    static constexpr std::size_t kShareOfPlacing = 6;
    static constexpr std::size_t kShareOfImproving = 16;
    static constexpr std::size_t kShareOfSlots = 4;
    static constexpr std::size_t kShareOfShaking = 6;
    // Places kept for all labels together, some 40 MB.
    static constexpr std::size_t kMostSlots = 300000;

    struct SlotList {
        std::vector<Slot> list;          // in the order they were found, never moved
        std::vector<std::size_t> order;  // indices into `list`, cheapest first
        bool adjacent = false; // the slots beside the mark are in `list`
        bool joined = false;   // those with a connector are too
        bool fine = false;     // so are those of the fine grid around the mark
        bool everywhere = false; // and those in the whole plot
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
            if (!r.marked) marks.push_back(mark_of(r));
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

    void begin_step(std::size_t share) { work_ = left_ / share; }
    void spend(std::size_t n) {
        n = std::min(n, work_);
        work_ -= n;
        left_ -= n;
    }
    /// No more places are looked for: the work of this step is done, or as
    /// many are kept as there may be.
    bool exhausted() const { return work_ == 0 || kept_ >= kMostSlots; }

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
        const double reach = req.clearance + farthest_ + 24.0;
        const RectF area{req.anchor.x - reach - padded_[i].w, req.anchor.y - reach - padded_[i].h,
                         2.0 * (reach + padded_[i].w), 2.0 * (reach + padded_[i].h)};
        spend(segments_.size());
        for (const StrokeSegment& s : segments_)
            if (whole_plot || segment_intersects_rect(s.a, s.b, area)) n.segments.push_back(s);
        return n;
    }

    // -- slots --------------------------------------------------------------
    //
    // A list of slots is filled completely or not at all: one that was cut
    // short when the work ran out would hide the good places for good.

    /// The room between a text and the nearest mark of another point, or
    /// infinity when all are well clear of it.
    double room_to_marks(std::size_t i, const RectF& text) {
        double nearest = std::numeric_limits<double>::infinity();
        const double reach = std::max(kWellClear, kBeside + 2.0 * kClearly);
        const RectF within = inflate_rect(text, reach);
        spend(kMark * marks_.each_near(within, [&](const MarkBounds& m) {
            if (clear_of(m.box, within)) return true;
            const double gap = mark_gap(m, text);
            if (gap < nearest && !own_mark(requests_[i], m)) nearest = gap;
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
    /// `usual` is what a place beside the mark costs, `joined` what one with a
    /// connector costs besides that connector.
    void add_slot(std::size_t i, Point pos, double usual, double joined) {
        const PointLabelRequest& req = requests_[i];
        const RectF tight = box_at(i, tight_[i], pos);
        const RectF box = inflate_rect(tight, 1.0);
        spend(kPlace + texts_.size());
        if (!inside(box) || touches_text(box)) return;
        const double own = disc_gap(req.anchor, req.clearance, tight);
        if (own < kOffOwn) return;
        const double others = room_to_marks(i, tight);
        const bool beside = own <= kBeside && others >= std::max(kOffMarks, own + kClearly);
        if (others < kOffMarks || (!beside && own < kJoined)) return;

        const std::vector<StrokeSegment>& lines = surroundings(i).segments;
        spend(lines.size());
        const StrokeContact contact = stroke_contact(req.anchor, req.clearance, tight, lines);
        if (contact.covered || (contact.crossings > 0 && beside)) return;
        Slot slot{pos, spaced(i, pos), std::nullopt,
                  (beside ? usual : joined) + kCrossesLine * static_cast<double>(contact.crossings) +
                      kCrossesDivider * static_cast<double>(contact.dividers) +
                      (contact.on_divider ? kOnDivider : 0.0)};
        if (!beside) {
            if (!options_.leader_lines) return;
            slot.leader = make_leader_segment(req.anchor, req.clearance, tight, 1.5);
            if (!slot.leader) return;
            const std::optional<double> crowding = leader_crowding(i, *slot.leader);
            if (!crowding) return;
            const double run = std::abs(slot.leader->b.x - slot.leader->a.x);
            const double rise = std::abs(slot.leader->b.y - slot.leader->a.y);
            // A short level stroke beside the text reads as a hyphen.
            if (length_of(run, rise) < 7.0 && run > 2.0 * rise) return;
            slot.cost += *crowding + connector_cost(own) +
                         kNearMark * std::max(0.0, kWellClear - others);
        } else if (others < own + 2.0 * kClearly) {
            slot.cost += 2.5; // the farther from the marks of others the better
        }
        slot.extent = inflate_rect(slot.box, 2.0);
        if (slot.leader) slot.extent = around(slot.extent, *slot.leader);
        slots_[i].list.push_back(std::move(slot));
        ++kept_;
    }

    /// The smallest box around all slots of a label.
    static RectF extent_of(const std::vector<Slot>& list) {
        if (list.empty()) return {};
        double left = list[0].extent.x, top = list[0].extent.y, right = left, bottom = top;
        for (const Slot& s : list) {
            left = std::min(left, s.extent.x);
            top = std::min(top, s.extent.y);
            right = std::max(right, s.extent.x + s.extent.w);
            bottom = std::max(bottom, s.extent.y + s.extent.h);
        }
        return {left, top, right - left, bottom - top};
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
        slots_[i].list.push_back(Slot{pos, spaced(i, pos), std::nullopt, first ? -10.0 : kOnMark,
                                      true, inflate_rect(spaced(i, pos), 2.0)});
    }

    /// What it costs that a connector passes the marks of others and lines of
    /// the data closely (0 = it is well clear), or nullopt when it touches a
    /// mark or a text, or runs along a data line of its own point.
    std::optional<double> leader_crowding(std::size_t i, const Segment& line) {
        const PointLabelRequest& req = requests_[i];
        const std::vector<StrokeSegment>& lines = surroundings(i).segments;
        double crowding = 0.0;
        bool blocked = false;
        const RectF beside = inflate_rect(around({line.a.x, line.a.y, 0.0, 0.0}, line), 1.0);
        spend(lines.size() + texts_.size() + kMark * marks_.each_near(beside, [&](const MarkBounds& m) {
            const double gap = mark_gap(m, line);
            if (gap >= 3.0 || own_mark(req, m)) return true;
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
            crowding += kPassesMark;
            return !blocked;
        }));
        if (blocked) return std::nullopt;
        for (const RectF& t : texts_)
            if (segment_intersects_rect(line.a, line.b, inflate_rect(t, 1.5))) return std::nullopt;
        const double own_r2 = (req.clearance + 2.0) * (req.clearance + 2.0);
        // Where a connector that runs along the point's own line still has to
        // be told from it: soon after its start, half way, and at its end.
        const double length = distance(line.a, line.b);
        const double soon = std::min(1.0, 8.0 / std::max(length, 1.0));
        const auto on_the_way = [&](double t) {
            return Point{line.a.x + t * (line.b.x - line.a.x), line.a.y + t * (line.b.y - line.a.y)};
        };
        const std::array<Point, 3> seen{on_the_way(soon), on_the_way(0.5), line.b};
        bool along = false; // a curve of many pieces counts as one line
        const RectF way = inflate_rect(
            box_around(around({line.a.x, line.a.y, 0.0, 0.0}, line), req.anchor),
            std::max(3.0, req.clearance + 2.0));
        for (const StrokeSegment& d : lines) {
            if (clear_of(d.a, d.b, way)) continue;
            const auto close = [&](Point p) { return point_to_segment_dist_sq(p, d.a, d.b) < 9.0; };
            if (point_to_segment_dist_sq(req.anchor, d.a, d.b) <= own_r2) {
                if (std::any_of(seen.begin(), seen.end(), close)) return std::nullopt;
            } else {
                along = along || (!d.divider && close(line.b));
            }
        }
        return crowding + (along ? kPassesMark : 0.0);
    }

    void sort_slots(std::size_t i) {
        SlotList& s = slots_[i];
        for (std::size_t k = s.order.size(); k < s.list.size(); ++k) s.order.push_back(k);
        std::sort(s.order.begin(), s.order.end(), [&](std::size_t a, std::size_t b) {
            return s.list[a].cost != s.list[b].cost ? s.list[a].cost < s.list[b].cost : a < b;
        });
    }

    /// The places beside the mark, at the usual distance and closer for a
    /// narrow gap.
    void add_adjacent_slots(std::size_t i) {
        if (slots_[i].adjacent || exhausted()) return;
        slots_[i].adjacent = true;
        add_slot_on_mark(i);
        for (const auto& [gap, closer] : {std::pair{6.0, 0.0}, std::pair{3.0, 0.7}, std::pair{1.5, 1.2}})
            add_slots_around(i, gap, closer, 1.0);
        sort_slots(i);
    }

    /// The places `gap` pixels off the mark: level with it, above and below
    /// it, and at its corners, those that are read more easily being cheaper.
    void add_slots_around(std::size_t i, double gap, double base, double preference) {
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
            const double cost = base + preference * side.cost;
            add_slot(i, pos_for(i, t, x + side.slide_x, y + side.slide_y), cost, cost);
        }
    }

    /// The places with a connector: close to the mark in small steps, since a
    /// narrow gap between others is worth finding there, and farther out in 32
    /// directions on ever wider rings.
    void add_joined_slots(std::size_t i) {
        add_adjacent_slots(i);
        if (slots_[i].joined || !options_.leader_lines || exhausted()) return;
        slots_[i].joined = true;
        for (double gap = kJoined + 0.5; gap <= std::min(kShort, farthest_); gap += 2.5)
            add_slots_around(i, gap, 0.3, gap <= kBeside ? 1.0 : 0.3);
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
        if (centers.w < 0.0 || centers.h < 0.0) return sort_slots(i);
        for (const double ring : rings_)
            for (const Point q : kQuadrant)
                for (const Point u : {q, Point{-q.y, q.x}, Point{-q.x, -q.y}, Point{q.y, -q.x}}) {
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
        sort_slots(i);
    }

    void add_centered(std::size_t i, double cx, double cy) {
        const RectF& rel = padded_[i];
        add_slot(i, pos_for(i, rel, cx - rel.w / 2.0, cy - rel.h / 2.0), kUnusual, 1.0);
    }

    /// Every place within reach of a short connector, in small steps: for a
    /// label that would have a long one, a gap between others that the usual
    /// places miss is worth the search.
    void add_fine_slots(std::size_t i) {
        if (slots_[i].fine || !options_.leader_lines || exhausted()) return;
        slots_[i].fine = true;
        const PointLabelRequest& req = requests_[i];
        const RectF& t = tight_[i];
        const double longest = std::min(kShort, farthest_);
        const double reach = req.clearance + longest;
        constexpr double kStepX = 5.0, kStepY = 3.0;
        const int columns = static_cast<int>(std::min(400.0, (2.0 * reach + t.w) / kStepX));
        const int rows = static_cast<int>(std::min(400.0, (2.0 * reach + t.h) / kStepY));
        for (int row = 0; row <= rows; ++row)
            for (int column = 0; column <= columns; ++column) {
                // At the edge of the plot, right beside it.
                const auto inwards = [](double at, double from, double size, double room) {
                    return std::max(from + 1.0, std::min(at, from + room - size - 1.0));
                };
                const RectF box{inwards(req.anchor.x - reach - t.w + kStepX * column, plot_.x, t.w,
                                        plot_.w),
                                inwards(req.anchor.y - reach - t.h + kStepY * row, plot_.y, t.h,
                                        plot_.h),
                                t.w, t.h};
                const double gap = disc_gap(req.anchor, req.clearance, box);
                if (gap < kJoined || gap > longest) continue;
                add_slot(i, pos_for(i, t, box.x, box.y), kUnusual, 1.0);
            }
        sort_slots(i);
    }

    /// Places in the whole plot, in rows with room for a line of text each.
    void add_slots_everywhere(std::size_t i) {
        if (slots_[i].everywhere || exhausted()) return;
        slots_[i].everywhere = true;
        surroundings(i, true);
        const RectF& rel = padded_[i];
        const double free_w = plot_.w - rel.w, free_h = plot_.h - rel.h;
        if (free_w < 0.0 || free_h < 0.0) return;
        const int rows = 1 + static_cast<int>(std::min(48.0, free_h / (rel.h + 1.0)));
        const int columns = 1 + static_cast<int>(std::min(48.0, free_w / std::max(8.0, rel.w / 4.0)));
        for (int row = 0; row < rows; ++row)
            for (int column = 0; column < columns; ++column)
                add_centered(i,
                             plot_.x + rel.w / 2.0 + (columns > 1 ? free_w * column / (columns - 1) : 0.0),
                             plot_.y + rel.h / 2.0 + (rows > 1 ? free_h * row / (rows - 1) : 0.0));
        sort_slots(i);
    }

    /// The text anchor that puts the box `relative` at (x, y).
    Point pos_for(std::size_t i, const RectF& relative, double x, double y) const {
        const Point origin = labels_[i].pos;
        return {origin.x + x - relative.x, origin.y + y - relative.y};
    }

    // -- the search ---------------------------------------------------------

    /// Whether a slot cannot be taken because of where label `k` stands now.
    /// What the answer takes is added to `work`: one for places that are far
    /// apart, and several times as much for connectors that pass the other text
    /// or each other.
    bool conflict(const Slot& a, std::size_t k, std::size_t& work) const {
        ++work;
        if (overlap(a.extent, now_.extent[k]) <= 0.0) return false;
        const Slot& b = slots_[k].list[*now_.chosen[k]];
        if (overlap(a.box, b.box) > 1e-7) return true;
        for (const auto& [line, text] : {std::pair{&a, &b}, std::pair{&b, &a}}) {
            if (!line->leader) continue;
            work += kLineOnText;
            if (segment_intersects_rect(line->leader->a, line->leader->b,
                                        inflate_rect(text->box, 1.5)))
                return true;
        }
        if (!a.leader || !b.leader) return false;
        work += kLineOnLine;
        return closer_than(2.0, a.leader->a, a.leader->b, b.leader->a, b.leader->b);
    }

    /// The places taken at one time.
    struct Places {
        std::vector<std::optional<std::size_t>> chosen; ///< the slot of each label
        /// The extent of that slot, or an empty box. Most comparisons end with
        /// it, and do not have to look the slot up among thousands.
        std::vector<RectF> extent;
        std::vector<std::size_t> placed; ///< the labels that have one, as they came
    };

    Places copy_of_places() {
        spend(now_.chosen.size());
        return now_;
    }
    void take(std::size_t i, std::size_t slot_index) {
        now_.chosen[i] = slot_index;
        now_.extent[i] = slots_[i].list[slot_index].extent;
    }
    void give_up(std::size_t i) {
        now_.chosen[i].reset();
        now_.extent[i] = {};
    }
    void choose(std::size_t i, std::size_t slot_index) {
        if (!now_.chosen[i]) now_.placed.push_back(i);
        take(i, slot_index);
    }
    void remove(std::size_t i) {
        if (!now_.chosen[i]) return;
        give_up(i);
        now_.placed.erase(std::find(now_.placed.begin(), now_.placed.end(), i));
    }

    /// The placed labels in the way of this slot, or nullopt when there are
    /// more than `limit`.
    std::optional<std::vector<std::size_t>> in_the_way(std::size_t i, const Slot& slot,
                                                       std::size_t limit) {
        std::vector<std::size_t> out;
        std::size_t work = 1;
        const auto meets = [&](std::size_t k) {
            return k != i && conflict(slot, k, work);
        };
        // One label in the way settles whether a place is free, and the one
        // that took the last place is likely to reach over this one too.
        const std::size_t likely = blocker_[i];
        const bool known = limit == 0 && meets(likely);
        bool too_many = known;
        for (std::size_t n = 0; n < now_.placed.size() && !too_many; ++n) {
            const std::size_t k = now_.placed[n];
            if (!meets(k)) continue;
            too_many = out.size() == limit;
            if (too_many)
                blocker_[i] = k;
            else
                out.push_back(k);
        }
        spend(work);
        if (too_many) return std::nullopt;
        return out;
    }

    double cost_of(std::size_t i) const { return slots_[i].list[*now_.chosen[i]].cost; }

    /// For each label the others that can ever get in its way.
    std::vector<std::vector<std::size_t>> labels_within_reach() const {
        const std::size_t count = slots_.size();
        std::vector<RectF> reach(count);
        for (std::size_t i = 0; i < count; ++i) reach[i] = extent_of(slots_[i].list);
        std::vector<std::vector<std::size_t>> rivals(count);
        for (std::size_t i = 0; i < count; ++i)
            for (std::size_t k = 0; k < count; ++k)
                if (i != k && overlap(reach[i], reach[k]) > 0.0) rivals[i].push_back(k);
        return rivals;
    }

    /// Simulated annealing: labels move to places at random, more often to
    /// cheap ones. At first a move may raise the cost and put labels over each
    /// other, which has its price too; that price grows, and in the end only
    /// gains are taken. Labels still in each other's way then have no place.
    void shake(std::uint32_t& seed) {
        begin_step(kShareOfShaking);
        const std::size_t count = now_.chosen.size();
        spend(count * count);
        // Known anew each time: labels may have got more places since the last.
        const std::vector<std::vector<std::size_t>> rivals = labels_within_reach();
        const auto random = [&seed] { // in [0, 1)
            seed = seed * 1664525u + 1013904223u;
            return static_cast<double>(seed >> 8) / 16777216.0;
        };
        std::size_t work = 0;
        // Of those within reach only the ones with a place count. In a crowd
        // they are the shorter list.
        const auto clashes = [&](std::size_t i, const Slot& slot) {
            const std::vector<std::size_t>& others =
                rivals[i].size() < now_.placed.size() ? rivals[i] : now_.placed;
            return std::count_if(others.begin(), others.end(), [&](std::size_t k) {
                return k != i && conflict(slot, k, work);
            });
        };
        // It gets cooler with every step, or with the work where that ends
        // first, so that the labels always come to rest.
        const std::size_t steps = kSteps * count, most_work = work_;
        for (std::size_t step = 0; step < steps && work < most_work; ++step) {
            const double left = 1.0 - std::max(static_cast<double>(step) / static_cast<double>(steps),
                                               static_cast<double>(work) / static_cast<double>(most_work));
            ++work;
            const auto i = static_cast<std::size_t>(random() * static_cast<double>(count));
            const double pick = random(), luck = random();
            const SlotList& s = slots_[i];
            if (s.order.empty()) continue;
            const std::size_t next = s.order[static_cast<std::size_t>(
                pick * pick * pick * static_cast<double>(s.order.size()))];
            if (now_.chosen[i] == next) continue;
            const auto after = clashes(i, s.list[next]);
            if (!now_.chosen[i]) { // one without a place so far takes a free one only
                if (after == 0) choose(i, next);
                continue;
            }
            const auto more_clashes = static_cast<double>(after - clashes(i, s.list[*now_.chosen[i]]));
            const double more = s.list[next].cost - cost_of(i) + kClash / left * more_clashes;
            if (more <= kWarmest * left * left * luck) take(i, next);
        }
        spend(work);
        std::sort(now_.placed.begin(), now_.placed.end());
        for (std::size_t i = 0; i < count; ++i)
            if (now_.chosen[i] && clashes(i, slots_[i].list[*now_.chosen[i]]) > 0) remove(i);
    }

    /// Give label i, which has no place now, the one that raises the total
    /// cost least, and by less than `budget`. `cost_before` is what its last
    /// place cost, or 0. Beside the free slots it tries those that others
    /// hold: up to kMaxMoves labels move over, in a chain of `depth`, where all
    /// moves together are cheaper than the cheapest free slot. Labels in
    /// `locked` belong to the chain and stay. Returns the change of the total
    /// cost, or nullopt when nothing has changed.
    std::optional<double> settle(std::size_t i, double cost_before, double budget, int depth,
                                 std::vector<std::size_t>& locked) {
        const std::vector<Slot>& list = slots_[i].list;
        const std::vector<std::size_t>& order = slots_[i].order;
        std::optional<std::size_t> free;
        for (const std::size_t s : order) {
            if (work_ == 0 || list[s].cost - cost_before >= budget) break;
            if (in_the_way(i, list[s], 0)) {
                free = s;
                budget = list[s].cost - cost_before - kLess;
                break;
            }
        }
        if (depth > 0)
            for (const std::size_t s : order) {
                double left = budget - (list[s].cost - cost_before);
                if (work_ == 0 || left <= 0.0) break;
                const auto others = in_the_way(i, list[s], kMaxMoves);
                if (!others || std::any_of(others->begin(), others->end(), [&](std::size_t k) {
                        return std::find(locked.begin(), locked.end(), k) != locked.end();
                    }))
                    continue;
                const Places before = copy_of_places();
                const std::size_t locked_before = locked.size();
                std::vector<double> costs;
                for (const std::size_t k : *others) {
                    costs.push_back(cost_of(k));
                    remove(k);
                }
                choose(i, s);
                locked.push_back(i);
                bool ok = true;
                for (std::size_t n = 0; n < others->size() && ok; ++n) {
                    const std::size_t k = (*others)[n];
                    add_joined_slots(k);
                    const std::optional<double> more = settle(k, costs[n], left, depth - 1, locked);
                    ok = more.has_value();
                    if (ok) left -= *more;
                    locked.push_back(k);
                }
                locked.resize(locked_before);
                if (ok) return budget - left;
                now_ = before;
            }
        if (!free) return std::nullopt;
        choose(i, *free);
        return list[*free].cost - cost_before;
    }

    /// Move label i where that lowers the total cost.
    bool improve_one(std::size_t i, int depth) {
        const Places before = copy_of_places();
        const double cost = cost_of(i);
        remove(i);
        std::vector<std::size_t> locked;
        if (settle(i, cost, -kLess, depth, locked)) return true;
        now_ = before;
        return false;
    }

    const std::vector<PointLabelRequest>& requests_;
    const MarkGrid marks_; // without repeats
    const std::vector<StrokeSegment>& segments_;
    const std::vector<RectF>& texts_;
    const RectF plot_;
    const PointLabelLayout& options_;
    const double farthest_; // px, between a mark and its label
    const std::vector<TextItem>& labels_;
    std::vector<RectF> padded_, tight_;
    std::vector<double> rings_; // distances from the mark, nearest first
    std::vector<SlotList> slots_;
    std::vector<Surroundings> surroundings_;
    std::vector<std::size_t> blocker_; // of each label: the one last found in its way
    Places now_;
    std::size_t left_ = kMostLabelWork; // work left to all steps
    std::size_t work_ = 0;     // and to this one
    std::size_t kept_ = 0;     // slots in all lists
};

/// The labels that take part: all of them, or as many as there may be, the
/// required ones before others and each kind evenly from first to last.
std::vector<std::size_t> taking_part(const std::vector<PointLabelRequest>& requests) {
    std::vector<std::size_t> out;
    for (const bool required : {true, false}) {
        std::vector<std::size_t> all;
        for (std::size_t i = 0; i < requests.size(); ++i)
            if (requests[i].required == required) all.push_back(i);
        const std::size_t count = std::min(all.size(), kMostPlacedLabels - out.size());
        for (std::size_t k = 0; k < count; ++k) out.push_back(all[k * all.size() / count]);
    }
    std::sort(out.begin(), out.end());
    return out;
}

/// The order in which labels look for a place. As many as the work suffices
/// for take their turn as they come. In a larger crowd the last ones would
/// find no work left and their side of the plot would stay empty; there it is
/// the first, the middle one, those in the middle between them, and so on.
std::vector<std::size_t> turns(std::size_t count) {
    constexpr std::size_t kCrowd = 200;
    std::vector<std::size_t> order;
    std::size_t step = count <= kCrowd ? 1 : std::bit_ceil(count);
    for (std::size_t i = 0; i < count; i += step) order.push_back(i);
    for (; step > 1; step /= 2)
        for (std::size_t i = step / 2; i < count; i += step) order.push_back(i);
    return order;
}

/// Where the labels stand; nothing for one without room.
struct Arrangement {
    std::vector<std::optional<Slot>> places;
    double cost = 0.0;
    std::size_t work = 0;
};

Arrangement arrange(const std::vector<PointLabelRequest>& requests, const LabelSurroundings& scene,
                    const PointLabelLayout& options, const std::vector<TextItem>& texts,
                    const TextMeasurer& measurer) {
    PointLabelSolver solver(requests, scene, options, texts, measurer);
    // Required labels first, so that optional ones settle around them.
    std::vector<std::size_t> required, optional;
    for (const std::size_t i : turns(requests.size()))
        (requests[i].required ? required : optional).push_back(i);
    solver.place(required, true);
    solver.place(optional, false);
    solver.improve(2);
    solver.rearrange();
    Arrangement out;
    out.cost = solver.total_cost();
    out.work = solver.work_done();
    for (std::size_t i = 0; i < requests.size(); ++i) {
        const Slot* slot = solver.slot(i);
        out.places.push_back(slot != nullptr ? std::optional(*slot) : std::nullopt);
    }
    return out;
}

/// The same for more labels than kMostPlacedLabels: a part of them, the marks of the
/// others being in the way as they are.
Arrangement arrange_part(const std::vector<PointLabelRequest>& requests,
                         const LabelSurroundings& scene, const PointLabelLayout& options,
                         const std::vector<TextItem>& texts, const TextMeasurer& measurer) {
    const std::vector<std::size_t> part = taking_part(requests);
    std::vector<PointLabelRequest> asked;
    std::vector<TextItem> asked_texts;
    for (const std::size_t i : part) {
        asked.push_back(requests[i]);
        asked_texts.push_back(texts[i]);
    }
    LabelSurroundings all = scene;
    for (const PointLabelRequest& request : requests)
        if (!request.marked) all.marks.push_back(mark_of(request));
    Arrangement found = arrange(asked, all, options, asked_texts, measurer);
    Arrangement out{std::vector<std::optional<Slot>>(requests.size()), found.cost, found.work};
    for (std::size_t k = 0; k < part.size(); ++k) out.places[part[k]] = std::move(found.places[k]);
    return out;
}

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
    const Arrangement found = (requests.size() > kMostPlacedLabels ? arrange_part : arrange)(
        requests, scene, options, texts, measurer);

    ShapeStyle leader_style;
    leader_style.stroke = options.leader_color.value_or(default_leader_color);
    leader_style.stroke_width = options.leader_width > 0.0 ? options.leader_width : 0.8;
    leader_style.dash = options.leader_dash;
    leader_style.cap = LineCap::Round;

    // Drawn in request order, so the scene does not depend on the search.
    PlacedPointLabels out;
    out.cost = found.cost;
    out.work = found.work;
    for (std::size_t i = 0; i < requests.size(); ++i) {
        const std::optional<Slot>& slot = found.places[i];
        if (!slot) {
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
