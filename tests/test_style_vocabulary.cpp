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

TEST_CASE("the classes of an element are laid over each other in the order they are given") {
    StyleSheet sheet;
    const auto say = [&](const std::string& statement) { CHECK(parse_style_statement(statement, sheet, {}, "test", 1)); };
    say("classDef thin stroke-width:1,fill:#fff");
    say("classDef thick stroke-width:4");
    say("class a,b,a thin,thick");
    say("class b thin");
    say("class c nobody,thick");
    const auto width = [&](const char* name) { return sheet.resolve(name).stroke_width.value_or(0.0); };
    CHECK_APPROX(width("a"), 4.0);
    CHECK(sheet.resolve("a").fill.has_value());
    CHECK_APPROX(width("b"), 1.0);
    CHECK_APPROX(width("c"), 4.0);
    // What comes later counts as well, after the elements were asked for.
    say("classDef thick stroke-width:5");
    CHECK_APPROX(width("a"), 5.0);
    say("class a thin");
    CHECK_APPROX(width("a"), 1.0);
    cworks::Diagnostics said;
    cdiagram::RenderOptions options;
    options.diagnostics = &said;
    sheet.report_undefined(options, "test");
    REQUIRE(said.size() == 1u);
    CHECK(said[0].message.find("'nobody'") != std::string::npos);
}

TEST_CASE("the annotations behind a name give it their classes") {
    StyleSheet sheet;
    cdiagram::detail::assign_annotations(" Foo bar :::a:::b-1:::", sheet, 3);
    sheet.define("a", read("fill:#fff", StyleVocabulary::Shapes).props);
    sheet.define("b-1", read("stroke:#000", StyleVocabulary::Shapes).props);
    const StyleProps props = sheet.resolve("Foo bar");
    CHECK(props.fill.has_value() && props.stroke.has_value());
}

TEST_CASE("a line has a width that can be drawn, and a dash pattern that can be followed") {
    for (const char* text : {"stroke-width:1e300", "stroke-width:101", "stroke-width:-1", "stroke-width:nan"}) {
        const Read r = read(text, StyleVocabulary::Shapes);
        REQUIRE(r.said.size() == 1u);
        CHECK(r.said[0].message.find("lies between 0 and 100 px") != std::string::npos);
        CHECK(!r.props.stroke_width);
    }
    CHECK_APPROX(read("stroke-width:100px", StyleVocabulary::Shapes).props.stroke_width.value_or(0.0), 100.0);
    std::string dash = "stroke-dasharray:1";
    for (int i = 1; i < 16; ++i) dash += " 1";
    CHECK_EQ(read(dash, StyleVocabulary::Shapes).props.dash.value().lengths.size(), 16u);
    const Read longer = read(dash + " 1", StyleVocabulary::Shapes);
    REQUIRE(longer.said.size() == 1u);
    CHECK(longer.said[0].message.find("17 numbers, where 16 are the most") != std::string::npos);
    CHECK(!longer.props.dash);
}
