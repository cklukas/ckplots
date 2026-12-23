// ckplots cplot — the SVG document: readable, safe and accessible
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cworks/microtest.hpp>

#include <string>

#include <cplot/figure.hpp>
#include <cplot/svg.hpp>
#include <cworks/text.hpp>

#include "cdiagram/render.hpp"
#include "scene_probe.hpp"

namespace {

cplot::Scene scene_with_text(const std::string& text) {
    cplot::Scene scene;
    scene.width = scene.height = 50.0;
    cplot::TextItem item;
    item.pos = {5.0, 20.0};
    item.text = text;
    scene.root.add(cplot::SceneItem(item));
    return scene;
}

std::string attribute(const std::string& svg, const std::string& name) {
    const std::size_t at = svg.find(" " + name + "=\"");
    if (at == std::string::npos) return {};
    const std::size_t begin = at + name.size() + 3;
    return svg.substr(begin, svg.find('"', begin) - begin);
}

} // namespace

TEST_CASE("text that XML cannot hold is replaced in a string") {
    std::size_t replaced = 0;
    CHECK_EQ(cworks::xml_safe_text("a\tb\nc\r", &replaced), std::string("a\tb\nc\r"));
    CHECK_EQ(replaced, 0u);
    CHECK_EQ(cworks::xml_safe_text(std::string("a\0b\x1b[1m\x7f", 8), &replaced),
             std::string("a\xEF\xBF\xBD" "b\xEF\xBF\xBD[1m\x7f"));
    CHECK_EQ(replaced, 2u);
    // Overlong, surrogate, truncated, and a noncharacter.
    CHECK_EQ(cworks::xml_safe_text("\xC0\x80"), std::string("\xEF\xBF\xBD\xEF\xBF\xBD"));
    CHECK(cworks::valid_utf8(cworks::xml_safe_text("\xED\xA0\x80 \xE2\x82 \xEF\xBF\xBF")));
    CHECK_EQ(cworks::xml_safe_text("♥ 数 \xF0\x9F\x98\x80"), std::string("♥ 数 \xF0\x9F\x98\x80"));
}

TEST_CASE("an SVG document stays readable whatever the text holds") {
    cplot::Scene scene = scene_with_text(std::string("bell\x07 null\0 bad\xFF", 16));
    scene.meta_title = "t\x01";
    scene.meta_description = "d\x02";
    const std::string svg = cplot::SvgRenderer().render(scene);
    CHECK(cworks::valid_utf8(svg));
    for (const char c : svg) CHECK(static_cast<unsigned char>(c) >= 0x20 || c == '\n');
}

TEST_CASE("a gradient is defined once and each polygon names its own") {
    const std::vector<cplot::Point> square = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
    const auto fading = [&](cplot::Color end) {
        cplot::PolygonItem item{square, {}, cplot::LinearGradient{{0, 0}, {10, 0}, cplot::Color(17, 34, 51), end}};
        item.style.fill = cplot::colors::black; // for a backend without gradients
        return cplot::SceneItem(item);
    };
    cplot::Scene scene = scene_with_text("x");
    cplot::Group inner;
    inner.clip = cplot::RectF{0, 0, 5, 5};
    inner.add(fading(cplot::Color(68, 85, 102, 0.5)));
    scene.root.add(std::move(inner));
    scene.root.add(cplot::SceneItem(cplot::PolygonItem{square, {}}));
    scene.root.add(fading(cplot::colors::white));
    cplot::SvgRenderer::Options options;
    options.id_prefix = "p-";
    const std::string svg = cplot::SvgRenderer(options).render(scene);
    CHECK(svg.find("<linearGradient id=\"p-gradient-0\" gradientUnits=\"userSpaceOnUse\" x1=\"0\" y1=\"0\" "
                   "x2=\"10\" y2=\"0\"><stop offset=\"0\" stop-color=\"#112233\"/><stop offset=\"1\" "
                   "stop-color=\"#445566\" stop-opacity=\"0.5\"/></linearGradient>") != std::string::npos);
    const std::size_t first = svg.find("fill=\"url(#p-gradient-0)\"");
    const std::size_t second = svg.find("fill=\"url(#p-gradient-1)\"");
    CHECK(first != std::string::npos && second != std::string::npos && first < second);
    CHECK(svg.find("gradient-2") == std::string::npos);
}

TEST_CASE("links that run a script are recognised in every spelling") {
    for (const char* href :
         {"javascript:alert(1)", "JavaScript:alert(1)", "  javascript:x", "java\tscript:x",
          "java\nscript:x", "\x01javascript:x", "vbscript:x", "data:text/html,x"})
        CHECK(cplot::is_script_link(href));
    for (const char* href : {"https://example.com/javascript:x", "page.html#javascript:", "/data:x",
                             "mailto:a@example.com", "", "javascript", "?q=data:x", "database:x"})
        CHECK(!cplot::is_script_link(href));
}

TEST_CASE("the SVG writer leaves script links out unless told otherwise") {
    cplot::Scene scene = scene_with_text("x");
    cplot::LinkRegion link;
    link.bbox = {0, 0, 10, 10};
    link.href = "javascript:alert(1)";
    scene.root.link_regions.push_back(link);
    link.href = "https://example.com/";
    scene.root.link_regions.push_back(link);
    const std::string svg = cplot::SvgRenderer().render(scene);
    CHECK(svg.find("javascript") == std::string::npos);
    CHECK(svg.find("https://example.com/") != std::string::npos);
    cplot::SvgRenderer::Options options;
    options.allow_script_links = true;
    CHECK(cplot::SvgRenderer(options).render(scene).find("javascript") != std::string::npos);
}

TEST_CASE("a diagram's script link is dropped with its line named") {
    const probe::Drawing d =
        probe::drawn("flowchart TD\n  A --> B\n  click A \"javascript:alert(1)\"\n"
                     "  click B \"https://example.com/\"\n");
    CHECK(d.reports("line 3"));
    CHECK(d.reports("could run a script"));
    const std::string svg = cplot::SvgRenderer().render(d.scene);
    CHECK(svg.find("javascript") == std::string::npos);
    CHECK(svg.find("https://example.com/") != std::string::npos);
}

TEST_CASE("a titled picture is an image named by its title") {
    const std::string svg = cplot::SvgRenderer().render(cdiagram::render(
        "pie\n  title Pets & more\n  accDescr: Two kinds\n  \"A\" : 1\n  \"B\" : 2\n"));
    CHECK_EQ(attribute(svg, "role"), std::string("img"));
    CHECK_EQ(attribute(svg, "aria-roledescription"), std::string("Pie chart"));
    const std::string title = attribute(svg, "aria-labelledby");
    const std::string description = attribute(svg, "aria-describedby");
    REQUIRE(!title.empty());
    REQUIRE(!description.empty());
    CHECK(svg.find("<title id=\"" + title + "\">Pets &amp; more</title>") != std::string::npos);
    CHECK(svg.find("<desc id=\"" + description + "\">Two kinds</desc>") != std::string::npos);
}

TEST_CASE("a picture without a title still has a name and shows no tooltip") {
    const std::string svg =
        cplot::SvgRenderer().render(cdiagram::render("flowchart TD\n  A --> B\n"));
    CHECK_EQ(attribute(svg, "role"), std::string("img"));
    CHECK_EQ(attribute(svg, "aria-label"), std::string("Flowchart"));
    CHECK(svg.find("<title") == std::string::npos);
    cplot::Figure figure;
    figure.axes().bar({"a", "b"}, {1.0, 2.0});
    CHECK_EQ(attribute(cplot::SvgRenderer().render(figure.build_scene()), "aria-label"),
             std::string("Chart"));
}

TEST_CASE("the ids of two pictures in one page differ and never change") {
    const auto id = [](const std::string& source, cdiagram::ThemeMode mode) {
        cdiagram::RenderOptions options;
        options.mode = mode;
        return attribute(cplot::SvgRenderer().render(cdiagram::render(source, options)),
                         "aria-labelledby");
    };
    const std::string one = "---\ntitle: T\n---\nflowchart TD\n  A --> B\n";
    const std::string two = "---\ntitle: T\n---\nflowchart TD\n  A --> C\n";
    using cdiagram::ThemeMode;
    CHECK_EQ(id(one, ThemeMode::Light), id(one, ThemeMode::Light));
    CHECK(id(one, ThemeMode::Light) != id(two, ThemeMode::Light));
    CHECK(id(one, ThemeMode::Light) != id(one, ThemeMode::Dark));
    cplot::SvgRenderer::Options options;
    options.id_prefix = "fig3-";
    CHECK_EQ(attribute(cplot::SvgRenderer(options).render(cdiagram::render(one)),
                       "aria-labelledby"),
             std::string("fig3-title"));
}

TEST_CASE("a picture with links is not flattened to one image") {
    const std::string svg = cplot::SvgRenderer().render(
        cdiagram::render("flowchart TD\n  A\n  click A \"https://example.com/\"\n"));
    CHECK_EQ(attribute(svg, "role"), std::string("graphics-document document"));
}
