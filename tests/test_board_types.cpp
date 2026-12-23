// ckplots cdiagram — timeline, journey, kanban and mindmap
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Every construct of Mermaid's syntax for these types, checked by what the
// picture says: which texts stand where, and in which box.

#include <cworks/microtest.hpp>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include <cplot/svg.hpp>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"
#include "scene_overlap.hpp"
#include "scene_probe.hpp"

namespace {

using probe::Drawing;
using probe::drawn;

double middle_x(const cplot::RectF& box) { return box.x + box.w / 2.0; }
double middle_y(const cplot::RectF& box) { return box.y + box.h / 2.0; }

const cplot::RectF& at(const Drawing& picture, std::string_view text) {
    static const cplot::RectF none{-1000.0, -1000.0, 0.0, 0.0};
    const probe::Word* const word = picture.word(text);
    if (word == nullptr) microtest::report_failure(__FILE__, __LINE__, "no text", std::string(text));
    return word == nullptr ? none : word->box;
}

/// Whether a text lies inside of its smallest box.
bool inside_its_box(const Drawing& picture, std::string_view text) {
    const probe::Word* const word = picture.word(text);
    const probe::Shape* const box = picture.box_of(text);
    return word != nullptr && box != nullptr && word->box.x >= box->box.x &&
           word->box.x + word->box.w <= box->box.x + box->box.w && word->box.y >= box->box.y &&
           word->box.y + word->box.h <= box->box.y + box->box.h;
}

cdiagram::RenderOptions dark() {
    cdiagram::RenderOptions options;
    options.mode = cdiagram::ThemeMode::Dark;
    return options;
}

} // namespace

// -- timeline ----------------------------------------------------------------------

TEST_CASE("timeline: events stand under their period in the order of the source") {
    const Drawing picture = drawn(
        "timeline\n  title Ships\n  1800 : Sail\n       : Oak &amp; tar\n  1850 : Steam : Iron\n");
    CHECK_EQ(picture.report(), "");
    CHECK(at(picture, "Sail").y < at(picture, "Oak & tar").y);
    CHECK(at(picture, "1800").y < at(picture, "Sail").y);
    CHECK(at(picture, "Steam").y < at(picture, "Iron").y);
    CHECK_APPROX_EPS(middle_x(at(picture, "1800")), middle_x(at(picture, "Oak & tar")), 0.5);
    CHECK(middle_x(at(picture, "1850")) > middle_x(at(picture, "1800")));
    // One mark on the line for each period.
    CHECK_EQ(picture.count("circle"), 2u);
    REQUIRE(picture.regions.size() == 4u);
    CHECK_EQ(picture.regions[2].key, "#2");
}

TEST_CASE("timeline: long texts wrap, and times keep their colon") {
    const Drawing picture = drawn(
        "timeline\n  Morning : The kitchen opens at 6:30 for everybody who works the early shift\n"
        "  Noon<br>break : https://example.org/menu\n");
    CHECK_EQ(picture.report(), "");
    CHECK(picture.mentions("6:30"));
    CHECK(picture.shows("https://example.org/menu"));
    CHECK(picture.shows("Noon"));
    CHECK(picture.shows("break"));
    CHECK_EQ(picture.overlapping_words(), "");
    CHECK_EQ(picture.words_outside(), "");
    CHECK(picture.scene.width < 520.0);
}

TEST_CASE("timeline: a section spans its periods, however long its name") {
    const Drawing picture = drawn(
        "timeline\n  section The years in which nothing much happened at all\n    1 : a\n"
        "  section B\n    2 : b\n    3 : c\n  section Nobody\n");
    CHECK(picture.reports("Nobody"));
    CHECK(inside_its_box(picture, "B"));
    CHECK(at(picture, "B").y < at(picture, "2").y);
    CHECK(middle_x(at(picture, "B")) > middle_x(at(picture, "2")));
    CHECK(middle_x(at(picture, "B")) < middle_x(at(picture, "3")));
    CHECK_EQ(picture.overlapping_words(), "");
}

TEST_CASE("timeline: TD runs down") {
    const Drawing picture = drawn(
        "timeline TD\n  section Old\n    1800 : Sail : Oak\n  section New\n    1850 : Steam\n");
    CHECK_EQ(picture.report(), "");
    CHECK(at(picture, "1800").y < at(picture, "1850").y);
    CHECK(at(picture, "Old").y < at(picture, "1800").y);
    CHECK(at(picture, "New").y < at(picture, "1850").y);
    CHECK(at(picture, "New").y > at(picture, "Oak").y);
    CHECK(at(picture, "1800").x < at(picture, "Sail").x);
    CHECK_APPROX_EPS(middle_y(at(picture, "1800")), middle_y(at(picture, "Sail")), 0.5);
    CHECK_EQ(picture.overlapping_words(), "");
    CHECK_EQ(picture.words_outside(), "");
    CHECK(drawn("timeline XY\n  1 : a\n").reports("XY"));
}

// -- journey -----------------------------------------------------------------------

TEST_CASE("journey: tasks, scores and people") {
    const Drawing picture = drawn(
        "journey\n  title A day<br>out\n  section Going there\n    Pack the <b>big</b> bag: 2: Ann, Bo\n"
        "    Drive: 5: Bo\n  section Home\n    Unpack: 1\n");
    CHECK_EQ(picture.report(), "");
    CHECK_EQ(picture.count("circle"), 3u);
    for (const char* text : {"A day", "out", "Going there", "Ann, Bo", "Drive", "Home", "Unpack",
                             "2", "5", "1"})
        CHECK(picture.shows(text));
    CHECK(at(picture, "Going there").y < at(picture, "Drive").y);
    CHECK_APPROX_EPS(middle_x(at(picture, "Drive")), middle_x(at(picture, "Bo")), 0.5);
    CHECK_EQ(picture.overlapping_words(), "");
}

TEST_CASE("journey: a score reads well on its colour, in both modes") {
    const std::string source = "journey\n  A: 1\n  B: 2\n  C: 3\n  D: 4\n  E: 5\n";
    for (const Drawing& picture : {drawn(source), drawn(source, dark())})
        for (const char* score : {"1", "2", "3", "4", "5"}) {
            REQUIRE(picture.box_of(score) != nullptr);
            CHECK(probe::contrast(picture.word(score)->color, *picture.box_of(score)->style.fill) >=
                  4.5);
        }
}

TEST_CASE("journey: a score outside of 1 to 5 is told") {
    const Drawing picture = drawn("journey\n  Climb: 9: Ann\n");
    CHECK(picture.reports("9"));
    CHECK(picture.shows("5"));
}

// -- kanban ------------------------------------------------------------------------

TEST_CASE("kanban: columns, cards and what is known about them") {
    const Drawing picture = drawn(
        "---\nconfig:\n  kanban:\n    ticketBaseUrl: 'https://tickets.example/#TICKET#/view'\n---\n"
        "kanban\n  todo[To do]\n    docs[Write the docs]\n"
        "    fix[Fix it]@{ ticket: AB-12, assigned: 'Ann', priority: 'Very High' }\n"
        "  [In progress]\n    Loose text\n  Done\n    d1[Ship &amp; tell]\n");
    CHECK_EQ(picture.report(), "");
    for (const char* text : {"To do", "Write the docs", "Fix it", "AB-12", "Ann", "In progress",
                             "Loose text", "Done", "Ship & tell"}) {
        CHECK(picture.shows(text));
        CHECK(inside_its_box(picture, text));
    }
    // Ticket and assignee belong to the card of their task.
    CHECK(picture.box_of("AB-12") == picture.box_of("Fix it"));
    CHECK(picture.box_of("Ann") == picture.box_of("Fix it"));
    CHECK(at(picture, "AB-12").x < at(picture, "Ann").x);
    CHECK(at(picture, "Write the docs").y < at(picture, "Fix it").y);
    CHECK(middle_x(at(picture, "Loose text")) > middle_x(at(picture, "Fix it")));
    CHECK(cplot::SvgRenderer().render(picture.scene).find("https://tickets.example/AB-12/view") !=
          std::string::npos);
    CHECK_EQ(picture.overlapping_words(), "");
}

TEST_CASE("kanban: a priority is a coloured bar, and an unknown one is told") {
    const auto bars = [](const Drawing& picture) {
        return std::count_if(picture.shapes.begin(), picture.shapes.end(), [](const auto& shape) {
            return shape.kind == "line" && shape.style.stroke_width == 4.0;
        });
    };
    const auto with = [](const std::string& priority) {
        return drawn("kanban\n  a[A]\n    b[B]@{ priority: '" + priority + "' }\n");
    };
    for (const char* known : {"Very High", "High", "Low", "Very Low"}) {
        CHECK_EQ(with(known).report(), "");
        CHECK_EQ(bars(with(known)), 1);
    }
    CHECK(with("Urgent").reports("Urgent"));
    CHECK_EQ(bars(with("Urgent")), 0);
    CHECK(drawn("kanban\n  a[A]\n    b[B]@{ mood: good }\n").reports("mood"));
}

TEST_CASE("kanban: long texts wrap inside of their card") {
    const Drawing picture = drawn(
        "kanban\n  a[A column with quite a long title in it]\n"
        "    b[A task that somebody described at length, with Donaudampfschifffahrtsgesellschaft]"
        "@{ ticket: PROJECT-123456, assigned: Somebody With A Long Name }\n");
    CHECK_EQ(picture.overlapping_words(), "");
    for (const probe::Word& word : picture.words) CHECK(inside_its_box(picture, word.text));
}

TEST_CASE("kanban: titles read well on their colour, in both modes") {
    const std::string source =
        "kanban\n  a[One]\n  b[Two]\n  c[Three]\n  d[Four]\n  e[Five]\n  f[Six]\n  g[Seven]\n";
    // The picture is transparent and lies on a white page, or on a dark one.
    const struct {
        Drawing picture;
        cplot::Color page;
    } modes[] = {{drawn(source), cplot::Color::rgb(0xFFFFFF)},
                 {drawn(source, dark()), cplot::Color::rgb(0x1E1E28)}};
    for (const auto& [picture, page] : modes)
        for (const char* title : {"One", "Two", "Three", "Four", "Five", "Six", "Seven"}) {
            REQUIRE(picture.box_of(title) != nullptr);
            const cplot::Color ground = probe::over(*picture.box_of(title)->style.fill, page);
            CHECK(probe::contrast(picture.word(title)->color, ground) >= 4.5);
        }
}

// -- mindmap -----------------------------------------------------------------------

TEST_CASE("mindmap: every shape holds its text, and children stand to the right") {
    const Drawing picture = drawn(
        "mindmap\n  root((Middle))\n    a[Square]\n      a1(Round)\n      a2{{Six corners}}\n"
        "    b)A cloud(\n    c))A bang((\n    Plain text\n");
    CHECK_EQ(picture.report(), "");
    for (const char* text : {"Middle", "Square", "Round", "Six corners", "A cloud", "A bang",
                             "Plain text"})
        CHECK(inside_its_box(picture, text));
    CHECK(at(picture, "Middle").x < at(picture, "Square").x);
    CHECK(at(picture, "Square").x < at(picture, "Round").x);
    CHECK(at(picture, "Square").y < at(picture, "A cloud").y);
    CHECK(at(picture, "A cloud").y < at(picture, "A bang").y);
    // A node stands in the middle of what it leads to.
    CHECK_APPROX_EPS(middle_y(at(picture, "Square")),
                     (middle_y(at(picture, "Round")) + middle_y(at(picture, "Six corners"))) / 2.0, 1.0);
    CHECK_EQ(picture.count("circle"), 1u);
    CHECK_EQ(picture.count("polygon"), 2u); // the hexagon and the bang
    CHECK_EQ(picture.box_of("A cloud")->kind, "path");
    CHECK(picture.box_of("A cloud")->points.size() > 10u);
    REQUIRE(picture.regions.size() == 7u);
    CHECK_EQ(picture.regions[3].key, "#3");
}

TEST_CASE("mindmap: markdown, line breaks and wrapping") {
    const Drawing picture = drawn(
        "mindmap\n  id1[\"`**Root** with\nsecond line`\"]\n"
        "    id2[\"`A text that is much too long to stand on one line of a small node`\"]\n"
        "    One<br>Two\n");
    CHECK_EQ(picture.report(), "");
    CHECK(picture.shows("second line"));
    CHECK(picture.shows("One"));
    CHECK(picture.shows("Two"));
    CHECK(!picture.mentions("*"));
    CHECK(!picture.mentions("`"));
    for (const probe::Word& word : picture.words) CHECK(word.box.w <= 201.0);
}

TEST_CASE("mindmap: icons and classes are told and do not become nodes") {
    const Drawing picture = drawn(
        "mindmap\n  Root\n    A\n    ::icon(fa fa-book)\n    :::urgent large\n    B:::small\n");
    CHECK(picture.reports("line 4"));
    CHECK(picture.reports("line 5"));
    CHECK(picture.reports(":::small"));
    CHECK_EQ(picture.regions.size(), 3u);
    CHECK(picture.shows("B"));
}

TEST_CASE("mindmap: a second root is reported, and nothing of it is missing") {
    const Drawing picture = drawn(
        "mindmap\n    root((Garden))\n    Beds\n        Herbs\n    Tools\n  Shed\n");
    CHECK(picture.reports("(line 3): a mindmap has one root, and 'Beds' is not indented under 'Garden'"));
    CHECK(picture.reports("(line 5)"));
    CHECK(picture.reports("(line 6)"));
    CHECK(!picture.reports("(line 4)")); // it has a parent
    CHECK_EQ(picture.regions.size(), 5u);
    for (const char* text : {"Garden", "Beds", "Herbs", "Tools", "Shed"}) CHECK(picture.shows(text));

    // Indentation counts against the lines above only: these have one root.
    for (const char* source : {"mindmap\nRoot\n  A\n", "mindmap\n  Root\n      A\n    B\n   C\n"})
        CHECK(drawn(source).diagnostics.empty());
}

TEST_CASE("mindmap: colours go by branch or by depth") {
    const std::string body = "mindmap\n  Root\n    A\n      A1\n    B\n";
    const auto color = [](const Drawing& picture, const char* text) {
        return picture.box_of(text)->style.stroke->hex();
    };
    const Drawing branch = drawn(body);
    CHECK_EQ(color(branch, "A"), color(branch, "A1"));
    CHECK(color(branch, "A") != color(branch, "B"));
    const Drawing depth = drawn("---\nconfig:\n  mindmap:\n    colorBy: depth\n---\n" + body);
    CHECK_EQ(color(depth, "A"), color(depth, "B"));
    CHECK(color(depth, "A") != color(depth, "A1"));
}

TEST_CASE("mindmap: no two nodes meet, however uneven the tree") {
    std::string source = "mindmap\n  Root\n";
    for (int i = 0; i < 12; ++i) {
        source += "    Branch " + std::to_string(i) + "\n";
        for (int k = 0; k < i % 4; ++k)
            source += "      Leaf " + std::to_string(i) + " " + std::to_string(k) + "\n";
    }
    const Drawing picture = drawn(source);
    for (std::size_t i = 0; i < picture.regions.size(); ++i)
        for (std::size_t j = i + 1; j < picture.regions.size(); ++j)
            CHECK(!Drawing::overlap(picture.regions[i].bounds, picture.regions[j].bounds));
    CHECK_EQ(picture.words_outside(), "");
}

// -- all of them -------------------------------------------------------------------

TEST_CASE("timeline, journey, kanban and mindmap: nothing lies on anything else") {
    const std::string periods =
        "\n  title Ships\n  section Muscle and wind\n  before 1800 : Oars : Sails\n"
        "              : Long voyages depend on the season and on the weather\n"
        "  1807 : Paddle steamers\n  section Engines\n  1838 : Screws : Turbines\n";
    CHECK_NO_OVERLAPS("timeline" + periods);
    CHECK_NO_OVERLAPS("timeline TD" + periods);
    CHECK_NO_OVERLAPS(
        "journey\n  title A day out\n  section Going there\n"
        "    Pack the bags the evening before: 2: Ann, Bo\n    Drive: 5: Bo\n"
        "    Find a place to park: 1: Bo, Cleo, Dan and the dog\n  section There\n"
        "    Swim: 5\n");
    CHECK_NO_OVERLAPS(
        "kanban\n  todo[To do]\n    a[Write the documentation for the new parser]\n"
        "    b[Fix it]@{ ticket: AB-12, assigned: Ann, priority: High }\n"
        "  done[Done, and seen by somebody other than the author]\n"
        "    c[Ship]@{ ticket: PROJECT-2041, assigned: Somebody with a long name }\n");
    CHECK_NO_OVERLAPS(
        "mindmap\n  root((A garden))\n    Soil\n      )Test it first(\n      Compost\n"
        "        Kitchen scraps\n        Leaves\n    [Water]\n      {{Drip hose}}\n"
        "    ))Slugs!((\n    \"`**Plan** the beds so that _tall_ plants do not shade the small`\"\n");
}
