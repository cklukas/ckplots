// ckplots cplot — the ribbons at one side of a Sankey node, stacked in order
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "ribbon_stack.hpp"

namespace cplot::detail {

namespace {

/// Spreads consecutive numbers over the whole range (the end of SplitMix64),
/// the same on every machine.
std::uint32_t scattered(std::uint64_t number) {
    number = (number + 1) * 0x9e3779b97f4a7c15ULL;
    number = (number ^ (number >> 30)) * 0xbf58476d1ce4e5b9ULL;
    number = (number ^ (number >> 27)) * 0x94d049bb133111ebULL;
    return static_cast<std::uint32_t>(number >> 32);
}

} // namespace

void RibbonStack::add(double height, double end) {
    const Index entry = static_cast<Index>(entries_.size());
    entries_.push_back({end, height, height, kNone, kNone, scattered(entry)});
    if (entries_.size() <= kFew) return;
    for (Index i = root_ == kNone ? 0 : entry; i <= entry; ++i) root_ = inserted(root_, i);
}

void RibbonStack::move(std::size_t ribbon, double end) {
    const Index entry = static_cast<Index>(ribbon);
    if (entries_[entry].end == end) return;
    if (root_ == kNone) {
        entries_[entry].end = end;
        return;
    }
    root_ = removed(root_, entry);
    entries_[entry].end = end;
    root_ = inserted(root_, entry);
}

double RibbonStack::above(std::size_t ribbon) const {
    const Index entry = static_cast<Index>(ribbon);
    double sum = 0.0;
    if (root_ == kNone) {
        for (Index i = 0; i < entries_.size(); ++i)
            if (before(i, entry)) sum += entries_[i].height;
        return sum;
    }
    for (Index at = root_; at != entry;) {
        const Entry& passed = entries_[at];
        if (before(entry, at)) {
            at = passed.left;
        } else {
            sum += total(passed.left) + passed.height;
            at = passed.right;
        }
    }
    return sum + total(entries_[entry].left);
}

bool RibbonStack::before(Index a, Index b) const {
    const double end_a = entries_[a].end, end_b = entries_[b].end;
    return end_a < end_b || (end_a == end_b && a < b);
}

void RibbonStack::sum_up(Index entry) {
    Entry& e = entries_[entry];
    e.total = total(e.left) + e.height + total(e.right);
}

RibbonStack::Index RibbonStack::inserted(Index tree, Index entry) {
    if (tree == kNone || entries_[entry].priority > entries_[tree].priority) {
        split(tree, entry, entries_[entry].left, entries_[entry].right);
        tree = entry;
    } else if (before(entry, tree)) {
        entries_[tree].left = inserted(entries_[tree].left, entry);
    } else {
        entries_[tree].right = inserted(entries_[tree].right, entry);
    }
    sum_up(tree);
    return tree;
}

RibbonStack::Index RibbonStack::removed(Index tree, Index entry) {
    if (tree == entry) return merged(entries_[entry].left, entries_[entry].right);
    if (before(entry, tree))
        entries_[tree].left = removed(entries_[tree].left, entry);
    else
        entries_[tree].right = removed(entries_[tree].right, entry);
    sum_up(tree);
    return tree;
}

RibbonStack::Index RibbonStack::merged(Index first, Index second) {
    if (first == kNone) return second;
    if (second == kNone) return first;
    if (entries_[first].priority > entries_[second].priority) {
        entries_[first].right = merged(entries_[first].right, second);
        sum_up(first);
        return first;
    }
    entries_[second].left = merged(first, entries_[second].left);
    sum_up(second);
    return second;
}

/// Into what comes before `entry` and what comes after it.
void RibbonStack::split(Index tree, Index entry, Index& first, Index& second) {
    if (tree == kNone) {
        first = second = kNone;
    } else if (before(tree, entry)) {
        split(entries_[tree].right, entry, entries_[tree].right, second);
        sum_up(tree);
        first = tree;
    } else {
        split(entries_[tree].left, entry, first, entries_[tree].left);
        sum_up(tree);
        second = tree;
    }
}

} // namespace cplot::detail
