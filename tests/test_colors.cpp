// ckplots — colours: notations, contrast, text on a coloured area
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cworks/microtest.hpp>

#include <string>

#include <cplot/color.hpp>

#include "style.hpp"

namespace {

std::string hex(const char* text) {
    const std::optional<cplot::Color> color = cplot::parse_css_color(text);
    return color ? color->hex() : "none";
}

} // namespace

TEST_CASE("hsl colours are read as CSS reads them") {
    CHECK_EQ(hex("hsl(0, 100%, 50%)"), std::string("#FF0000"));
    CHECK_EQ(hex("hsl(120, 100%, 25%)"), std::string("#008000"));
    CHECK_EQ(hex("hsl(240,100%,50%)"), std::string("#0000FF"));
    CHECK_EQ(hex("hsl(-120, 100%, 50%)"), std::string("#0000FF"));
    CHECK_EQ(hex("hsl(210, 50%, 60%)"), std::string("#6699CC"));
    CHECK_EQ(hex("hsl(33, 0%, 100%)"), std::string("#FFFFFF"));
    const std::optional<cplot::Color> faint = cplot::parse_css_color("hsla(0, 100%, 50%, 0.25)");
    REQUIRE(faint.has_value());
    CHECK_EQ(faint->a, 0.25);
    for (const char* wrong : {"hsl(0, 100, 50%)", "hsl(0, 100%)", "hsl(0, 101%, 50%)", "hsl(x, 1%, 1%)",
                              "hsl(0, 1%, 1%, 0.5)", "hsla(0, 1%, 1%)", "hsla(0, 1%, 1%, 2)", "hsl(",
                              "hsl"})
        CHECK_EQ(hex(wrong), std::string("none"));
}

TEST_CASE("text is readable on every colour, and so is what stands on a tint") {
    using cdiagram::ThemeMode;
    for (const ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark, ThemeMode::Grayscale}) {
        const cdiagram::detail::DiagramStyle style = cdiagram::detail::style_for(mode);
        for (int r = 0; r <= 255; r += 51)
            for (int g = 0; g <= 255; g += 51)
                for (int b = 0; b <= 255; b += 51) {
                    const cplot::Color color(static_cast<std::uint8_t>(r),
                                             static_cast<std::uint8_t>(g),
                                             static_cast<std::uint8_t>(b));
                    CHECK(cplot::contrast_ratio(cdiagram::detail::text_on(color, style), color) >=
                          4.5);
                    const cplot::Color seen = cplot::composite(
                        cdiagram::detail::backdrop_tint(color, style), style.label_mask);
                    CHECK(cplot::contrast_ratio(style.text, seen) >= 4.5);
                    CHECK(cplot::contrast_ratio(style.edge, seen) >= 3.0);
                }
    }
}
