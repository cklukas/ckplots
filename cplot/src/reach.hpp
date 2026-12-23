// ckplots cplot — keeping numbers and pixels within what can be drawn (internal)
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Two ends of the same problem. Values may be so large that the arithmetic
// on them overflows, and an axis may show so small a part of its data that a
// mark lands an astronomical number of pixels away. Neither makes a picture,
// and the second also makes a file no viewer reads.
#pragma once

#include <cstddef>
#include <span>
#include <utility>
#include <vector>

#include "cplot/scene.hpp"

namespace cplot::detail {

/// The largest magnitude the charts compute with. The square of a value is
/// needed for spreads and fits, and it has to stay a finite number.
inline constexpr double kMaxMagnitude = 1e150;

/// Magnitudes a double can hardly divide into steps any more: they are zero on
/// any axis.
inline constexpr double kNegligible = 1e-300;

/// Throws cplot::Error naming `what` when a finite value is larger than
/// kMaxMagnitude.
void check_drawable(std::span<const double> values, const char* what);

/// Throws cplot::Error naming `what` when the value that fills the chart is
/// below kNegligible: the pixels for one unit are then no finite number.
void check_measurable(double largest, const char* what);

/// Throws cplot::Error naming `what` when a range is none to a double: its
/// ends are too large, or closer together than rounding error.
void check_range(double lo, double hi, const char* what);

/// [lo, hi], or for data that is constant to within rounding error an interval
/// around it: half a unit to each side for ordinary numbers, a tenth of the
/// value's own size for those half a unit is nothing or everything to.
std::pair<double, double> widened_when_constant(double lo, double hi);

/// Marks are kept within this many pixels of the origin.
inline constexpr double kReachPx = 1e6;
inline constexpr RectF kReach{-kReachPx, -kReachPx, 2.0 * kReachPx, 2.0 * kReachPx};

bool within_reach(const std::vector<Point>& points);

/// Cut every mark from `first` on to kReach. A canvas is a small part of that
/// area, so the picture does not change; marks within reach, which are all
/// marks of any ordinary chart, are not touched.
void keep_within_reach(std::vector<SceneItem>& marks, std::size_t first = 0);

} // namespace cplot::detail
