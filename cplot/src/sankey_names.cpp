// ckplots cplot — the names of a Sankey diagram's nodes, moved apart
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "sankey_names.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <span>
#include <utility>

#include <ckplots/math.hpp>

namespace cplot::detail {

namespace {

constexpr double kPad = 2.0;       ///< kept between two names where there is room
constexpr double kSpare = 0.5;     ///< more than that, so that they come to rest
constexpr double kTouching = 1e-6; ///< less than that is no overlap

double overlap_x(const RectF& a, const RectF& b) {
    return std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x);
}

/// With the distance the two should have.
double overlap_y(const RectF& a, const RectF& b) {
    return std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y) + kPad;
}

double apart(const RectF& a, const RectF& b) {
    return ckplots::math::hypot(std::max({0.0, a.x - (b.x + b.w), b.x - (a.x + a.w)}),
                                std::max({0.0, a.y - (b.y + b.h), b.y - (a.y + a.h)}));
}

/// Finds the names near a height: the canvas in rows, at least as high as a
/// name with its distance, so that two names can only overlap when they start
/// in the same row or in neighbouring ones.
class Rows {
public:
    static constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

    Rows(double top, double bottom, double height)
        : top_(top), height_(height),
          rows_(static_cast<std::size_t>(std::max(0.0, bottom - top) / height) + 1) {}

    void add(std::size_t name, double y) {
        std::vector<std::size_t>& row = rows_[row_at(y)];
        row.insert(std::lower_bound(row.begin(), row.end(), name), name);
    }

    /// Returns the work, in comparisons: a full row takes a while to change.
    std::size_t move(std::size_t name, double from, double to) {
        if (row_at(from) == row_at(to)) return 0;
        std::vector<std::size_t>& row = rows_[row_at(from)];
        row.erase(std::lower_bound(row.begin(), row.end(), name));
        add(name, to);
        return (row.size() + rows_[row_at(to)].size()) / 32;
    }

    /// The first name from number `first` on that starts in the row of `y` or
    /// beside it; kNone when there is none.
    std::size_t next(double y, std::size_t first) const {
        std::size_t nearest = kNone;
        for (const std::vector<std::size_t>& row : around(y)) {
            const auto found = std::lower_bound(row.begin(), row.end(), first);
            if (found != row.end()) nearest = std::min(nearest, *found);
        }
        return nearest;
    }

    /// Whether `test` is true for any name that starts there.
    template <class Test>
    bool any(double y, const Test& test) const {
        for (const std::vector<std::size_t>& row : around(y))
            if (std::any_of(row.begin(), row.end(), test)) return true;
        return false;
    }

private:
    std::span<const std::vector<std::size_t>> around(double y) const {
        const std::size_t row = row_at(y), first = row > 0 ? row - 1 : 0;
        return std::span(rows_).subspan(first, std::min(row + 2, rows_.size()) - first);
    }

    std::size_t row_at(double y) const {
        const double row = std::floor((y - top_) / height_);
        return static_cast<std::size_t>(
            std::clamp(row, 0.0, static_cast<double>(rows_.size() - 1)));
    }

    double top_;
    double height_;
    std::vector<std::vector<std::size_t>> rows_;
};

/// How many names stand above each other at a place, at most: the edges of all
/// names cut the width into pieces, and a tree over these knows the most of
/// each half.
class Crowd {
public:
    explicit Crowd(const std::vector<SankeyName>& names) {
        for (const SankeyName& name : names) {
            edges_.push_back(name.box.x);
            edges_.push_back(name.box.x + name.box.w);
        }
        std::sort(edges_.begin(), edges_.end());
        edges_.erase(std::unique(edges_.begin(), edges_.end()), edges_.end());
        most_.assign(4 * edges_.size(), 0);
        here_.assign(4 * edges_.size(), 0);
    }

    std::size_t most(const RectF& box) const {
        return most(1, 0, edges_.size(), piece(box.x), piece(box.x + box.w));
    }

    void add(const RectF& box) { add(1, 0, edges_.size(), piece(box.x), piece(box.x + box.w)); }

private:
    std::size_t piece(double x) const {
        return static_cast<std::size_t>(std::lower_bound(edges_.begin(), edges_.end(), x) -
                                        edges_.begin());
    }

    std::size_t most(std::size_t node, std::size_t from, std::size_t to, std::size_t first,
                     std::size_t last) const {
        if (first >= to || last <= from) return 0;
        if (first <= from && to <= last) return most_[node];
        const std::size_t middle = from + (to - from) / 2;
        return here_[node] + std::max(most(2 * node, from, middle, first, last),
                                      most(2 * node + 1, middle, to, first, last));
    }

    void add(std::size_t node, std::size_t from, std::size_t to, std::size_t first,
             std::size_t last) {
        if (first >= to || last <= from) return;
        if (first <= from && to <= last) {
            ++most_[node];
            ++here_[node];
            return;
        }
        const std::size_t middle = from + (to - from) / 2;
        add(2 * node, from, middle, first, last);
        add(2 * node + 1, middle, to, first, last);
        most_[node] = here_[node] + std::max(most_[2 * node], most_[2 * node + 1]);
    }

    std::vector<double> edges_;
    std::vector<std::size_t> most_; ///< above any piece below a tree node
    std::vector<std::size_t> here_; ///< names that cover all of a tree node
};

/// How many names have room above each other, `distance` apart.
std::size_t room_for(const std::vector<SankeyName>& names, const SankeyNodes& nodes,
                     double distance) {
    double top = nodes.top, bottom = nodes.bottom;
    double lowest = std::numeric_limits<double>::infinity();
    for (const SankeyName& name : names) {
        top = std::min(top, name.box.y);
        bottom = std::max(bottom, name.box.y + name.box.h);
        lowest = std::min(lowest, name.box.h);
    }
    const double room = (bottom - top + distance) / (lowest + distance);
    return room < static_cast<double>(names.size()) ? static_cast<std::size_t>(room) : names.size();
}

/// Whether a box is clear of every name in `rows`, with the distance.
bool clear_of(const RectF& box, const Rows& rows, const std::vector<SankeyName>& names) {
    return !rows.any(box.y, [&](std::size_t i) {
        return overlap_x(box, names[i].box) > 0.0 && overlap_y(box, names[i].box) > 0.0;
    });
}

/// The names that find fewer than `most` others above each other wherever they
/// could stand, those of the largest nodes first. Of nodes of the same size,
/// those come first whose names can stay beside them.
std::vector<bool> chosen(const std::vector<SankeyName>& names, const SankeyNodes& nodes,
                         const std::vector<std::size_t>& by_size, Rows rows, std::size_t most) {
    std::vector<bool> chosen(names.size(), names.size() <= most);
    if (names.size() <= most) return chosen;
    Crowd crowd(names);
    const auto size = [&](std::size_t i) { return nodes.boxes[names[i].node].h; };
    for (auto first = by_size.begin(); first != by_size.end();) {
        const auto last = std::find_if(
            first, by_size.end(), [&](std::size_t i) { return size(i) != size(*first); });
        for (const bool beside : {true, false})
            for (auto i = first; i != last; ++i) {
                const RectF& box = names[*i].box;
                if (chosen[*i] || (beside && !clear_of(box, rows, names)) ||
                    crowd.most(box) >= most)
                    continue;
                chosen[*i] = true;
                crowd.add(box);
                rows.add(*i, box.y);
            }
        first = last;
    }
    return chosen;
}

/// The names to look for places for: all of them, unless there are more
/// somewhere than fit even when they touch. Then it is only as many as fit with
/// their distance: more would push each other out of the places there are.
std::vector<bool> with_a_chance(const std::vector<SankeyName>& names, const SankeyNodes& nodes,
                                const std::vector<std::size_t>& by_size, const Rows& no_rows) {
    std::vector<bool> all =
        chosen(names, nodes, by_size, no_rows, room_for(names, nodes, -kTouching));
    if (std::find(all.begin(), all.end(), false) == all.end()) return all;
    return chosen(names, nodes, by_size, no_rows, room_for(names, nodes, kPad + kSpare));
}

/// Whether a node other than `own` is closer to the box than `distance`. Asks
/// the columns below the box first: there it mostly is, when there is one.
bool other_node_within(double distance, const RectF& box, std::size_t own,
                       const SankeyNodes& nodes) {
    const auto box_of = [&](int node) -> const RectF& {
        return nodes.boxes[static_cast<std::size_t>(node)];
    };
    const auto within = [&](int node) { return apart(box, box_of(node)) < distance; };
    const auto is_own = [&](int node) { return static_cast<std::size_t>(node) == own; };
    // The closest node of a column is the last one that starts above the top of
    // the box, or the one after it.
    const auto in_column = [&](const std::vector<int>& column) {
        auto below = std::partition_point(column.begin(), column.end(),
                                          [&](int node) { return box_of(node).y <= box.y; });
        auto above = below;
        if (above != column.begin() && is_own(*std::prev(above))) --above;
        if (above != column.begin() && within(*std::prev(above))) return true;
        if (below != column.end() && is_own(*below)) ++below;
        return below != column.end() && within(*below);
    };
    const auto first = std::partition_point(
        nodes.columns.begin(), nodes.columns.end(), [&](const std::vector<int>& column) {
            return box_of(column.front()).x + box_of(column.front()).w < box.x;
        });
    for (auto column = first; column != nodes.columns.end() &&
                              box_of(column->front()).x - (box.x + box.w) < distance; ++column)
        if (in_column(*column)) return true;
    for (auto column = first; column != nodes.columns.begin();) {
        --column;
        if (box.x - (box_of(column->front()).x + box_of(column->front()).w) >= distance) break;
        if (in_column(*column)) return true;
    }
    return false;
}

/// Names that pushed each other about can have changed places, and the lines to
/// their nodes would cross. The names of a column take the places they found in
/// the order of their nodes; all are one line of the same font.
void put_in_order(std::vector<SankeyName>& names, const SankeyNodes& nodes,
                  const std::vector<bool>& shown) {
    std::vector<std::size_t> name_of(nodes.boxes.size(), names.size());
    for (std::size_t i = 0; i < names.size(); ++i)
        if (shown[i]) name_of[names[i].node] = i;
    std::vector<double> places;
    for (const std::vector<int>& column : nodes.columns) {
        places.clear();
        for (const int node : column)
            if (const std::size_t i = name_of[static_cast<std::size_t>(node)]; i < names.size())
                places.push_back(names[i].box.y);
        std::sort(places.begin(), places.end());
        auto place = places.begin();
        for (const int node : column)
            if (const std::size_t i = name_of[static_cast<std::size_t>(node)]; i < names.size())
                names[i].box.y = *place++;
    }
}

} // namespace

std::vector<std::string> place_sankey_names(std::vector<SankeyName>& names,
                                            const SankeyNodes& nodes) {
    if (names.empty()) return {};
    std::vector<std::size_t> by_size(names.size());
    std::iota(by_size.begin(), by_size.end(), std::size_t{0});
    std::stable_sort(by_size.begin(), by_size.end(), [&](std::size_t a, std::size_t b) {
        return nodes.boxes[names[a].node].h > nodes.boxes[names[b].node].h;
    });
    double tallest = 0.0;
    for (const SankeyName& name : names) tallest = std::max(tallest, name.box.h);
    const double highest = nodes.top;
    const double lowest = std::max(highest, nodes.bottom);
    const Rows no_rows(highest, lowest, tallest + kPad);
    std::vector<bool> shown = with_a_chance(names, nodes, by_size, no_rows);
    Rows rows = no_rows;
    for (std::size_t i = 0; i < names.size(); ++i)
        if (shown[i]) rows.add(i, names[i].box.y);

    std::size_t work = 0;
    for (int pass = 0; pass < 60 && work < kMostNameWork; ++pass) {
        bool moved = false;
        for (std::size_t i = 0; i < names.size() && work < kMostNameWork; ++i) {
            if (!shown[i]) continue;
            RectF& a = names[i].box;
            for (std::size_t j = i; (j = rows.next(a.y, j + 1)) != Rows::kNone; ++work) {
                RectF& b = names[j].box;
                const double over = overlap_y(a, b);
                if (overlap_x(a, b) <= 0.0 || over <= 0.0) continue;
                const bool a_above = a.y + a.h / 2.0 <= b.y + b.h / 2.0;
                RectF& upper = a_above ? a : b;
                RectF& lower = a_above ? b : a;
                // Half of the way each, and all of it for one at the edge.
                const double up =
                    std::clamp((over + kSpare) / 2.0, 0.0, std::max(0.0, upper.y - highest));
                const double down =
                    std::clamp(over + kSpare - up, 0.0, std::max(0.0, lowest - lower.h - lower.y));
                const double from_a = a.y, from_b = b.y;
                upper.y -= up;
                lower.y += down;
                work += rows.move(i, from_a, a.y) + rows.move(j, from_b, b.y);
                moved = moved || up + down > 1e-6;
            }
        }
        if (!moved) break;
    }

    put_in_order(names, nodes, shown);
    rows = no_rows;
    for (std::size_t i = 0; i < names.size(); ++i)
        if (shown[i]) rows.add(i, names[i].box.y);

    const auto free_of_others = [&](const RectF& box, std::size_t own) {
        return !rows.any(box.y, [&](std::size_t i) {
            return i != own && overlap_x(box, names[i].box) > 0.0 &&
                   overlap_y(box, names[i].box) > kTouching;
        });
    };
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (!shown[i]) continue;
        SankeyName& name = names[i];
        const double own = apart(name.box, nodes.boxes[name.node]);
        name.joined = other_node_within(own + 3.0, name.box, name.node, nodes);
        if (!name.joined) continue;
        // Farther from the node, where there is room, to give the line some
        // way to go.
        for (const double reach : {12.0, 8.0, 4.0}) {
            RectF farther = name.box;
            farther.x += name.sink ? -reach : reach;
            if (farther.x < 4.0 || farther.x + farther.w > nodes.width - 4.0 ||
                !free_of_others(farther, i))
                continue;
            name.box = farther;
            break;
        }
    }

    // Where they still touch there are too many: the smallest nodes give way.
    rows = no_rows;
    std::vector<std::string> left_out;
    for (const std::size_t i : by_size) {
        const RectF& box = names[i].box;
        shown[i] = shown[i] && !rows.any(box.y, [&](std::size_t k) {
            return overlap_x(box, names[k].box) > 0.0 &&
                   overlap_y(box, names[k].box) > kPad + kTouching;
        });
        if (shown[i]) rows.add(i, box.y);
        else left_out.push_back(std::move(names[i].text));
    }
    std::size_t kept = 0;
    for (std::size_t i = 0; i < names.size(); ++i)
        if (shown[i] && kept++ != i) names[kept - 1] = std::move(names[i]);
    names.resize(kept);
    return left_out;
}

} // namespace cplot::detail
