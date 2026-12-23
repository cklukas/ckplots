// ckplots cdiagram — what a flowchart looks like
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The other half of test_flow_parser.cpp: that what a source says arrives in
// the picture — colours, fonts, settings, titles, markers and links — and that
// nothing lies on top of anything else there.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>

#include <cplot/svg.hpp>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"
#include "cworks/microtest.hpp"
#include "scene_overlap.hpp"
#include "scene_probe.hpp"

using probe::drawn;
using probe::Drawing;

namespace {

/// The box of a node, by its id.
cplot::RectF node_box(const Drawing& d, const std::string& id) {
    for (const cdiagram::DrawnRegion& region : d.regions)
        if (region.role == 0 && region.key == id) return region.bounds;
    return {};
}
cplot::RectF frame_box(const Drawing& d, const std::string& id) {
    for (const cdiagram::DrawnRegion& region : d.regions)
        if (region.role == 2 && region.key == id) return region.bounds;
    return {};
}

cplot::Color color(const char* text) { return cplot::parse_css_color(text).value(); }

bool has_stroke(const Drawing& d, const char* kind, const char* css, double width = -1.0) {
    return std::any_of(d.shapes.begin(), d.shapes.end(), [&](const probe::Shape& s) {
        return s.kind == kind && s.style.stroke == color(css) && (width < 0.0 || s.style.stroke_width == width);
    });
}

} // namespace

TEST_CASE("a font named by a style is the one the node is measured and drawn in") {
    const Drawing d = drawn("flowchart LR\n A[Same words] --> B[Same words]\n"
                            " style B font-size:24px,font-weight:bold,font-style:italic\n");
    CHECK_EQ(d.report(), std::string());
    CHECK(node_box(d, "B").w > 1.5 * node_box(d, "A").w);
    const std::vector<const probe::Word*> words = d.all("Same words");
    REQUIRE(words.size() == 2);
    const probe::Word& big = words[0]->font.size > words[1]->font.size ? *words[0] : *words[1];
    CHECK_EQ(big.font.size, 24.0);
    CHECK(big.font.weight == cplot::FontWeight::Bold);
    CHECK(big.font.style == cplot::FontStyle::Italic);
}

TEST_CASE("a style value nobody can read is reported and changes nothing") {
    const Drawing d = drawn("flowchart LR\n A --> B\n style A font-size:huge,font-weight:heavy,border-radius:3px\n");
    CHECK(d.reports("(line 3): invalid font-size 'huge'"));
    CHECK(d.reports("(line 3): invalid font-weight 'heavy'"));
    CHECK(d.reports("(line 3): unsupported style property 'border-radius'"));
    CHECK_EQ(d.diagnostics.size(), std::size_t{3});
}

TEST_CASE("text on a colour the author picks is readable in both modes") {
    for (const cdiagram::ThemeMode mode : {cdiagram::ThemeMode::Light, cdiagram::ThemeMode::Dark}) {
        cdiagram::RenderOptions options;
        options.mode = mode;
        const Drawing d = drawn("flowchart LR\n A[Bright] --> B[Deep]\n style A fill:#ffffcc\n style B fill:#101040\n",
                                options);
        CHECK(probe::contrast(d.word("Bright")->color, color("#ffffcc")) >= 4.5);
        CHECK(probe::contrast(d.word("Deep")->color, color("#101040")) >= 4.5);
    }
}

TEST_CASE("a dash pattern with escaped commas") {
    const Drawing d = drawn("flowchart LR\n A e1@--> B\n classDef dashed stroke-dasharray: 9\\,5, stroke:#ff0000\n"
                            " class e1 dashed\n");
    CHECK_EQ(d.report(), std::string());
    CHECK(has_stroke(d, "polyline", "#ff0000"));
    for (const probe::Shape& s : d.shapes)
        if (s.kind == "polyline") CHECK(s.style.dash == cplot::DashPattern({{9.0, 5.0}}));
}

TEST_CASE("the default link style does not override a specific one") {
    for (const char* order : {" linkStyle 0 stroke:#ff0000,stroke-width:4px\n linkStyle default stroke:#0000ff\n",
                              " linkStyle default stroke:#0000ff\n linkStyle 0 stroke:#ff0000,stroke-width:4px\n"}) {
        const Drawing d = drawn("flowchart TD\n A --> B\n A --> C\n" + std::string(order));
        CHECK(has_stroke(d, "polyline", "#ff0000", 4.0));
        CHECK(has_stroke(d, "polyline", "#0000ff"));
        CHECK_EQ(d.report(), std::string());
    }
}

TEST_CASE("the front matter's flowchart settings have an effect") {
    const std::string graph = "flowchart TD\n A --> B\n A --> C\n B --> D\n C --> D\n";
    const auto with = [&](const std::string& settings) {
        return drawn("---\nconfig:\n  flowchart:\n" + settings + "---\n" + graph);
    };
    const Drawing plain = drawn(graph);
    const auto gap = [](const Drawing& d) {
        return node_box(d, "C").x - node_box(d, "B").x - node_box(d, "B").w;
    };
    const Drawing wide = with("    nodeSpacing: 120\n");
    CHECK_EQ(wide.report(), std::string());
    CHECK(gap(wide) > gap(plain) + 50.0);
    const Drawing tall = with("    rankSpacing: 150\n");
    CHECK_EQ(tall.report(), std::string());
    CHECK(tall.scene.height > plain.scene.height + 150.0);
    const Drawing padded = with("    padding: 45\n");
    CHECK_EQ(padded.report(), std::string());
    CHECK(node_box(padded, "A").w > node_box(plain, "A").w + 50.0);
    const Drawing room = with("    diagramPadding: 80\n");
    CHECK_EQ(room.report(), std::string());
    CHECK_APPROX_EPS(room.scene.width, plain.scene.width + 116.0, 1e-9);
    // A directive says the same as the front matter.
    const Drawing directive = drawn("%%{init: {'flowchart': {'nodeSpacing': 120}}}%%\n" + graph);
    CHECK_APPROX_EPS(gap(directive), gap(wide), 1e-9);
    // And what is out of range is said.
    CHECK(with("    nodeSpacing: -3\n").reports("config.flowchart.nodeSpacing must lie between 1 and 1000"));
    CHECK(with("    curve: wobbly\n").reports("unknown curve 'wobbly'"));
    CHECK(with("    inheritDir: false\n").reports("inheritDir"));
}

TEST_CASE("theme variables colour what no style names") {
    const Drawing d = drawn("---\nconfig:\n  themeVariables:\n    primaryColor: '#102030'\n    lineColor: '#ff0000'\n"
                            "    clusterBkg: '#eeffee'\n    nodeBorder: '#00aa00'\n    primaryBorderColor: '#0000aa'\n---\n"
                            "flowchart TD\n subgraph s [Part]\n A[Plain] --> B[Own]\n end\n style B fill:#ffffff\n");
    CHECK_EQ(d.report(), std::string());
    CHECK(d.box_of("Plain")->style.fill == color("#102030"));
    CHECK(probe::contrast(d.word("Plain")->color, color("#102030")) >= 4.5);
    CHECK(d.box_of("Own")->style.fill == color("#ffffff"));
    CHECK(probe::contrast(d.word("Own")->color, color("#ffffff")) >= 4.5);
    CHECK(d.box_of("Plain")->style.stroke == color("#00aa00"));
    CHECK(d.box_of("Part")->style.fill == color("#eeffee"));
    CHECK(has_stroke(d, "polyline", "#ff0000"));
    CHECK(drawn("%%{init: {'themeVariables': {'lineColor': 'reddish'}}}%%\nflowchart TD\n A --> B\n")
              .reports("config.themeVariables.lineColor: unrecognized colour 'reddish'"));
}

TEST_CASE("a step curve runs at right angles, and one link can differ") {
    const Drawing d = drawn("---\nconfig:\n  flowchart:\n    curve: step\n---\nflowchart TD\n A --> B\n A --> C\n");
    std::size_t lines = 0;
    for (const probe::Shape& s : d.shapes) {
        if (s.kind != "polyline") continue;
        ++lines;
        for (std::size_t i = 0; i + 1 < s.points.size(); ++i)
            CHECK((std::abs(s.points[i].x - s.points[i + 1].x) < 1e-6 ||
                   std::abs(s.points[i].y - s.points[i + 1].y) < 1e-6));
    }
    CHECK_EQ(lines, std::size_t{2});
    const Drawing one = drawn("flowchart TD\n A e1@--> B\n A --> C\n e1@{ curve: step }\n");
    std::size_t angular = 0;
    for (const probe::Shape& s : one.shapes) {
        if (s.kind != "polyline") continue;
        bool right = true;
        for (std::size_t i = 0; i + 1 < s.points.size(); ++i)
            right = right && (std::abs(s.points[i].x - s.points[i + 1].x) < 1e-6 ||
                              std::abs(s.points[i].y - s.points[i + 1].y) < 1e-6);
        angular += right ? 1 : 0;
    }
    CHECK_EQ(angular, std::size_t{1});
}

TEST_CASE("long texts wrap in nodes, on links and in titles") {
    const std::string words = "a text of quite a few short words that nobody wants to read on one single line";
    const Drawing d = drawn("flowchart TD\n subgraph s [" + words + "]\n A[" + words + "] -->|" + words + "| B\n end\n");
    CHECK(node_box(d, "A").w < 260.0);
    CHECK(frame_box(d, "s").w < 420.0);
    CHECK(!d.shows(words));
    CHECK_NO_OVERLAPS("flowchart TD\n subgraph s [" + words + "]\n A[" + words + "] -->|" + words + "| B\n end\n");
    // wrappingWidth changes where.
    const Drawing wide = drawn("---\nconfig:\n  flowchart:\n    wrappingWidth: 900\n---\nflowchart TD\n A[" + words + "]\n");
    CHECK(wide.shows(words));
}

TEST_CASE("a title uses the width its frame has anyway") {
    const std::string title = "The title of this part of the picture is long";
    const Drawing wide = drawn("flowchart TD\n subgraph s [" + title + "]\n A[one of many] & B[two of many] & C[three of many] "
                               "& D[four of many]\n end\n");
    CHECK(wide.shows(title));
    const Drawing narrow = drawn("flowchart TD\n subgraph s [" + title + "]\n A\n end\n");
    CHECK(!narrow.shows(title));
    CHECK(frame_box(narrow, "s").w < frame_box(wide, "s").w);
}

TEST_CASE("a subgraph with a direction of its own does not turn the diagram") {
    const Drawing d = drawn("flowchart TD\n subgraph s\n  direction LR\n  A --> B\n end\n C --> D\n s --> E\n");
    const cplot::RectF a = node_box(d, "A"), b = node_box(d, "B"), c = node_box(d, "C"), e = node_box(d, "D");
    CHECK(b.x > a.x + a.w);
    CHECK_APPROX_EPS(a.y + a.h / 2.0, b.y + b.h / 2.0, 1e-6);
    CHECK(e.y > c.y + c.h);
    CHECK_APPROX_EPS(c.x + c.w / 2.0, e.x + e.w / 2.0, 1e-6);
    // A link from inside to the outside takes the direction away again.
    const Drawing linked = drawn("flowchart TD\n subgraph s\n  direction LR\n  A --> B\n end\n B --> C\n");
    CHECK(node_box(linked, "B").y > node_box(linked, "A").y + node_box(linked, "A").h);
}

TEST_CASE("a symbol draws no text and says so when it was given one") {
    const Drawing d = drawn("flowchart LR\n A --> S@{ shape: sm-circ, label: \"Begin\" } --> F@{ shape: fork }\n");
    CHECK(!d.shows("Begin"));
    CHECK(!d.shows("F"));
    CHECK(d.reports("(line 2): the shape of 'S' is a symbol without a text: 'Begin' is not drawn"));
    CHECK_EQ(d.diagnostics.size(), std::size_t{1});
}

TEST_CASE("a comment and a text stand on the page, not on the node's colour") {
    cdiagram::RenderOptions dark;
    dark.mode = cdiagram::ThemeMode::Dark;
    const Drawing d = drawn("flowchart LR\n A --> C@{ shape: comment, label: \"Remark\" }\n T@{ shape: text, label: \"Loose\" }\n"
                            " classDef default fill:#ffffff\n",
                            dark);
    CHECK(probe::contrast(d.word("Remark")->color, color("#101010")) >= 4.5);
    CHECK(probe::contrast(d.word("Loose")->color, color("#101010")) >= 4.5);
}

TEST_CASE("placeholders carry the label beside the picture") {
    const Drawing d = drawn("flowchart LR\n A@{ img: \"https://example.com/i.png\", label: \"Below\", w: 90, h: 60 }\n"
                            " B@{ icon: \"x:y\", form: \"circle\", label: \"Above\", pos: \"t\" }\n");
    const cplot::RectF a = node_box(d, "A"), b = node_box(d, "B");
    CHECK(d.word("Below")->box.y > a.y + 60.0);
    CHECK(d.word("Above")->box.y + d.word("Above")->box.h < b.y + b.h - 48.0 + 1.0);
    CHECK(!d.mentions("example.com"));
}

TEST_CASE("links on nodes and on subgraphs become anchors") {
    const std::string svg = cplot::SvgRenderer().render(cdiagram::render(
        "flowchart LR\n subgraph s [Part]\n  A --> B\n end\n click s \"https://example.com/part\" \"The part\"\n"
        " click A,B \"https://example.com/both\"\n"));
    CHECK(svg.find("https://example.com/part") != std::string::npos);
    std::size_t both = 0;
    for (std::size_t at = svg.find("https://example.com/both"); at != std::string::npos;
         at = svg.find("https://example.com/both", at + 1))
        ++both;
    CHECK_EQ(both, std::size_t{2});
}

TEST_CASE("markers and texts of all links are clear of everything, in all directions") {
    for (const char* dir : {"TD", "BT", "LR", "RL"}) {
        CHECK_NO_OVERLAPS("flowchart " + std::string(dir) + R"(
    A[Start] <-->|both ways| B{Choice}
    B -- yes --> C([One])
    B x-. no .-x D((Two))
    B == perhaps ==> E>Three]
    C & D & E --o F[(Store)]
    F -->|again| A
    F -- round --> F
    subgraph S [A part of it]
      C
      D
    end)");
    }
}

TEST_CASE("a graph larger than the limits is refused, also when a few words ask for it") {
    // 100 x 100 links from one line.
    std::string many = "flowchart TD\n a0";
    for (int i = 1; i < 100; ++i) many += " & a" + std::to_string(i);
    many += " --> b0";
    for (int i = 1; i < 100; ++i) many += " & b" + std::to_string(i);
    CHECK_THROWS_AS(cdiagram::render(many), cdiagram::Error);
}

TEST_CASE("hostile flowcharts take linear time") {
    const auto repeated = [](const std::string& piece, std::size_t bytes) {
        std::string out;
        while (out.size() < bytes) out += piece;
        return out;
    };
    // Each looks, at every step, for something far ahead that is not there.
    for (const char* piece : {"A[a( b [ ] & ", "A <-- B ", "A-->", "A[(x] & ", "A[\"`x\"] & ", "@", "a@", "A -- ==== ", "A@{ a: \"x", "A & ",
                              "[", "A((", "-", "=", ".", "A[/x] & "}) {
        const std::string source = "flowchart TD\n " + repeated(piece, 300000);
        const auto start = std::chrono::steady_clock::now();
        try {
            (void)cdiagram::render(source);
        } catch (const cdiagram::Error&) {
            // Refusing it is as good as drawing it.
        }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        microtest::check(seconds < 4.0, __FILE__, __LINE__, ("fast for " + std::string(piece)).c_str());
    }
}
