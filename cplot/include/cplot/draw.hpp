// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Drawing a data series into a frame the caller has laid out.
//
// A Figure owns its whole picture: it chooses the axis ranges, measures the
// labels and places the plot area. A program with its own frame — a function
// grapher, whose window is part of the document and whose curves carry more
// than a chart series can hold — still wants the marks inside it drawn the
// way every chart draws them. It hands the series, its scales and its plot
// rectangle to draw_series() and hangs the result into its own scene.
#pragma once

#include <cstddef>
#include <span>
#include <utility>
#include <vector>

#include "axes.hpp"
#include "scale.hpp"
#include "scene.hpp"
#include "series.hpp"
#include "theme.hpp"

namespace cplot {

/// What draw_series() needs to know beyond the series and the frame.
struct DrawOptions {
    /// The theme's series colour for the first series without a colour of its
    /// own; each further series takes the next one.
    std::size_t color_index = 0;
    /// How point labels are placed.
    PointLabelLayout labels{};
    /// Straight lines the caller draws in the frame itself, in pixels, such as
    /// its axes. Point labels keep clear of them as of a data line.
    std::vector<std::pair<Point, Point>> lines{};
    /// Where to name the point labels there is no room for, as
    /// Scene::unplaced_labels does for a figure. Null: nobody asks.
    std::vector<std::string>* unplaced_labels = nullptr;
};

/// The marks of Cartesian series, in the order given, as a group cut to `plot`.
///
/// `x` and `y` map data to pixels, so their pixel ranges have to be set
/// (Scale::set_pixel_range). Point labels are placed as a panel places them:
/// together, once all marks are drawn, and clear of every one of them.
///
/// Grouped and stacked bars and stacked areas share their space with other
/// series of a panel; here each is drawn as if it were the only one. The line
/// of a LineSeries is cut at `plot` rather than merely hidden outside it, so a
/// curve that runs far beyond the frame leaves no far coordinates in the scene.
///
/// The scales are taken as they are, so they have to fit the series: throws
/// cplot::Error for a series that draws in polar or pie coordinates, for a
/// category the scale does not have, and for a value the scale has no place
/// for, such as zero on a logarithmic one (Scale::has_position; leave such a
/// value out by passing NaN).
[[nodiscard]] Group draw_series(std::span<const Series* const> series, const Scale& x,
                                const Scale& y, const RectF& plot, const Theme& theme,
                                const DrawOptions& options = {});
[[nodiscard]] Group draw_series(const Series& series, const Scale& x, const Scale& y,
                                const RectF& plot, const Theme& theme,
                                const DrawOptions& options = {});

/// The parts of a polyline that lie inside `rect`, in order.
///
/// Points inside are kept exactly as given, and a part starts or ends on the
/// border where the line crosses it. A line that leaves and returns gives
/// separate parts; nothing joins them across the outside. A single point
/// gives one part when it lies inside.
[[nodiscard]] std::vector<std::vector<Point>> clip_polyline(std::span<const Point> points,
                                                            const RectF& rect);

} // namespace cplot
