// ckplots cdiagram — styles: fonts, escaped commas, lists of elements
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <string>

#include <cworks/microtest.hpp>

#include "cdiagram/render.hpp"
#include "styleprops.hpp"

using cdiagram::detail::parse_style_props;
using cdiagram::detail::parse_style_statement;
using cdiagram::detail::StyleProps;
using cdiagram::detail::StyleSheet;
using cdiagram::detail::StyleVocabulary;

namespace {

struct Read {
    StyleProps props{};
    cworks::Diagnostics said{};
};

Read read(const std::string& text, StyleVocabulary vocabulary) {
    Read r;
    cdiagram::RenderOptions options;
    options.diagnostics = &r.said;
    r.props = parse_style_props(text, options, "test", 7, vocabulary);
    return r;
}

} // namespace

TEST_CASE("a type that sets text in it reads the font of a style") {
    const Read r = read("font-size:15px,font-weight:bold,font-style:italic,fill:#fff", StyleVocabulary::WithFont);
    CHECK(r.said.empty());
    CHECK_APPROX(r.props.font_size.value_or(0.0), 15.0);
    CHECK(r.props.bold == true);
    CHECK(r.props.italic == true);
    CHECK(r.props.fill.has_value());
    CHECK_APPROX(read("font-size: 9pt", StyleVocabulary::WithFont).props.font_size.value_or(0.0), 12.0);
    CHECK(read("font-weight:400", StyleVocabulary::WithFont).props.bold == false);
    CHECK(read("font-weight:700", StyleVocabulary::WithFont).props.bold == true);
}

TEST_CASE("a font that cannot be read, or that nobody applies, is reported") {
    for (const char* text : {"font-size:huge", "font-size:0", "font-size:1000px", "font-weight:heavy", "font-style:3"}) {
        const Read r = read(text, StyleVocabulary::WithFont);
        REQUIRE(r.said.size() == 1u);
        CHECK(r.said[0].message.find("(line 7)") != std::string::npos);
        CHECK(!r.props.font_size && !r.props.bold && !r.props.italic);
    }
    const Read shapes = read("font-size:15px", StyleVocabulary::Shapes);
    CHECK(shapes.said.size() == 1u);
    CHECK(!shapes.props.font_size);
}

TEST_CASE("an escaped comma belongs to the value of a style") {
    const Read r = read("stroke-dasharray: 5\\,3,stroke-width:2", StyleVocabulary::Shapes);
    CHECK(r.said.empty());
    CHECK(r.props.dash.has_value());
    CHECK_APPROX(r.props.stroke_width.value_or(0.0), 2.0);
}

TEST_CASE("a style statement names several elements, and a default is for some only") {
    StyleSheet sheet;
    CHECK(parse_style_statement("style a, b stroke-width:3", sheet, {}, "test", 1));
    CHECK(parse_style_statement("classDef default stroke-width:5", sheet, {}, "test", 2));
    CHECK_APPROX(sheet.resolve("a").stroke_width.value_or(0.0), 3.0);
    CHECK_APPROX(sheet.resolve("b").stroke_width.value_or(0.0), 3.0);
    CHECK_APPROX(sheet.resolve("c").stroke_width.value_or(0.0), 5.0);
    CHECK(!sheet.resolve("c", false).stroke_width);
}
