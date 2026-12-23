// ckplots cdiagram — the title at the top of a frame
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: a subgraph, a composite state and a namespace are frames around
// other things with a title at the top. How many lines the title gets and
// where it stands depends on the width of the frame and on the lines that cross
// its top, so the layout decides both (DagTitle in dag_layout.hpp). This is the
// text side of it: the ways to break the title, their sizes, and the one that
// was chosen.
//
//     titles.push_back(FrameTitle(parse_label(source, site), {font, 200.0}));
//     titles[c].ask_room(graph.clusters[c], above, below, pad);
//     const DagResult result = layout_dag(graph, params);
//     titles[c].way(result.title_ways[c]).draw(canvas, middle of result.title_rects[c], color);
#pragma once

#include <vector>

#include "dag_layout.hpp"
#include "label.hpp"

namespace cdiagram::detail {

class FrameTitle {
public:
    FrameTitle() = default;
    /// `style.wrap_width` is how wide the title may make its frame. In a frame
    /// that is wider anyway it uses that.
    FrameTitle(const RichText& text, const LabelStyle& style);

    bool empty() const { return ways_.empty(); }

    /// State to the layout what the title needs in the frame of `cluster`.
    void ask_room(DagCluster& cluster, double above, double below, double pad) const;

    /// The title the way DagResult::title_ways says.
    const Label& way(int index) const { return ways_[static_cast<std::size_t>(index)]; }

private:
    std::vector<Label> ways_{};  ///< those with fewer lines first
    double least_ = 0.0;         ///< the width a frame has to have room for
};

} // namespace cdiagram::detail
