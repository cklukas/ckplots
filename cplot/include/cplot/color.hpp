// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cplot {

/// RGBA color. Components are in [0, 255], alpha in [0, 1].
struct Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    double a = 1.0;

    constexpr Color() = default;
    constexpr Color(std::uint8_t red, std::uint8_t green, std::uint8_t blue, double alpha = 1.0)
        : r(red), g(green), b(blue), a(alpha) {}

    /// Construct from 0xRRGGBB.
    static constexpr Color rgb(std::uint32_t hex, double alpha = 1.0) {
        return Color(static_cast<std::uint8_t>((hex >> 16) & 0xFF),
                     static_cast<std::uint8_t>((hex >> 8) & 0xFF),
                     static_cast<std::uint8_t>(hex & 0xFF), alpha);
    }

    constexpr Color with_alpha(double alpha) const { return Color(r, g, b, alpha); }

    constexpr bool operator==(const Color& o) const {
        return r == o.r && g == o.g && b == o.b && a == o.a;
    }

    /// Hex string "#RRGGBB" (alpha is emitted separately in SVG).
    std::string hex() const;
};

namespace colors {
inline constexpr Color black = Color::rgb(0x000000);
inline constexpr Color white = Color::rgb(0xFFFFFF);
inline constexpr Color transparent = Color(0, 0, 0, 0.0);
inline constexpr Color none = transparent;
} // namespace colors

/// What fills the target of an output size beyond a figure (the bands a
/// `contain` fit leaves, and the page itself where nothing is drawn), as
/// words that follow "is": "the background #336699", with its opacity when
/// it is not opaque, or "transparent: the document states no background".
/// `background` is the page background a render paints: the document's
/// stated one, or its theme's. Every figure engine fills these pixels with
/// it, and leaves them transparent when there is none and the format has
/// alpha (PNG); SIXEL, which has none, shows its backdrop there.
std::string beyond_figure_text(const std::optional<Color>& background);

/// Parse a CSS colour value: `#rgb`, `#rgba`, `#rrggbb`, `#rrggbbaa`,
/// `rgb(r,g,b)`, `rgba(r,g,b,a)`, `hsl(h,s%,l%)`, `hsla(h,s%,l%,a)`, or
/// any CSS named colour (case insensitive). Surrounding whitespace is ignored.
///
/// This is the library's ONE colour parser. Every producer that reads a
/// colour out of a document — a chart config, a Mermaid `style`
/// directive, a command line — resolves it here, so `rebeccapurple`
/// means the same thing everywhere and no component has to carry a
/// private, weaker table of its own.
///
/// Returns nullopt (never throws) when the value is not a colour: the
/// caller knows whether that is a refusal or a diagnostic, and only the
/// caller can say which text position it happened at.
std::optional<Color> parse_css_color(std::string_view text);

/// parse_css_color() plus CSS's two spellings of no paint at all, `none` and
/// `transparent` (any case, surrounding spaces ignored), which give the
/// transparent color. What a figure document's color values accept: a
/// transparent background lets an exported figure sit on any page.
std::optional<Color> parse_css_paint(std::string_view text);

/// Linearly interpolate between two colors. `t` is clamped to [0, 1]; each RGB
/// channel is mixed and rounded to the nearest integer while alpha blends
/// linearly. Used by the colormap sampler and by the Sankey gradient link
/// mode, both of which need deterministic, backend-independent color mixing.
inline Color lerp(Color a, Color b, double t) {
    t = t > 0.0 ? std::min(t, 1.0) : 0.0; // NaN counts as 0
    const auto mix = [&](std::uint8_t x, std::uint8_t y) {
        return static_cast<std::uint8_t>(std::round(x + (static_cast<int>(y) - x) * t));
    };
    return Color(mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), a.a + (b.a - a.a) * t);
}

/// `over` painted on the opaque colour `under`: the colour a reader sees
/// where a translucent area lies on a backdrop.
Color composite(Color over, Color under);

/// Relative luminance of an opaque colour as WCAG 2 defines it: 0 for black,
/// 1 for white. Alpha is ignored; composite() a translucent colour first.
double relative_luminance(Color color);

/// The WCAG 2 contrast ratio of two opaque colours, 1 (the same) to 21
/// (black on white). Text of normal size needs 4.5 to be readable.
double contrast_ratio(Color a, Color b);

/// The contrast text of normal size needs against what it is written on.
inline constexpr double kReadableContrast = 4.5;

/// The colour text takes on an area filled with the opaque colour `fill`:
/// whichever of `first` and `second` contrasts better, as long as it reaches
/// kReadableContrast, otherwise black or white. One of those two always
/// reaches it, so text on a filled area is readable whatever the fill is.
Color readable_on(Color fill, Color first, Color second);

} // namespace cplot
