// ckplots cplot — the ribbons at one side of a Sankey node, stacked in order
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cplot::detail {

/// Ribbons on top of one another, ordered by where their other ends are; the
/// one added first goes first where two ends are at the same height. Tells how
/// far below the top a ribbon starts while the other ends move. The layout asks
/// for every ribbon in every pass, and a node can have thousands of them.
///
/// The heights of a few ribbons are simply added up. More than that are kept in
/// a search tree by the position of the other end, in which each entry knows
/// the height of everything below it, and which is balanced by a fixed random
/// number of each entry (a treap): then each call takes about log n steps. The
/// shape of the tree, and with it every sum, depends only on the order of the
/// ribbons, not on how they came into it.
class RibbonStack {
public:
    /// Adds a ribbon of this height whose other end is at `end`; its number is
    /// the count of those before it.
    void add(double height, double end);

    /// The other end of a ribbon is now at `end`.
    void move(std::size_t ribbon, double end);

    /// The height of all ribbons above this one.
    double above(std::size_t ribbon) const;

    /// Up to so many there is no tree.
    static constexpr std::size_t kFew = 64;

private:
    using Index = std::uint32_t;
    static constexpr Index kNone = 0xffffffffU;
    struct Entry {
        double end = 0.0;
        double height = 0.0;
        double total = 0.0; ///< of this entry and all below it in the tree
        Index left = kNone;
        Index right = kNone;
        std::uint32_t priority = 0;
    };

    bool before(Index a, Index b) const;
    double total(Index entry) const { return entry == kNone ? 0.0 : entries_[entry].total; }
    void sum_up(Index entry);
    Index inserted(Index tree, Index entry);
    Index removed(Index tree, Index entry);
    Index merged(Index first, Index second);
    void split(Index tree, Index entry, Index& first, Index& second);

    std::vector<Entry> entries_;
    Index root_ = kNone;
};

} // namespace cplot::detail
