// ckplots base — shared utilities
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The size of a bitmap a figure is rendered into, stated by whoever asks for
// the bitmap rather than by the document: a window that shows a figure at
// its own pixel size, a print at a stated width and resolution, a script
// that needs a 3000 x 2000 image. One request type for every figure engine,
// its command line and its C interface.
//
// A request is either PIXELS (width x height) or PHYSICAL (width x height in
// mm, cm, in or pt at a resolution in pixels per inch). Either dimension may
// be left out; it then follows from the figure's own proportions. A
// physical request resolves to pixels by one rule —
//
//     pixels = max(1, floor(length in inches x pixels per inch + 1/2))
//
// — and keeps its resolution, which a PNG then records. A pixel request
// may state a resolution too, for the PNG alone.
//
// When the target's proportions differ from the figure's, the FIT MODE
// decides what fills it: `contain` (the whole figure, centered, with bands of
// the document's background beside it), `cover` (the target filled, the
// figure cropped), `stretch` (each axis scaled on its own), and, for a figure
// that is a region of a plane, `extend` (the target filled by showing more
// of the plane around the document's view). Which modes an engine offers is
// the engine's to say.
//
// The figure is always COMPUTED at the target's own pixel grid: an engine
// never renders at the document's size and resamples.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cworks {

enum class FitMode : std::uint8_t { Contain, Cover, Stretch, Extend };

/// "contain", "cover", "stretch", "extend".
std::string_view fit_name(FitMode fit) noexcept;
/// The mode `name` names, or nothing.
std::optional<FitMode> fit_from_name(std::string_view name) noexcept;

enum class LengthUnit : std::uint8_t { Mm, Cm, In, Pt };

/// "mm", "cm", "in", "pt".
std::string_view unit_name(LengthUnit unit) noexcept;
/// Inches per unit: 1/25.4, 1/2.54, 1, 1/72.
double inches_per(LengthUnit unit) noexcept;

/// The most pixels along one side of a requested bitmap.
inline constexpr std::uint32_t kMaxOutputSide = 1048576;

struct OutputSize {
    enum class Kind : std::uint8_t { Pixels, Physical };
    Kind kind = Kind::Pixels;
    /// Pixels (whole numbers) or lengths in `unit`; empty: from the
    /// figure's proportions. At least one is stated.
    std::optional<double> width, height;
    LengthUnit unit = LengthUnit::In;
    /// Physical: required. Pixels: optional, recorded in a PNG only (an
    /// SVG or PDF of a pixel size keeps CSS pixels).
    std::optional<double> pixels_per_inch;
    FitMode fit = FitMode::Contain;

    /// Refuses (ValidationFailed) a request with no dimension, a dimension
    /// that is not a positive finite number (a whole one for pixels), a
    /// physical request without a resolution, a resolution that is not a
    /// positive finite number, and a side past kMaxOutputSide pixels.
    void validate() const;

    friend bool operator==(const OutputSize&, const OutputSize&) = default;
};

/// A request resolved against a figure: the bitmap's pixels.
struct ResolvedOutput {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::optional<double> pixels_per_inch;
    FitMode fit = FitMode::Contain;
    /// Both dimensions were stated, so the fit mode decides what fills
    /// the target; with one, the target has the figure's own proportions.
    bool both_stated = false;
    /// The page of a vector file (SVG, PDF) of a printed size: the sides the
    /// request states, exactly and in its unit, and an omitted side from the
    /// other at the figure's proportions (not from the rounded pixels). The
    /// bitmap is scaled onto it. A pixel size has none: its vector file keeps
    /// the pixels as CSS pixels, whatever resolution a PNG records.
    struct Page {
        double width = 0, height = 0;
        LengthUnit unit = LengthUnit::In;
        friend bool operator==(const Page&, const Page&) = default;
    };
    std::optional<Page> page;

    friend bool operator==(const ResolvedOutput&, const ResolvedOutput&) = default;
};

/// `request` resolved against a figure whose width is `aspect` times its
/// height: each stated dimension to pixels by the rule above, an omitted one
/// from the other as max(1, floor(other x proportion + 1/2)). Validates
/// first (OutputSize::validate); refuses a figure without positive finite
/// proportions and an omitted side that comes out past kMaxOutputSide.
ResolvedOutput resolve_output(const OutputSize& request, double aspect);

/// Command-line forms. Pixels: "3000x2000", "3000x" (width alone), "x2000"
/// (height alone). Physical: the same with the unit after the numbers,
/// "10x5cm", "10cm" or "10xcm" (width alone), "x5cm" (height alone).
/// Resolution: "150" or "150dpi" (pixels per inch), "60/cm" or "60dpcm"
/// (pixels per centimeter). Each refuses (ValidationFailed) what it cannot
/// read, naming the form it expects.
OutputSize parse_pixel_size(std::string_view text);
OutputSize parse_physical_size(std::string_view text);
double parse_resolution(std::string_view text);

/// "3000 x 2000 pixels", with ", 150 pixels per inch" when it has one.
std::string describe(const ResolvedOutput& output);

/// The output-size flags of a command line, one spelling for every figure
/// tool: --pixels WxH, --physical WxH<unit>, --resolution R, --fit MODE.
class OutputSizeFlags {
public:
    /// Take `flag` with its `value` if it is one of the four; false
    /// otherwise. Refuses (ValidationFailed, naming the flag) a value it
    /// cannot read and a flag given twice.
    bool take(std::string_view flag, std::string_view value);
    /// Whether any of them was given.
    bool given() const noexcept { return pixels_ || physical_ || resolution_ || fit_; }
    /// The request they make, or nothing. Refuses --pixels with --physical,
    /// --physical without --resolution, and --fit or --resolution without a
    /// size.
    std::optional<OutputSize> request() const;
    /// The usage lines, for a tool's --help.
    static const char* usage() noexcept;

private:
    std::optional<OutputSize> pixels_, physical_;
    std::optional<double> resolution_;
    std::optional<FitMode> fit_;
};

} // namespace cworks
