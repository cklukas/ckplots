// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "frame_title.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace cdiagram::detail {

FrameTitle::FrameTitle(const RichText& text, const LabelStyle& style) {
    const auto set = [&](double wrap_width) {
        LabelStyle one = style;
        one.wrap_width = wrap_width;
        // However narrow it is tried, a word is broken only where it would be
        // at the usual width.
        one.longest_word = style.wrap_width > 0.0 ? 3.0 * style.wrap_width : 1e9;
        return Label(text, one);
    };
    Label usual = set(style.wrap_width);
    if (usual.empty()) return;
    least_ = usual.width();
    // Every way costs a few passes over the text. A title that is a page of it
    // has one.
    constexpr std::size_t kLongest = 500;
    if (text.plain().size() > kLongest) {
        ways_.push_back(std::move(usual));
        return;
    }

    // As narrow as each number of lines allows: that leaves the most room
    // beside the title, and its lines are about the same length.
    const Label whole = set(0.0);
    const auto narrowest = [&](std::size_t lines) {
        Label best = whole;
        double lo = 0.0, hi = whole.width();
        for (int i = 0; i < 12; ++i) {
            const double middle = (lo + hi) / 2.0;
            Label one = set(middle);
            if (one.line_count() > lines) {
                lo = middle;
                continue;
            }
            hi = middle;
            if (one.width() < best.width()) best = std::move(one);
        }
        return best;
    };
    ways_.push_back(whole);
    for (std::size_t lines = whole.line_count() + 1; lines <= usual.line_count() + 1; ++lines) {
        Label one = narrowest(lines);
        if (one.width() >= ways_.back().width()) continue;  // more lines do not make it narrower
        if (lines <= usual.line_count()) least_ = std::min(least_, one.width());
        ways_.push_back(std::move(one));
    }
}

void FrameTitle::ask_room(DagCluster& cluster, double above, double below, double pad) const {
    if (empty()) return;
    cluster.title = {};
    for (const Label& way : ways_) cluster.title.ways.push_back({way.width(), way.height()});
    cluster.title.above = above;
    cluster.title.below = below;
    cluster.title.pad = pad;
    cluster.min_width = std::max(cluster.min_width, least_ + 2.0 * pad);
}

} // namespace cdiagram::detail
