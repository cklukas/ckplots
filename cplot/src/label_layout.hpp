// ckplots cplot — bounded, deterministic placement of labels around fixed points
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once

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

/// Eight adjacent positions for an unrotated point label. Radius includes stroke.
LabelPlacement point_label(TextItem text, Point anchor, double radius,
                           RectF viewport, const TextMeasurer& measurer);

struct LabelObstacle {
    RectF bounds;
    double weight = 1.0;
    bool marker = false; // preserve data visibility before label separation
};

/// Chooses among supplied positions without changing text or font.
/// Measured padded boxes avoid labels, fixed obstacles, and the viewport.
/// Strictly improving ordered passes make the result deterministic and prevent
/// oscillation. A fixed comparison budget bounds work on pathological inputs;
/// when space or work runs out, all labels remain at the best positions found.
void place_labels(std::vector<LabelPlacement>& labels,
                        const std::vector<LabelObstacle>& obstacles,
                        const TextMeasurer& measurer);

/// Result of placing one panel's point labels: leader segments (drawn below
/// labels) and the kept text items, each in request order.
struct PlacedPointLabels {
    std::vector<LineItem> leaders;
    std::vector<TextItem> labels;
};

/// Place the point labels of one panel and decide which of them are drawn.
///
/// A label may stand beside its point, or, when `options.leader_lines` is true,
/// up to `options.max_distance` farther out, joined to the point by a leader
/// line. Its box lies inside `plot` and covers no marker, label, leader or data
/// line (`stroke_segments`); its leader crosses none of these either, except
/// data lines through the point itself. Only a label that would be lost
/// otherwise may have a leader that crosses other data lines.
///
/// The labels are placed together: required ones first, then the optional ones
/// in request order. A label that finds no free place moves its neighbours
/// over, and at the end labels change places while that lowers the total cost
/// (leader length, closeness to other points). An optional label without a
/// place is omitted; a required one is drawn at its best adjacent position.
/// The search is deterministic and its work is bounded.
PlacedPointLabels place_point_labels(const std::vector<PointLabelRequest>& requests,
                                     const std::vector<RectF>& markers,
                                     const std::vector<RectF>& strokes,
                                     const std::vector<StrokeSegment>& stroke_segments,
                                     RectF plot,
                                     const Font& font, Color color,
                                     const PointLabelLayout& options,
                                     Color default_leader_color,
                                     const TextMeasurer& measurer);

} // namespace cplot::detail
