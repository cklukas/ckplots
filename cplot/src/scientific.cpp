// ckplots cplot — scientific chart families and convenience recipes
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "cplot/axes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <tuple>
#include <utility>

#include <cworks/app_error.hpp>
#include <ckplots/math.hpp>

#include "cplot/figure.hpp"
#include "cplot/theme.hpp"
#include "internal.hpp"
#include "reach.hpp"

namespace cplot {

namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kSqrt3 = 1.732050807568877293527446341505872367;

void require_grid(std::span<const double> x, std::span<const double> y,
                  std::size_t value_count, std::size_t rows,
                  std::size_t cols, const char* what) {
    if (rows == 0 || cols == 0)
        throw Error(cworks::validation_failed(std::string(what) +
            ": rows and columns must be positive"));
    if (cols > std::numeric_limits<std::size_t>::max() / rows)
        throw Error(cworks::validation_failed(std::string(what) +
            ": rows * columns overflows size_t"));
    if (x.size() != cols || y.size() != rows || value_count != rows * cols) {
        throw Error(cworks::validation_failed(std::string(what) +
            ": x/y/value sizes must be cols/rows/rows*cols (got " + std::to_string(x.size()) + "/" +
            std::to_string(y.size()) + "/" + std::to_string(value_count) + ", expected " +
            std::to_string(cols) + "/" + std::to_string(rows) + "/" + std::to_string(rows * cols) +
            ")"));
    }
    const auto increasing = [](std::span<const double> values) {
        if (values.empty()) return false;
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (!std::isfinite(values[i])) return false;
            if (i && !(values[i] > values[i - 1])) return false;
        }
        return true;
    };
    if (!increasing(x) || !increasing(y))
        throw Error(cworks::validation_failed(std::string(what) +
            ": x and y coordinates must be finite and strictly increasing"));
    detail::check_drawable(x, what);
    detail::check_drawable(y, what);
}

std::vector<double> cell_edges(const std::vector<double>& centers) {
    if (centers.empty()) return {};
    std::vector<double> edges(centers.size() + 1);
    if (centers.size() == 1) {
        std::tie(edges[0], edges[1]) = detail::widened_when_constant(centers[0], centers[0]);
        return edges;
    }
    edges[0] = centers[0] - (centers[1] - centers[0]) / 2.0;
    for (std::size_t i = 1; i < centers.size(); ++i)
        edges[i] = (centers[i - 1] + centers[i]) / 2.0;
    edges.back() = centers.back() + (centers.back() - centers[centers.size() - 2]) / 2.0;
    return edges;
}

bool is_log(ScaleKind kind) {
    return kind == ScaleKind::Log10 || kind == ScaleKind::Log2 || kind == ScaleKind::Ln;
}

/// The outermost edges of cells with these centres on a logarithmic axis, where
/// halfway between two centres is their geometric mean. A centre at or below
/// zero has no place there, and is what is returned then.
std::pair<double, double> log_edges(const std::vector<double>& centers) {
    const double first = centers.front(), last = centers.back();
    if (!(first > 0.0)) return {first, last};
    if (centers.size() == 1) return {first / 2.0, first * 2.0};
    return {first * std::sqrt(first / centers[1]),
            last * std::sqrt(last / centers[centers.size() - 2])};
}

/// The pixel positions of the cells' edges: halfway between the centres as they
/// stand on the axis, so that on any scale a cell surrounds its centre.
std::vector<double> edge_pixels(const std::vector<double>& centers, const Scale& scale) {
    if (centers.size() > 1 && scale.kind() != ScaleKind::Linear &&
        scale.kind() != ScaleKind::DateTime) {
        std::vector<double> at(centers.size());
        for (std::size_t i = 0; i < centers.size(); ++i) at[i] = scale.map(centers[i]);
        return cell_edges(at);
    }
    std::vector<double> edges = cell_edges(centers);
    if (is_log(scale.kind())) std::tie(edges.front(), edges.back()) = log_edges(centers);
    for (double& edge : edges) edge = scale.map(edge);
    return edges;
}

Extent grid_extent(const std::vector<double>& x, const std::vector<double>& y) {
    Extent extent;
    if (x.empty() || y.empty()) return extent;
    const std::vector<double> xe = cell_edges(x);
    const std::vector<double> ye = cell_edges(y);
    extent.include(xe.front(), ye.front());
    extent.include(xe.back(), ye.back());
    return extent;
}

Extent grid_log_extent(const std::vector<double>& x, const std::vector<double>& y) {
    Extent extent;
    if (x.empty() || y.empty()) return extent;
    const auto [x_lo, x_hi] = log_edges(x);
    const auto [y_lo, y_hi] = log_edges(y);
    extent.include(x_lo, y_lo);
    extent.include(x_hi, y_hi);
    return extent;
}

std::pair<double, double> finite_range(std::span<const double> values) {
    double lo = 0.0, hi = 1.0;
    bool valid = false;
    for (double value : values) {
        if (!std::isfinite(value)) continue;
        if (!valid) {
            lo = hi = value;
            valid = true;
        } else {
            lo = std::min(lo, value);
            hi = std::max(hi, value);
        }
    }
    if (!valid) return {0.0, 1.0};
    return detail::widened_when_constant(lo, hi);
}

Extent finite_xy_extent(std::span<const double> x, std::span<const double> y) {
    Extent extent;
    for (std::size_t i = 0; i < std::min(x.size(), y.size()); ++i) {
        if (std::isfinite(x[i]) && std::isfinite(y[i])) extent.include(x[i], y[i]);
    }
    if (extent.valid) {
        std::tie(extent.x_lo, extent.x_hi) =
            detail::widened_when_constant(extent.x_lo, extent.x_hi);
        std::tie(extent.y_lo, extent.y_hi) =
            detail::widened_when_constant(extent.y_lo, extent.y_hi);
    }
    return extent;
}

double normalized_between(double value, double lo, double hi) {
    return hi > lo ? (value - lo) / (hi - lo) : 0.5;
}

double interpolate_between(double lo, double hi, double fraction) {
    return (1.0 - fraction) * lo + fraction * hi;
}

std::pair<double, double> sample_statistics(std::span<const double> values,
                                            const char* what) {
    if (values.size() < 2)
        throw Error(cworks::validation_failed(std::string(what) +
            " needs at least two finite values"));
    double mean = 0.0;
    std::size_t count = 0;
    for (double value : values) {
        ++count;
        const double weight = 1.0 / static_cast<double>(count);
        // Weighted form avoids the potentially overflowing (value - mean)
        // used by the conventional online update.
        mean = mean * (1.0 - weight) + value * weight;
    }
    // cworks::hypot, not libm's: this one is correctly rounded by
    // construction (it settles its last bit with exact integer arithmetic on
    // x²+y²), where the platform's is quality-of-implementation and was
    // measured misrounded on 13.7% of the arguments this library gives it —
    // the largest value discrepancy of any function in it. The standard
    // deviation built here sets error-bar and control-limit geometry.
    double half_norm = 0.0;
    for (double value : values)
        half_norm = ckplots::math::hypot(half_norm, value / 2.0 - mean / 2.0);
    const double sd = half_norm *
                      (2.0 / std::sqrt(static_cast<double>(values.size() - 1)));
    if (!std::isfinite(mean) || !std::isfinite(sd))
        throw Error(cworks::validation_failed(std::string(what) +
            ": sample statistics exceed the finite double range"));
    return {mean, sd};
}

/// Peter J. Acklam's deterministic inverse-normal approximation.
///
/// The two tail branches take a logarithm, and it is cworks::log rather than
/// libm's for the usual reason: the rational approximation around it is a
/// fixed sequence of IEEE operations and reproduces exactly, so libm would
/// have been the one step in the function that a different platform is free
/// to round differently. Only probabilities outside [0.02425, 0.97575] reach
/// it, which on a Q-Q plot is a few points of the sample.
double inverse_normal(double p) {
    if (!(p > 0.0 && p < 1.0))
        throw Error(cworks::validation_failed(
            "Q-Q plot: probability must be strictly between zero and one"));
    constexpr std::array<double, 6> a{
        -3.969683028665376e+01, 2.209460984245205e+02, -2.759285104469687e+02,
        1.383577518672690e+02, -3.066479806614716e+01, 2.506628277459239e+00};
    constexpr std::array<double, 5> b{
        -5.447609879822406e+01, 1.615858368580409e+02, -1.556989798598866e+02,
        6.680131188771972e+01, -1.328068155288572e+01};
    constexpr std::array<double, 6> c{
        -7.784894002430293e-03, -3.223964580411365e-01, -2.400758277161838e+00,
        -2.549732539343734e+00, 4.374664141464968e+00, 2.938163982698783e+00};
    constexpr std::array<double, 4> d{
        7.784695709041462e-03, 3.224671290700398e-01, 2.445134137142996e+00,
        3.754408661907416e+00};
    constexpr double low = 0.02425;
    constexpr double high = 1.0 - low;
    if (p < low) {
        const double q = std::sqrt(-2.0 * ckplots::math::log(p));
        return (((((c[0] * q + c[1]) * q + c[2]) * q + c[3]) * q + c[4]) * q + c[5]) /
               ((((d[0] * q + d[1]) * q + d[2]) * q + d[3]) * q + 1.0);
    }
    if (p > high) {
        const double q = std::sqrt(-2.0 * ckplots::math::log(1.0 - p));
        return -(((((c[0] * q + c[1]) * q + c[2]) * q + c[3]) * q + c[4]) * q + c[5]) /
               ((((d[0] * q + d[1]) * q + d[2]) * q + d[3]) * q + 1.0);
    }
    const double q = p - 0.5;
    const double r = q * q;
    return (((((a[0] * r + a[1]) * r + a[2]) * r + a[3]) * r + a[4]) * r + a[5]) * q /
           (((((b[0] * r + b[1]) * r + b[2]) * r + b[3]) * r + b[4]) * r + 1.0);
}

/// How many pixels one data unit covers at `value`, with the sign of the
/// direction: negative where the scale runs down the canvas.
double pixels_per_unit(const Scale& scale, double value) {
    const double span = scale.domain_hi() - scale.domain_lo();
    if (scale.kind() == ScaleKind::Linear || scale.kind() == ScaleKind::DateTime)
        return span != 0.0 ? (scale.pixel_hi() - scale.pixel_lo()) / span : 0.0;
    // Any other scale stretches from place to place, so the slope of the
    // mapping is taken beside the value, on a step small against the distance
    // the scale changes over: the value itself, which on a logarithmic scale
    // also never steps over zero, or the linear part of a symlog scale.
    double reach = value != 0.0 ? std::abs(value) : std::abs(span);
    if (scale.kind() == ScaleKind::Symlog)
        reach = std::max(std::abs(value), scale.linthresh());
    const double step = 1e-6 * reach;
    if (!(step > 0.0)) return 0.0;
    return (scale.map(value + step) - scale.map(value - step)) / (2.0 * step);
}

using detail::Arrow;

/// The arrows of a vector field on two scales.
std::vector<Arrow> arrows_on(const Scale& sx, const Scale& sy, std::span<const double> x,
                             std::span<const double> y, std::span<const double> u,
                             std::span<const double> v) {
    std::vector<Arrow> arrows;
    arrows.reserve(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) {
        const double size = ckplots::math::hypot(u[i], v[i]);
        const Point at{sx.map(x[i]), sy.map(y[i])};
        if (!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(size) || !(size > 0.0))
            continue;
        // The direction of the vector, not the vector: its size may be far
        // from that of the axes.
        const double dx = u[i] / size * pixels_per_unit(sx, x[i]);
        const double dy = v[i] / size * pixels_per_unit(sy, y[i]);
        const double length = ckplots::math::hypot(dx, dy);
        if (!std::isfinite(length) || !(length > 0.0)) continue;
        arrows.push_back({at, dx / length, dy / length, size});
    }
    return arrows;
}

/// The distance between neighbouring samples at the pixel positions (x, y).
double sample_distance(std::vector<double> x, std::vector<double> y) {
    struct Line {
        std::size_t count = 0;  ///< distinct positions
        double span = 0.0;      ///< from the first to the last
        double gap = 0.0;       ///< the smallest between two of them
    };
    const auto measure = [](std::vector<double>& at) {
        std::sort(at.begin(), at.end());
        Line line{1, at.back() - at.front(), 0.0};
        double last = at.front();
        for (const double position : at) {
            if (position - last < 1e-6) continue; // the same row or column
            line.gap = line.count == 1 ? position - last : std::min(line.gap, position - last);
            last = position;
            ++line.count;
        }
        return line;
    };
    const std::size_t samples = x.size();
    const Line columns = measure(x);
    const Line rows = measure(y);
    constexpr double kAlone = 30.0; // nothing to measure a single sample by
    if (columns.count == 1 && rows.count == 1) return kAlone;
    if (columns.count == 1) return rows.gap;
    if (rows.count == 1) return columns.gap;
    // On a grid, even one with holes, few rows and columns hold all samples.
    // Scattered samples have a row and a column each, and the smallest gap
    // between those says nothing about how far apart the samples are: they
    // get the spacing of a square grid of their number over the same area.
    if (columns.count * rows.count <= 4 * samples) return std::min(columns.gap, rows.gap);
    return std::sqrt(columns.span * rows.span) /
           std::max(1.0, std::sqrt(static_cast<double>(samples)) - 1.0);
}

template <class T, class... Args>
T& emplace_scientific(Axes& axes, Args&&... args) {
    auto owned = std::make_unique<T>(std::forward<Args>(args)...);
    T& result = *owned;
    axes.add_series(std::move(owned));
    return result;
}

} // namespace

// -- SpectrogramSeries -------------------------------------------------------

SpectrogramSeries::SpectrogramSeries(std::span<const double> x, std::span<const double> y,
                                     std::span<const double> values, std::size_t rows,
                                     std::size_t cols) {
    set_data(x, y, values, rows, cols);
}

SpectrogramSeries& SpectrogramSeries::set_data(std::span<const double> x,
                                                std::span<const double> y,
                                                std::span<const double> values,
                                                std::size_t rows, std::size_t cols) {
    require_grid(x, y, values.size(), rows, cols, "spectrogram");
    detail::check_drawable(values, "spectrogram");
    x_.assign(x.begin(), x.end());
    y_.assign(y.begin(), y.end());
    values_.assign(values.begin(), values.end());
    rows_ = rows;
    cols_ = cols;
    return *this;
}

SpectrogramSeries& SpectrogramSeries::colormap(Colormap map) {
    color_scale_.colormap = map;
    return *this;
}
SpectrogramSeries& SpectrogramSeries::color_range(double minimum, double maximum) {
    if (!(maximum > minimum)) throw Error(cworks::validation_failed(
        "spectrogram: color range maximum must exceed minimum"));
    color_scale_.minimum = minimum;
    color_scale_.maximum = maximum;
    return *this;
}
SpectrogramSeries& SpectrogramSeries::color_midpoint(double midpoint) {
    color_scale_.midpoint = midpoint;
    return *this;
}
SpectrogramSeries& SpectrogramSeries::reverse_colormap(bool value) {
    color_scale_.reverse = value;
    return *this;
}
SpectrogramSeries& SpectrogramSeries::missing_color(Color color) {
    color_scale_.missing = color;
    return *this;
}
SpectrogramSeries& SpectrogramSeries::colorbar(bool value) {
    colorbar_ = value;
    return *this;
}

std::pair<double, double> SpectrogramSeries::colorbar_value_range() const {
    return finite_range(values_);
}

Extent SpectrogramSeries::extent() const { return grid_extent(x_, y_); }

Extent SpectrogramSeries::log_extent() const { return grid_log_extent(x_, y_); }

void SpectrogramSeries::build_geometry(const detail::GeomContext& ctx,
                                       std::vector<SceneItem>& out) const {
    if (x_.empty() || y_.empty() || rows_ == 0 || cols_ == 0) return;
    const std::vector<double> xe = edge_pixels(x_, ctx.x);
    const std::vector<double> ye = edge_pixels(y_, ctx.y);
    const auto [lo, hi] = finite_range(values_);
    for (std::size_t row = 0; row < rows_; ++row) {
        for (std::size_t col = 0; col < cols_; ++col) {
            const double x0 = xe[col], x1 = xe[col + 1];
            const double y0 = ye[row], y1 = ye[row + 1];
            ShapeStyle style;
            style.fill = color_scale_.color(values_[row * cols_ + col], lo, hi);
            out.emplace_back(std::in_place_type<RectItem>, RectItem{{std::min(x0, x1), std::min(y0, y1), std::abs(x1 - x0),
                                    std::abs(y1 - y0)},
                                   style});
        }
    }
}

// -- ColorGridSeries ---------------------------------------------------------

ColorGridSeries::ColorGridSeries(std::span<const double> x, std::span<const double> y,
                                 std::span<const Color> colors, std::size_t rows,
                                 std::size_t cols) {
    set_data(x, y, colors, rows, cols);
}

ColorGridSeries& ColorGridSeries::set_data(std::span<const double> x, std::span<const double> y,
                                           std::span<const Color> colors, std::size_t rows,
                                           std::size_t cols) {
    require_grid(x, y, colors.size(), rows, cols, "color grid");
    x_.assign(x.begin(), x.end());
    y_.assign(y.begin(), y.end());
    colors_.assign(colors.begin(), colors.end());
    rows_ = rows;
    cols_ = cols;
    return *this;
}

Extent ColorGridSeries::extent() const { return grid_extent(x_, y_); }

Extent ColorGridSeries::log_extent() const { return grid_log_extent(x_, y_); }

void ColorGridSeries::build_geometry(const detail::GeomContext& ctx,
                                     std::vector<SceneItem>& out) const {
    if (x_.empty() || y_.empty()) return;
    const std::vector<double> xe = edge_pixels(x_, ctx.x);
    const std::vector<double> ye = edge_pixels(y_, ctx.y);
    const auto color_at = [&](std::size_t row, std::size_t col) -> const Color& {
        return colors_[row * cols_ + col];
    };
    const auto opaque = [&](std::size_t row, std::size_t col) {
        return color_at(row, col).a >= 1.0;
    };
    // Where an edge falls between two pixels, two abutting cells each cover a
    // part of the pixel and the background shows through the rest. A cell
    // therefore reaches a pixel under each neighbour drawn after it, which
    // then paints its own edge over solid colour. Only opaque cells can do
    // this: a translucent neighbour would show the overlap.
    constexpr double kOverlap = 1.0;
    for (std::size_t row = 0; row < rows_; ++row) {
        for (std::size_t col = 0; col < cols_; ++col) {
            const Color& color = color_at(row, col);
            if (!(color.a > 0.0)) continue;
            const double x0 = xe[col], x1 = xe[col + 1];
            const double y0 = ye[row], y1 = ye[row + 1];
            RectF rect{std::min(x0, x1), std::min(y0, y1), std::abs(x1 - x0), std::abs(y1 - y0)};
            const bool beside = col + 1 < cols_ && opaque(row, col) && opaque(row, col + 1);
            const bool beyond = row + 1 < rows_ && opaque(row, col) && opaque(row + 1, col);
            if (beside) {
                if (x1 < x0) rect.x -= kOverlap;
                rect.w += kOverlap;
            }
            // Reaching in both directions also covers the corner of the cell
            // diagonally across, so that one has to be there too.
            if (beyond && (!beside || opaque(row + 1, col + 1))) {
                if (y1 < y0) rect.y -= kOverlap;
                rect.h += kOverlap;
            }
            ShapeStyle style;
            style.fill = color;
            out.emplace_back(std::in_place_type<RectItem>, RectItem{rect, style});
        }
    }
}

// -- QuiverSeries ------------------------------------------------------------

QuiverSeries::QuiverSeries(std::span<const double> x, std::span<const double> y,
                           std::span<const double> u, std::span<const double> v) {
    set_data(x, y, u, v);
}

QuiverSeries& QuiverSeries::set_data(std::span<const double> x, std::span<const double> y,
                                     std::span<const double> u, std::span<const double> v) {
    if (y.size() != x.size() || u.size() != x.size() || v.size() != x.size())
        throw Error(cworks::validation_failed(
            "quiver: x, y, u and v must have the same length (got " + std::to_string(x.size()) +
            "/" + std::to_string(y.size()) + "/" + std::to_string(u.size()) + "/" +
            std::to_string(v.size()) + ")"));
    for (const std::span<const double> values : {x, y, u, v})
        detail::check_drawable(values, "quiver");
    x_.assign(x.begin(), x.end());
    y_.assign(y.begin(), y.end());
    u_.assign(u.begin(), u.end());
    v_.assign(v.begin(), v.end());
    missing_ = MissingPolicy::Drop;
    return *this;
}

QuiverSeries& QuiverSeries::uniform_length(bool value) {
    uniform_ = value;
    return *this;
}

QuiverSeries& QuiverSeries::max_length(double pixels) {
    if (!std::isfinite(pixels) || pixels < 0.0)
        throw Error(cworks::validation_failed("quiver: max_length must be zero or positive"));
    max_length_ = pixels;
    return *this;
}

QuiverSeries& QuiverSeries::relative_length(double fraction) {
    if (!std::isfinite(fraction) || !(fraction > 0.0))
        throw Error(cworks::validation_failed("quiver: relative_length must be positive"));
    relative_length_ = fraction;
    max_length_ = 0.0;
    return *this;
}

QuiverSeries& QuiverSeries::heads(bool value) {
    heads_ = value;
    return *this;
}

Extent QuiverSeries::extent() const {
    Extent extent;
    for (std::size_t i = 0; i < x_.size(); ++i)
        if (std::isfinite(x_[i]) && std::isfinite(y_[i])) extent.include(x_[i], y_[i]);
    return extent;
}

detail::ColumnMarks QuiverSeries::end_marks(const Scale& x, const Scale& y, bool on_y) const {
    detail::ColumnMarks marks;
    const std::vector<Arrow> arrows = arrows_on(x, y, x_, y_, u_, v_);
    if (arrows.empty()) return marks;
    const auto along = [on_y](const Arrow& arrow) { return on_y ? arrow.at.y : arrow.at.x; };
    marks.any = true;
    marks.yields_to_range = true;
    marks.first = marks.last = along(arrows.front());
    for (const Arrow& arrow : arrows) {
        marks.first = std::min(marks.first, along(arrow));
        marks.last = std::max(marks.last, along(arrow));
    }
    marks.half_width = longest_arrow(arrows) / 2.0;
    return marks;
}

double QuiverSeries::longest_arrow(const std::vector<detail::Arrow>& arrows) const {
    if (max_length_ > 0.0) return max_length_;
    std::vector<double> columns, rows;
    for (const detail::Arrow& arrow : arrows) {
        columns.push_back(arrow.at.x);
        rows.push_back(arrow.at.y);
    }
    return relative_length_ * sample_distance(std::move(columns), std::move(rows));
}

void QuiverSeries::build_geometry(const detail::GeomContext& ctx,
                                  std::vector<SceneItem>& out) const {
    if (missing_ == MissingPolicy::Error)
        for (std::size_t i = 0; i < x_.size(); ++i)
            if (!std::isfinite(x_[i]) || !std::isfinite(y_[i]) || !std::isfinite(u_[i]) ||
                !std::isfinite(v_[i]))
                throw Error(cworks::validation_failed("quiver contains a missing value at index " +
                                                      std::to_string(i)));
    detail::reject_unsupported_interpolate(missing_, "quiver");
    const std::vector<Arrow> arrows = arrows_on(ctx.x, ctx.y, x_, y_, u_, v_);
    if (arrows.empty()) return;
    double largest = 0.0;
    for (const Arrow& arrow : arrows) largest = std::max(largest, arrow.size);
    const double longest = longest_arrow(arrows);

    constexpr double kShortest = 2.0;
    PathItem shafts;
    shafts.style.stroke = ctx.color;
    shafts.style.stroke_width = ctx.stroke_width;
    shafts.style.cap = LineCap::Round;
    shafts.style.join = LineJoin::Round;
    PathItem heads;
    heads.style.fill = ctx.color;
    for (const Arrow& arrow : arrows) {
        const double length = uniform_ ? longest : longest * (arrow.size / largest);
        if (length < kShortest) continue;
        const Point tail{arrow.at.x - 0.5 * length * arrow.ux, arrow.at.y - 0.5 * length * arrow.uy};
        const Point tip{arrow.at.x + 0.5 * length * arrow.ux, arrow.at.y + 0.5 * length * arrow.uy};
        if (!heads_) {
            shafts.move_to(tail).line_to(tip);
            continue;
        }
        const double head = std::min(5.0, 0.35 * length);
        const double half_width = 0.55 * head;
        const Point base{tip.x - head * arrow.ux, tip.y - head * arrow.uy};
        // The shaft ends under the head: its round end would blunt the tip.
        shafts.move_to(tail).line_to(base);
        heads.move_to(tip)
            .line_to({base.x - half_width * arrow.uy, base.y + half_width * arrow.ux})
            .line_to({base.x + half_width * arrow.uy, base.y - half_width * arrow.ux})
            .close();
    }
    if (!shafts.subpaths.empty()) out.emplace_back(std::in_place_type<PathItem>, std::move(shafts));
    if (!heads.subpaths.empty()) out.emplace_back(std::in_place_type<PathItem>, std::move(heads));
}

// -- HexbinSeries ------------------------------------------------------------

HexbinSeries::HexbinSeries(std::span<const double> x, std::span<const double> y, int bins) {
    set_data(x, y);
    this->bins(bins);
}

HexbinSeries& HexbinSeries::set_data(std::span<const double> x,
                                     std::span<const double> y) {
    if (x.size() != y.size())
        throw Error(cworks::validation_failed("hexbin: x and y must have the same length"));
    detail::check_drawable(x, "hexbin");
    detail::check_drawable(y, "hexbin");
    x_.assign(x.begin(), x.end());
    y_.assign(y.begin(), y.end());
    missing_ = MissingPolicy::Drop;
    return *this;
}

HexbinSeries& HexbinSeries::bins(int count) {
    if (count < 2 || count > 1000) throw Error(cworks::validation_failed(
        "hexbin: bins must be between 2 and 1000"));
    bins_ = count;
    return *this;
}
HexbinSeries& HexbinSeries::min_count(std::size_t count) {
    if (count == 0) throw Error(cworks::validation_failed("hexbin: min_count must be positive"));
    min_count_ = count;
    return *this;
}
HexbinSeries& HexbinSeries::colormap(Colormap map) {
    color_scale_.colormap = map;
    return *this;
}
HexbinSeries& HexbinSeries::color_range(double minimum, double maximum) {
    if (!(maximum > minimum)) throw Error(cworks::validation_failed(
        "hexbin: color range maximum must exceed minimum"));
    color_scale_.minimum = minimum;
    color_scale_.maximum = maximum;
    return *this;
}
HexbinSeries& HexbinSeries::color_midpoint(double midpoint) {
    color_scale_.midpoint = midpoint;
    return *this;
}
HexbinSeries& HexbinSeries::reverse_colormap(bool value) {
    color_scale_.reverse = value;
    return *this;
}
HexbinSeries& HexbinSeries::missing_color(Color color) {
    color_scale_.missing = color;
    return *this;
}
HexbinSeries& HexbinSeries::colorbar(bool value) {
    colorbar_ = value;
    return *this;
}

std::vector<HexBin> HexbinSeries::resolved_bins() const {
    const Extent raw = finite_xy_extent(x_, y_);
    if (!raw.valid) return {};
    const double size = 1.0 / (kSqrt3 * static_cast<double>(bins_));
    std::map<std::pair<int, int>, std::size_t> counts;
    for (std::size_t i = 0; i < x_.size(); ++i) {
        if (!std::isfinite(x_[i]) || !std::isfinite(y_[i])) {
            if (missing_ == MissingPolicy::Error)
                throw Error(cworks::validation_failed("hexbin contains a missing value at index " +
                    std::to_string(i)));
            detail::reject_unsupported_interpolate(missing_, "hexbin");
            continue;
        }
        const double nx = normalized_between(x_[i], raw.x_lo, raw.x_hi);
        const double ny = normalized_between(y_[i], raw.y_lo, raw.y_hi);
        const double qf = (kSqrt3 / 3.0 * nx - ny / 3.0) / size;
        const double rf = (2.0 / 3.0 * ny) / size;
        const double xf = qf, zf = rf, yf = -xf - zf;
        int rx = static_cast<int>(std::llround(xf));
        int ry = static_cast<int>(std::llround(yf));
        int rz = static_cast<int>(std::llround(zf));
        const double dx = std::abs(rx - xf), dy = std::abs(ry - yf), dz = std::abs(rz - zf);
        if (dx > dy && dx > dz) rx = -ry - rz;
        else if (dy > dz) ry = -rx - rz;
        else rz = -rx - ry;
        ++counts[{rx, rz}];
    }
    std::vector<HexBin> result;
    for (const auto& [cell, count] : counts) {
        if (count < min_count_) continue;
        const double nx = size * kSqrt3 * (cell.first + cell.second / 2.0);
        const double ny = size * 1.5 * cell.second;
        result.push_back({interpolate_between(raw.x_lo, raw.x_hi, nx),
                          interpolate_between(raw.y_lo, raw.y_hi, ny), count});
    }
    return result;
}

std::pair<double, double> HexbinSeries::colorbar_value_range() const {
    std::size_t maximum = 1;
    for (const HexBin& bin : resolved_bins()) maximum = std::max(maximum, bin.count);
    return {0.0, static_cast<double>(maximum)};
}

Extent HexbinSeries::extent() const {
    Extent extent = finite_xy_extent(x_, y_);
    if (!extent.valid) return extent;
    const auto pad = [&](double& lo, double& hi) {
        const double amount = (hi - lo) * 0.7 / bins_;
        lo -= amount;
        hi += amount;
    };
    pad(extent.x_lo, extent.x_hi);
    pad(extent.y_lo, extent.y_hi);
    return extent;
}

void HexbinSeries::build_geometry(const detail::GeomContext& ctx,
                                  std::vector<SceneItem>& out) const {
    const Extent raw = finite_xy_extent(x_, y_);
    if (!raw.valid) return;
    const double size = 1.0 / (kSqrt3 * static_cast<double>(bins_));
    const auto bins = resolved_bins();
    const auto [lo, hi] = colorbar_value_range();
    for (const HexBin& bin : bins) {
        const double cx = normalized_between(bin.x, raw.x_lo, raw.x_hi);
        const double cy = normalized_between(bin.y, raw.y_lo, raw.y_hi);
        PolygonItem item;
        item.points.reserve(6);
        for (int i = 0; i < 6; ++i) {
            // 30, 90, 150, 210, 270, 330 degrees: in degrees the two
            // vertical vertices come out with an exactly zero x offset, so
            // the hexagons of a bin grid tile without a sub-ulp seam.
            double sine = 0.0;
            double cosine = 0.0;
            ckplots::math::sincos_deg(30.0 + i * 60.0, sine, cosine);
            const double nx = cx + size * cosine;
            const double ny = cy + size * sine;
            item.points.push_back(
                {ctx.x.map(interpolate_between(raw.x_lo, raw.x_hi, nx)),
                 ctx.y.map(interpolate_between(raw.y_lo, raw.y_hi, ny))});
        }
        const Color color = color_scale_.color(static_cast<double>(bin.count), lo, hi);
        item.style.fill = color;
        item.style.stroke = ctx.theme.plot_background;
        item.style.stroke_width = 0.45;
        out.emplace_back(std::in_place_type<PolygonItem>, std::move(item));
    }
}

// -- QQSeries ----------------------------------------------------------------

QQSeries::QQSeries(std::span<const double> values) { set_data(values); }

QQSeries& QQSeries::set_data(std::span<const double> values) {
    detail::check_drawable(values, "Q-Q plot");
    std::vector<double> samples;
    for (double value : values)
        if (std::isfinite(value)) samples.push_back(value);
    if (samples.size() < 2) throw Error(cworks::validation_failed(
        "Q-Q plot needs at least two finite values"));
    std::sort(samples.begin(), samples.end());
    std::vector<double> theoretical(samples.size());
    const double n = static_cast<double>(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        // Blom plotting positions: (rank - 3/8) / (n + 1/4), rank=i+1.
        const double p = (static_cast<double>(i) + 0.625) / (n + 0.25);
        theoretical[i] = inverse_normal(p);
    }
    const auto [mean, stddev] = sample_statistics(samples, "Q-Q plot");
    samples_ = std::move(samples);
    theoretical_ = std::move(theoretical);
    mean_ = mean;
    stddev_ = stddev;
    return *this;
}

QQSeries& QQSeries::marker_size(double size) {
    if (!(size > 0.0)) throw Error(cworks::validation_failed(
        "Q-Q plot: marker size must be positive"));
    marker_size_ = size;
    return *this;
}
QQSeries& QQSeries::reference(bool value) {
    reference_ = value;
    return *this;
}

Extent QQSeries::extent() const {
    Extent extent;
    for (std::size_t i = 0; i < samples_.size(); ++i)
        extent.include(theoretical_[i], samples_[i]);
    if (reference_ && !theoretical_.empty()) {
        extent.include(theoretical_.front(), mean_ + stddev_ * theoretical_.front());
        extent.include(theoretical_.back(), mean_ + stddev_ * theoretical_.back());
    }
    return extent;
}

void QQSeries::build_geometry(const detail::GeomContext& ctx,
                              std::vector<SceneItem>& out) const {
    if (reference_ && !theoretical_.empty()) {
        ShapeStyle style;
        style.stroke = ctx.color.with_alpha(0.72);
        style.stroke_width = std::max(1.0, ctx.stroke_width * 0.8);
        style.dash = DashPattern{{5.0, 3.0}};
        out.emplace_back(std::in_place_type<LineItem>, LineItem{{ctx.x.map(theoretical_.front()),
                                ctx.y.map(mean_ + stddev_ * theoretical_.front())},
                               {ctx.x.map(theoretical_.back()),
                                ctx.y.map(mean_ + stddev_ * theoretical_.back())},
                               style});
    }
    ShapeStyle point;
    point.fill = ctx.color;
    for (std::size_t i = 0; i < samples_.size(); ++i)
        out.emplace_back(std::in_place_type<CircleItem>, CircleItem{{ctx.x.map(theoretical_[i]), ctx.y.map(samples_[i])},
                                 marker_size_, point});
}

// -- WindRoseSeries ----------------------------------------------------------

WindRoseSeries::WindRoseSeries(std::span<const double> theta,
                               std::span<const double> weights, int bins) {
    set_data(theta, weights);
    this->bins(bins);
}

WindRoseSeries& WindRoseSeries::set_data(std::span<const double> theta,
                                         std::span<const double> weights) {
    if (!weights.empty() && weights.size() != theta.size())
        throw Error(cworks::validation_failed(
            "wind rose: weights must be empty or match theta length"));
    detail::check_drawable(theta, "wind rose");
    detail::check_drawable(weights, "wind rose");
    for (std::size_t i = 0; i < weights.size(); ++i) {
        if (std::isfinite(weights[i]) && weights[i] < 0.0)
            throw Error(cworks::validation_failed("wind rose: weights must be non-negative"));
    }
    detail::check_drawable(theta, "wind rose");
    detail::check_drawable(weights, "wind rose");
    theta_.assign(theta.begin(), theta.end());
    weights_.assign(weights.begin(), weights.end());
    return *this;
}
WindRoseSeries& WindRoseSeries::bins(int count) {
    if (count < 4 || count > 360) throw Error(cworks::validation_failed(
        "wind rose: bins must be between 4 and 360"));
    bins_ = count;
    return *this;
}
WindRoseSeries& WindRoseSeries::degrees(bool value) {
    degrees_ = value;
    return *this;
}
WindRoseSeries& WindRoseSeries::fill_alpha(double alpha) {
    if (!(alpha >= 0.0 && alpha <= 1.0))
        throw Error(cworks::validation_failed(
            "wind rose: fill alpha must be between zero and one"));
    fill_alpha_ = alpha;
    return *this;
}
WindRoseSeries& WindRoseSeries::range(double minimum, double maximum) {
    if (minimum != 0.0 || !std::isfinite(maximum) || !(maximum > 0.0))
        throw Error(cworks::validation_failed(
            "wind rose: range must be [0, finite positive maximum]"));
    range_ = std::pair<double, double>{minimum, maximum};
    return *this;
}

std::vector<WindRoseBin> WindRoseSeries::resolved_bins() const {
    std::vector<double> totals(static_cast<std::size_t>(bins_), 0.0);
    // Bin edges in DEGREES. 360/n is exact for every bin count a wind rose
    // uses (4, 8, 12, 16, 32), so the sector boundaries of a 16-bin rose
    // are exactly 22.5 degrees apart and its north/east/south/west edges
    // land exactly on the axes. 2*pi/n could promise none of that.
    const double width = 360.0 / static_cast<double>(bins_);
    for (std::size_t i = 0; i < theta_.size(); ++i) {
        if (!std::isfinite(theta_[i]) || (!weights_.empty() && !std::isfinite(weights_[i]))) {
            if (missing_ == MissingPolicy::Error)
                throw Error(cworks::validation_failed("wind rose contains a missing value at index "
                    + std::to_string(i)));
            detail::reject_unsupported_interpolate(missing_, "wind rose");
            continue;
        }
        double angle = degrees_ ? theta_[i] : theta_[i] * 180.0 / kPi;
        angle = std::fmod(angle, 360.0);
        if (angle < 0.0) angle += 360.0;
        std::size_t bin = static_cast<std::size_t>(std::floor(angle / width));
        if (bin >= totals.size()) bin = 0;
        totals[bin] += weights_.empty() ? 1.0 : weights_[i];
    }
    std::vector<WindRoseBin> result;
    result.reserve(totals.size());
    for (std::size_t i = 0; i < totals.size(); ++i)
        result.push_back({i * width, (i + 1) * width, totals[i]});
    return result;
}

Extent WindRoseSeries::extent() const {
    Extent extent;
    double maximum = 0.0;
    for (const WindRoseBin& bin : resolved_bins()) maximum = std::max(maximum, bin.value);
    extent.include(0.0, 0.0);
    extent.include(360.0, maximum > 0.0 ? maximum : 1.0);
    return extent;
}

void WindRoseSeries::build_geometry(const detail::GeomContext& ctx,
                                    std::vector<SceneItem>& out) const {
    for (const WindRoseBin& bin : resolved_bins()) {
        if (!(bin.value > 0.0)) continue;
        const double radius = std::clamp(ctx.y.map(bin.value), 0.0,
                                         ctx.polar_radius);
        const int steps = std::max(
            2, static_cast<int>(std::ceil((bin.angle_end - bin.angle_start) / 5.0)));
        PolygonItem item;
        item.points.push_back(ctx.polar_center);
        for (int i = 0; i <= steps; ++i) {
            const double t = static_cast<double>(i) / steps;
            const double angle = bin.angle_start + (bin.angle_end - bin.angle_start) * t;
            double sine = 0.0;
            double cosine = 0.0;
            ckplots::math::sincos_deg(angle, sine, cosine);
            item.points.push_back({ctx.polar_center.x + radius * cosine,
                                   ctx.polar_center.y - radius * sine});
        }
        Color fill = ctx.color;
        fill.a = fill_alpha_;
        item.style.fill = fill;
        item.style.stroke = ctx.color;
        item.style.stroke_width = std::max(0.7, ctx.stroke_width * 0.65);
        out.emplace_back(std::in_place_type<PolygonItem>, std::move(item));
    }
}

// -- Axes factories ----------------------------------------------------------

SpectrogramSeries& Axes::spectrogram(std::span<const double> x,
                                     std::span<const double> y,
                                     std::span<const double> values,
                                     std::size_t rows, std::size_t cols) {
    return emplace_scientific<SpectrogramSeries>(*this, x, y, values, rows, cols);
}

SpectrogramSeries& Axes::spectrogram(std::initializer_list<double> x,
                                     std::initializer_list<double> y,
                                     std::initializer_list<double> values,
                                     std::size_t rows, std::size_t cols) {
    const std::vector<double> vx(x), vy(y), vv(values);
    return spectrogram(vx, vy, vv, rows, cols);
}

ColorGridSeries& Axes::color_grid(std::span<const double> x, std::span<const double> y,
                                  std::span<const Color> colors, std::size_t rows,
                                  std::size_t cols) {
    return emplace_scientific<ColorGridSeries>(*this, x, y, colors, rows, cols);
}

QuiverSeries& Axes::quiver(std::span<const double> x, std::span<const double> y,
                           std::span<const double> u, std::span<const double> v) {
    return emplace_scientific<QuiverSeries>(*this, x, y, u, v);
}

HexbinSeries& Axes::hexbin(std::span<const double> x, std::span<const double> y, int bins) {
    return emplace_scientific<HexbinSeries>(*this, x, y, bins);
}

HexbinSeries& Axes::hexbin(std::initializer_list<double> x,
                           std::initializer_list<double> y, int bins) {
    const std::vector<double> vx(x), vy(y);
    return hexbin(vx, vy, bins);
}

QQSeries& Axes::qqplot(std::span<const double> values) {
    return emplace_scientific<QQSeries>(*this, values);
}

QQSeries& Axes::qqplot(std::initializer_list<double> values) {
    const std::vector<double> vv(values);
    return qqplot(vv);
}

WindRoseSeries& Axes::wind_rose(std::span<const double> theta,
                                std::span<const double> weights, int bins) {
    return emplace_scientific<WindRoseSeries>(*this, theta, weights, bins);
}

WindRoseSeries& Axes::wind_rose(std::initializer_list<double> theta,
                                std::initializer_list<double> weights, int bins) {
    const std::vector<double> vt(theta), vw(weights);
    return wind_rose(vt, vw, bins);
}

Axes& Axes::pareto(std::vector<std::string> categories,
                   std::span<const double> values) {
    if (categories.size() != values.size())
        throw Error(cworks::validation_failed(
            "Pareto chart: categories and values must have the same length"));
    if (values.empty())
        throw Error(cworks::validation_failed("Pareto chart: at least one value is needed"));
    std::set<std::string> distinct;
    for (const auto& category : categories) {
        if (!distinct.insert(category).second)
            throw Error(cworks::validation_failed("Pareto chart: category names must be unique ('" +
                category + "')"));
    }
    std::vector<std::size_t> order(values.size());
    std::iota(order.begin(), order.end(), 0);
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (!std::isfinite(values[i]) || values[i] < 0.0)
            throw Error(cworks::validation_failed(
                "Pareto chart: values must be finite and non-negative"));
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return values[a] > values[b]; });
    std::vector<std::string> sorted_categories;
    std::vector<double> sorted_values;
    sorted_categories.reserve(order.size());
    sorted_values.reserve(order.size());
    for (std::size_t index : order) {
        sorted_categories.push_back(std::move(categories[index]));
        sorted_values.push_back(values[index]);
    }
    const double scale = *std::max_element(sorted_values.begin(), sorted_values.end());
    if (!(scale > 0.0)) throw Error(cworks::validation_failed(
        "Pareto chart: values must have a positive total"));
    double total = 0.0;
    for (double value : sorted_values) total += value / scale;
    std::vector<double> cumulative(sorted_values.size());
    double running = 0.0;
    for (std::size_t i = 0; i < sorted_values.size(); ++i) {
        running += sorted_values[i] / scale;
        cumulative[i] = running * 100.0 / total;
    }
    cumulative.back() = 100.0;
    bar(sorted_categories, sorted_values).label("Count");
    line(std::move(sorted_categories), cumulative)
        .label("Cumulative %")
        .marker(Marker::Circle, 2.8)
        .on_y2();
    y2_axis().range(0.0, 100.0).label("Cumulative").unit("%");
    return *this;
}

Axes& Axes::pareto(std::vector<std::string> categories,
                   std::initializer_list<double> values) {
    const std::vector<double> vv(values);
    return pareto(std::move(categories), vv);
}

Axes& Axes::control_chart(std::span<const double> x, std::span<const double> y,
                          double sigma) {
    if (x.size() != y.size())
        throw Error(cworks::validation_failed("control chart: x and y must have the same length"));
    detail::check_drawable(y, "control chart");
    if (!(sigma > 0.0) || !std::isfinite(sigma))
        throw Error(cworks::validation_failed("control chart: sigma must be finite and positive"));
    std::vector<double> finite;
    for (std::size_t i = 0; i < y.size(); ++i)
        if (std::isfinite(x[i]) && std::isfinite(y[i])) finite.push_back(y[i]);
    const auto [mean, sd] = sample_statistics(finite, "control chart");
    const double upper = mean + sigma * sd;
    const double lower = mean - sigma * sd;
    if (!std::isfinite(upper) || !std::isfinite(lower))
        throw Error(cworks::validation_failed(
            "control chart: control limits exceed the finite double range"));
    line(x, y).label("Observed").marker(Marker::Circle, 2.5);
    hline(mean, "Center line");
    hline(upper, "UCL");
    hline(lower, "LCL");
    return *this;
}

Axes& Axes::control_chart(std::initializer_list<double> x,
                          std::initializer_list<double> y, double sigma) {
    const std::vector<double> vx(x), vy(y);
    return control_chart(vx, vy, sigma);
}

} // namespace cplot
