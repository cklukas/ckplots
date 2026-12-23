// ckplots cplot — bounded, deterministic placement of labels around fixed points
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <utility>
#include <vector>
#include "cplot/axes.hpp"
#include "cplot/scene.hpp"
#include "cplot/series.hpp"
#include "cplot/text.hpp"

namespace cplot::detail {

struct LabelPlacement {
    TextItem text;
    RectF viewport;
    std::vector<Point> positions; // candidate text anchors, in preference order
};

struct LabelObstacle {
    RectF bounds;
    double weight = 1.0;
    bool marker = false; // counts before every other overlap
};

/// Chooses among supplied positions without changing text or font.
/// Measured padded boxes avoid labels, fixed obstacles, and the viewport.
/// Strictly improving ordered passes make the result deterministic and prevent
/// oscillation. A fixed comparison budget bounds work on pathological inputs;
/// when space or work runs out, all labels remain at the best positions found.
void place_labels(std::vector<LabelPlacement>& labels,
                        const std::vector<LabelObstacle>& obstacles,
                        const TextMeasurer& measurer);

/// What point labels have to keep clear of.
struct LabelSurroundings {
    std::vector<MarkBounds> marks;    ///< every mark drawn
    std::vector<StrokeSegment> lines; ///< every line drawn
    std::vector<RectF> texts;         ///< other texts in the plot
    RectF plot;                       ///< the labels stay inside
};

/// Result of placing one panel's point labels, each list in request order.
struct PlacedPointLabels {
    std::vector<LineItem> leaders;     ///< to be drawn below the labels
    std::vector<TextItem> labels;
    std::vector<TextItem> on_marks;    ///< labels that stand on their mark
    std::vector<std::string> unplaced; ///< the texts there is no room for
    /// The price of the whole arrangement, to compare it with one in other
    /// surroundings: about 3 for each label beside its mark, more for each
    /// leader, and most for each label without a place.
    double cost = 0.0;
    /// The work done to find it, at most kMostLabelWork.
    std::size_t work = 0;
};

/// The labels of one panel that a place is looked for, and the work done for
/// all of them together: about half a second. No picture has room for more
/// labels than that. The unit is the comparison of two places far apart; one
/// that takes longer counts for more (PointLabelSolver::conflict).
inline constexpr std::size_t kMostPlacedLabels = 1000;
inline constexpr std::size_t kMostLabelWork = 120'000'000;

/// Place the names of marks: the one placer of every chart that writes texts
/// at points.
///
/// A label stands beside its mark, or on it where the request says so, or,
/// when `options.leader_lines` is true, up to `options.max_distance` farther
/// out, joined to the mark by a leader line. These rules hold for every label
/// drawn, however crowded the plot is:
///
/// - It lies inside `scene.plot` and covers no mark, no line of the data and
///   no other text.
/// - Without a leader it is within 8 px of its own mark, and at least 3 px
///   closer to it than to any other: nobody reads it as the name of a
///   neighbour.
/// - A leader is at least 3 px long and touches no other mark, text or leader.
///
/// Everything else is a price: a leader costs more than a place beside the
/// mark, and the longer it is the more each pixel; so does crossing a line of
/// the data, passing a mark or a line closely, or a text on a line that
/// divides the plot. The labels are placed together: required ones first, then
/// the optional ones in request order. A label that finds no free place moves
/// its neighbours over, and at the end labels change places while that lowers
/// the price of all of them together. A required label looks for a place in the
/// whole plot. One that still has none is not drawn but returned in
/// `unplaced`. Of more than kMostPlacedLabels labels only that many take part,
/// the required ones first and each kind evenly from the first to the last;
/// the others are returned in `unplaced` too. The search is deterministic.
PlacedPointLabels place_point_labels(const std::vector<PointLabelRequest>& requests,
                                     const LabelSurroundings& scene, const Font& font, Color color,
                                     const PointLabelLayout& options, Color default_leader_color,
                                     const TextMeasurer& measurer);

/// Record the labels a scene has no room for: in its list, and at the end of
/// its description, so that a file on its own still tells them.
void report_unplaced(Scene& scene, std::vector<std::string> labels);

} // namespace cplot::detail
