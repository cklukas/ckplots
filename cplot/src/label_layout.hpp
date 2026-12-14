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
/// Phase 1: Every label first takes its best position among eight adjacent
/// positions around its point (`place_labels`, with all markers as obstacles).
/// Required labels first and optional labels in request order keep the first
/// adjacent position that lies inside `plot` and covers neither a marker nor a
/// label already kept.
///
/// Phase 2 (when `options.leader_lines` is true and `options.max_distance > 0`):
/// Labels that did not find a clean adjacent slot search concentric outer rings
/// up to `options.max_distance` and connect back to their dot with a leader
/// line. A candidate is accepted only if its box is inside `plot`, overlaps no
/// marker, label, or existing leader, and its leader segment crosses no other
/// leader, no non-incident data-line segment (`stroke_segments`), no label, and
/// no other marker. Required labels fall back to their best adjacent position
/// if no clean outer slot exists; optional labels are omitted.
PlacedPointLabels place_point_labels(const std::vector<PointLabelRequest>& requests,
                                     const std::vector<RectF>& markers,
                                     const std::vector<RectF>& strokes,
                                     const std::vector<std::pair<Point, Point>>& stroke_segments,
                                     RectF plot,
                                     const Font& font, Color color,
                                     const PointLabelLayout& options,
                                     Color default_leader_color,
                                     const TextMeasurer& measurer);

} // namespace cplot::detail
