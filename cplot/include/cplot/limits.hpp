// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Two-tier render limits (design rules): exceeding a soft bound
// produces a warning diagnostic, exceeding a hard bound is an error.
// The defaults are generous — they exist to catch runaway inputs
// (a million-point line, a hundred-gigabyte raster), not to
// constrain real charts.
//
// Resolution order, later wins:
//   1. built-in defaults (below)
//   2. a host's own configuration, read through RenderLimits::from_yaml
//   3. the chart config's top-level `limits:` block
//   4. Figure::limits() set by the host program
#pragma once

#include <cworks/limits.hpp>

namespace cplot {

/// The hard bound on the pixels of one decoded picture — the default of
/// RenderLimits::picture_pixels and of every decoder's `max_pixels`.
inline constexpr std::uint64_t kMaxPicturePixels = 100'000'000ULL;

/// The most bins one histogram can have. A bin is a bar, and even a very wide
/// picture has far fewer columns of pixels than this; a count beyond it is a
/// bin width that does not suit the data's unit.
inline constexpr std::uint64_t kMaxHistogramBins = 100'000ULL;

/// The most levels one contour plot can have. Every level is traced through the
/// whole grid, and more than a few dozen cannot be told apart.
inline constexpr std::uint64_t kMaxContourLevels = 1'000ULL;

/// The longest side of a figure in pixels, more than 25 m on paper. Marks are
/// kept within ten times this distance.
inline constexpr double kMaxFigureSide = 100'000.0;

/// Resource bounds enforced while building and rendering a figure.
struct RenderLimits {
    /// Data points in a single series. Soft: a chart past this is
    /// unreadable and SVG output huge — downsampling is the fix
    /// (LineSeries::downsample). Hard: runaway input protection.
    cworks::Limits::Bound series_points{1'000'000ULL, 50'000'000ULL};

    /// Data points across all series of the figure — catches "many
    /// series, each just under the limit".
    cworks::Limits::Bound figure_points{5'000'000ULL, 100'000'000ULL};

    /// Output pixels (width × height) of a raster render. Memory is
    /// roughly 40 bytes per output pixel (RGBA plus the 3×3
    /// supersampled canvas): the soft default (25 MP ≈ a 5000×5000
    /// PNG) warns near 1 GB, the hard default (400 MP) stops
    /// renders that would need ~16 GB.
    cworks::Limits::Bound raster_pixels{25'000'000ULL, 400'000'000ULL};

    /// Pixels of the offscreen layers a raster render holds at once. A
    /// group composited as a unit (Group, composited_as_unit) is painted
    /// into a layer over the device bounds of what it paints, inside its
    /// clip's — the whole raster only for content that reaches it or whose
    /// extent is the text layout's — at 16 bytes per pixel, and nested
    /// units hold their layers together, so this bounds the memory
    /// compositing adds rather than the nesting depth. The defaults equal
    /// raster_pixels: one full-size layer costs what the raster itself does.
    cworks::Limits::Bound raster_layer_pixels{25'000'000ULL, 400'000'000ULL};

    /// Pixels (width × height) of one picture a document points at — a PNG
    /// or JPEG on a slide or in a Writer file — checked from the picture's
    /// header before it is decoded. A decoded picture costs 4 bytes per
    /// pixel and a JPEG up to about 12 more while it decodes, so the default
    /// refuses a picture that would need well over a gigabyte. Only the hard
    /// tier applies: a picture is read whole or refused, and there is no
    /// partial result a warning could accompany, so the soft tier defaults
    /// to the same value.
    cworks::Limits::Bound picture_pixels{kMaxPicturePixels, kMaxPicturePixels};

    static RenderLimits defaults() { return {}; }

    /// Read overrides from a `limits:` mapping onto `base`:
    ///   limits:
    ///     series_points: {soft: 200000, hard: 1000000}
    ///     raster_pixels: {hard: 100000000}   # partial override is fine
    /// Unknown keys are errors (library convention). A Null node
    /// returns `base` unchanged.
    static RenderLimits from_yaml(const cworks::YamlNode& node);
    static RenderLimits from_yaml(const cworks::YamlNode& node, const RenderLimits& base);

};

} // namespace cplot
