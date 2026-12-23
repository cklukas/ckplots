// ckplots cdiagram — gitGraph, zenuml and requirementDiagram
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Every construct of Mermaid's syntax for these types, checked by what the
// picture says.

#include <cworks/microtest.hpp>

#include <algorithm>
#include <string>
#include <vector>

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

/// Where commit `index` stands.
cplot::Point commit(const Drawing& picture, std::size_t index) {
    const std::string key = "#" + std::to_string(index);
    for (const auto& region : picture.regions)
        if (region.key == key) return {middle_x(region.bounds), middle_y(region.bounds)};
    return {-1.0, -1.0};
}

} // namespace

// -- gitGraph ----------------------------------------------------------------------

TEST_CASE("gitGraph: commands as git would carry them out") {
    const Drawing picture = drawn(
        "gitGraph\n  commit id: \"start\"\n  branch \"feature/x\"\n  commit type: HIGHLIGHT id: \"work\"\n"
        "  switch main\n  commit tag: \"v1\" tag: \"stable\"\n"
        "  merge feature/x id: \"join\" tag: \"v2\" type: REVERSE\n");
    CHECK_EQ(picture.report(), "");
    for (const char* text : {"main", "feature/x", "start", "work", "join", "v1", "stable", "v2"})
        CHECK(picture.shows(text));
    REQUIRE(picture.regions.size() == 4u);
    // Time goes right; the branch has a lane of its own under main.
    for (std::size_t i = 1; i < 4; ++i) CHECK(commit(picture, i - 1).x < commit(picture, i).x);
    CHECK_APPROX(commit(picture, 0).y, commit(picture, 2).y);
    CHECK_APPROX(commit(picture, 0).y, commit(picture, 3).y);
    CHECK(commit(picture, 1).y > commit(picture, 0).y);
    CHECK_APPROX_EPS(middle_y(at(picture, "feature/x")), commit(picture, 1).y, 0.5);
    // Tags stand above their commit, ids below.
    CHECK(at(picture, "v1").y < commit(picture, 2).y);
    CHECK(at(picture, "stable").y < at(picture, "v1").y);
    CHECK(at(picture, "start").y > commit(picture, 0).y);
    CHECK_EQ(picture.overlapping_words(), "");
}

TEST_CASE("gitGraph: lanes follow order, then the order of creation") {
    const Drawing picture = drawn(
        "---\nconfig:\n  gitGraph:\n    mainBranchName: trunk\n    mainBranchOrder: 2\n---\n"
        "gitGraph\n  commit\n  branch last order: 3\n  branch one\n  branch two\n"
        "  branch first order: 1\n");
    CHECK_EQ(picture.report(), "");
    const char* const lanes[] = {"one", "two", "first", "trunk", "last"};
    for (std::size_t i = 1; i < 5; ++i) CHECK(at(picture, lanes[i - 1]).y < at(picture, lanes[i]).y);
}

TEST_CASE("gitGraph: TB runs down and BT up") {
    const std::string body = "\n  commit id: \"a\"\n  branch dev\n  commit id: \"b\" tag: \"t\"\n";
    const Drawing down = drawn("gitGraph TB:" + body);
    CHECK_EQ(down.report(), "");
    CHECK(commit(down, 0).y < commit(down, 1).y);
    CHECK(commit(down, 0).x < commit(down, 1).x);
    CHECK(at(down, "main").y < commit(down, 0).y);
    CHECK(at(down, "b").x < commit(down, 1).x);
    CHECK(at(down, "t").x < at(down, "b").x);
    const Drawing up = drawn("gitGraph BT:" + body);
    CHECK_EQ(up.report(), "");
    CHECK(commit(up, 0).y > commit(up, 1).y);
    CHECK(at(up, "main").y > commit(up, 0).y);
    for (const Drawing* picture : {&down, &up}) {
        CHECK_EQ(picture->overlapping_words(), "");
        CHECK_EQ(picture->words_outside(), "");
    }
    CHECK(drawn("gitGraph XX:" + body).reports("XX"));
}

TEST_CASE("gitGraph: parallelCommits puts commits beside each other") {
    const std::string body =
        "gitGraph\n  commit\n  branch a\n  commit\n  checkout main\n  branch b\n  commit\n  commit\n";
    CHECK(commit(drawn(body), 1).x < commit(drawn(body), 2).x);
    const Drawing parallel =
        drawn("---\nconfig:\n  gitGraph:\n    parallelCommits: true\n---\n" + body);
    CHECK_EQ(parallel.report(), "");
    CHECK_APPROX(commit(parallel, 1).x, commit(parallel, 2).x);
    CHECK(commit(parallel, 3).x > commit(parallel, 2).x);
}

TEST_CASE("gitGraph: a cherry-pick says where it comes from") {
    const std::string body =
        "gitGraph\n  commit id: \"base\"\n  branch dev\n  commit id: \"fix\"\n  branch deep\n"
        "  commit id: \"d\"\n  checkout dev\n  merge deep id: \"mix\"\n  checkout main\n  commit\n";
    const Drawing plain = drawn(body + "  cherry-pick id: \"fix\"\n");
    CHECK_EQ(plain.report(), "");
    CHECK(plain.shows("cherry-pick:fix"));
    CHECK_EQ(plain.regions.size(), 6u);
    CHECK(!drawn(body + "  cherry-pick id: \"fix\" tag: \"\"\n").mentions("cherry-pick"));
    // Of a merge, the parent the change is measured against must be named.
    CHECK(drawn(body + "  cherry-pick id: \"mix\"\n").reports("parent"));
    CHECK(drawn(body + "  cherry-pick id: \"mix\" parent: \"base\"\n").reports("no parent"));
    const Drawing merge = drawn(body + "  cherry-pick id: \"mix\" parent: \"d\"\n");
    CHECK_EQ(merge.report(), "");
    CHECK(merge.shows("cherry-pick:mix|parent:d"));
}

TEST_CASE("gitGraph: a command git would refuse is told and changes nothing") {
    struct Case {
        const char* command;
        const char* told;
    };
    for (const Case& one : {Case{"checkout nowhere", "nowhere"}, Case{"merge nowhere", "nowhere"},
                            Case{"merge main", "itself"}, Case{"branch main", "exists"},
                            Case{"cherry-pick id: \"a\"", "own branch"},
                            Case{"commit size: 3", "size"}, Case{"commit id:", "no value"},
                            Case{"commit \"some words\"", "some words"},
                            Case{"branch b order: x", "'x'"}}) {
        const Drawing picture =
            drawn("gitGraph\n  commit id: \"a\"\n  " + std::string(one.command) + "\n");
        CHECK(picture.reports("line 3"));
        CHECK(picture.reports(one.told));
    }
}

TEST_CASE("gitGraph: long ids lean instead of meeting, and stay in the picture") {
    std::string source = "gitGraph\n";
    for (int i = 0; i < 6; ++i)
        source += "  commit id: \"a-rather-long-commit-name-" + std::to_string(i) + "\"\n";
    const Drawing leaning = drawn(source);
    CHECK_EQ(leaning.words_outside(), "");
    const Drawing level =
        drawn("---\nconfig:\n  gitGraph:\n    rotateCommitLabel: false\n---\n" + source);
    CHECK(level.scene.width > leaning.scene.width);
    CHECK_EQ(level.overlapping_words(), "");
    CHECK_EQ(level.words_outside(), "");
    CHECK(!drawn("---\nconfig:\n  gitGraph:\n    showCommitLabel: false\n---\n" + source)
               .mentions("rather"));
}

TEST_CASE("gitGraph: no line of a branch or a merge runs through an id") {
    const Drawing picture = drawn(
        "gitGraph\n  commit id: \"root\"\n  branch side\n  commit id: \"left\"\n"
        "  branch deep\n  commit id: \"far\"\n  checkout side\n  merge deep id: \"back\"\n"
        "  checkout main\n  merge side id: \"home\"\n");
    for (const char* id : {"root", "left", "far", "back", "home"}) {
        const cplot::RectF& box = at(picture, id);
        for (const probe::Shape& shape : picture.shapes) {
            if (!shape.style.stroke || shape.style.stroke_width < 2.0 || shape.style.fill) continue;
            for (std::size_t i = 1; i < shape.points.size(); ++i)
                CHECK(!probe::Drawing::overlap(
                    probe::bounds_of({shape.points[i - 1], shape.points[i]}), box));
        }
    }
}

TEST_CASE("gitGraph: nothing lies on anything else, in every direction") {
    const std::string body =
        "\n  commit id: \"root\" tag: \"v1.0\"\n  branch side\n  commit id: \"left\"\n"
        "  branch deep\n  commit id: \"far\" type: REVERSE\n  checkout side\n"
        "  merge deep id: \"back\" tag: \"v1.1\"\n  checkout main\n  cherry-pick id: \"left\"\n"
        "  merge side id: \"home\" tag: \"v2.0\" tag: \"stable\"\n";
    for (const char* head : {"gitGraph", "gitGraph TB:", "gitGraph BT:",
                             "%%{init: {'gitGraph': {'parallelCommits': true}}}%%\ngitGraph"})
        CHECK_NO_OVERLAPS(head + body);
}

TEST_CASE("gitGraph: branch names read well on their colour") {
    std::string source = "gitGraph\n  commit\n";
    for (int i = 0; i < 9; ++i) source += "  branch b" + std::to_string(i) + "\n  commit\n";
    cdiagram::RenderOptions dark;
    dark.mode = cdiagram::ThemeMode::Dark;
    for (const Drawing& picture : {drawn(source), drawn(source, dark)})
        for (int i = 0; i < 9; ++i) {
            const std::string name = "b" + std::to_string(i);
            REQUIRE(picture.box_of(name) != nullptr);
            CHECK(probe::contrast(picture.word(name)->color, *picture.box_of(name)->style.fill) >=
                  4.5);
        }
}

// -- zenuml ------------------------------------------------------------------------

TEST_CASE("zenuml: calls nest, and return to whoever made them") {
    const Drawing picture = drawn(
        "zenuml\n  title Orders\n  @Actor Client\n  @Database Store\n"
        "  Client->Shop.order(id, 2) {\n    item = Store.find(id) {\n      check()\n    }\n"
        "    return \"done\"\n  }\n");
    CHECK_EQ(picture.report(), "");
    for (const char* text : {"Orders", "Client", "Store", "Shop", "order(id, 2)", "find(id)",
                             "check()", "item"})
        CHECK(picture.shows(text));
    // Top to bottom in the order of time.
    const char* const order[] = {"order(id, 2)", "find(id)", "check()", "item"};
    for (std::size_t i = 1; i < 4; ++i) CHECK(at(picture, order[i - 1]).y < at(picture, order[i]).y);
    // find goes from Shop to Store, so its text is between the two.
    const double shop = middle_x(at(picture, "Shop")), store = middle_x(at(picture, "Store"));
    CHECK_APPROX_EPS(middle_x(at(picture, "find(id)")), (shop + store) / 2.0, 8.0);
    CHECK_EQ(picture.overlapping_words(), "");
}

TEST_CASE("zenuml: a call from nowhere comes in from the left") {
    const Drawing picture = drawn("zenuml\n  Shop.open()\n  Bank.pay() {\n    Shop.close()\n  }\n");
    CHECK_EQ(picture.report(), "");
    CHECK_EQ(std::count_if(picture.regions.begin(), picture.regions.end(),
                           [](const auto& r) { return r.object_kind == "sequence.participant"; }),
             2);
    CHECK(at(picture, "open()").x < at(picture, "Shop").x + at(picture, "Shop").w);
    CHECK_EQ(picture.words_outside(), "");
    // With a starter, there is somebody it comes from.
    CHECK(drawn("zenuml\n  @Starter(User)\n  Shop.open()\n").shows("User"));
}

TEST_CASE("zenuml: fragments, with all of their parts") {
    const Drawing picture = drawn(
        "zenuml\n  A->B: hello\n  if(is_open) {\n    A->B: enter\n  } else if (late) {\n"
        "    A->B: ring\n  } else {\n    A->B: leave\n  }\n  while(more) { A.next() }\n"
        "  opt {\n    A->B: maybe\n  }\n  try {\n    A->B: risk\n  } catch (oops) {\n    B->A: fail\n"
        "  } finally {\n    A->B: tidy\n  }\n  par {\n    A->B: left\n    A->B: right\n  }\n");
    CHECK_EQ(picture.report(), "");
    for (const char* text : {"alt", "[is_open]", "[late]", "[else]", "loop", "[more]", "opt", "try",
                             "[catch oops]", "[finally]", "par", "enter", "ring", "leave",
                             "next()", "risk", "fail", "tidy", "left", "right"})
        CHECK(picture.shows(text));
    CHECK(at(picture, "[late]").y > at(picture, "enter").y);
    CHECK(at(picture, "[late]").y < at(picture, "ring").y);
    CHECK(at(picture, "[catch oops]").y < at(picture, "fail").y);
    CHECK_EQ(picture.overlapping_words(), "");
}

TEST_CASE("zenuml: names, creation, replies and comments") {
    const Drawing picture = drawn(
        "zenuml\n  // about nobody\n  A as Alice\n  Bob\n  group Back { C D }\n"
        "  // see **this**\n  A->Bob: hi { there }\n  @return\n  Bob->A: yes\n"
        "  @reply Bob->A: again\n  // note\n  x = new Thing(1) {\n    \"Big One\".run()\n  }\n"
        "  String s = C.name() // not shown\n");
    CHECK_EQ(picture.report(), "");
    for (const char* text : {"Alice", "Bob", "Back", "C", "D", "hi { there }", "yes", "again",
                             "x: Thing", "Big One", "run()", "s: String", "note"})
        CHECK(picture.shows(text));
    CHECK(!picture.mentions("not shown"));
    // A comment is Markdown.
    CHECK(picture.shows("this"));
    CHECK(picture.word("this")->font.weight == cplot::FontWeight::Bold);
    CHECK(at(picture, "note").y < at(picture, "x: Thing").y);
    // The new object stands where its creation reaches it, below the others.
    CHECK(at(picture, "x: Thing").y > at(picture, "again").y);
}

TEST_CASE("zenuml: what cannot be read is told with its line") {
    CHECK(drawn("zenuml\n  A->B: x\n  }\n").reports("line 3"));
    CHECK(drawn("zenuml\n  A.go() {\n    B.go()\n").reports("never closed"));
    CHECK(drawn("zenuml\n  A->B: x\n  %! what\n").reports("line 3"));
    CHECK(drawn("zenuml\n  @Lambda F\n  F.go()\n").reports("@Lambda"));
    CHECK(drawn("zenuml\n  A->B: x\n  return 5\n").reports("nobody"));
}

// -- requirementDiagram --------------------------------------------------------------

TEST_CASE("requirement: every kind, every field and both directions of a relation") {
    const std::string source =
        "requirementDiagram\n"
        "  requirement \"Top level\" {\n    id: R1\n    text: \"It shall **hold** &amp; last.\"\n"
        "    risk: High\n    verifymethod: Test\n  }\n"
        "  functionalRequirement f1 { id: 1.1 }\n  interfaceRequirement i1 { id: 1.2 }\n"
        "  performanceRequirement p1 { id: 1.3 }\n  physicalRequirement h1 { id: 1.4 }\n"
        "  designConstraint d1 { id: 1.5 }\n"
        "  element bench {\n    type: simulation\n    docRef: docs/bench\n  }\n"
        "  \"Top level\" - contains -> f1\n  f1 <- satisfies - bench\n  i1 - derives -> p1\n"
        "  h1 - refines -> d1\n  p1 - traces -> \"Top level\"\n  d1 - copies -> i1\n"
        "  bench - verifies -> h1\n";
    const Drawing picture = drawn(source);
    CHECK_EQ(picture.report(), "");
    CHECK_NO_OVERLAPS(source);
    for (const char* text : {"\xC2\xABRequirement\xC2\xBB", "\xC2\xAB" "Functional Requirement\xC2\xBB",
                             "\xC2\xABInterface Requirement\xC2\xBB",
                             "\xC2\xABPerformance Requirement\xC2\xBB",
                             "\xC2\xABPhysical Requirement\xC2\xBB", "\xC2\xAB" "Design Constraint\xC2\xBB",
                             "\xC2\xAB" "Element\xC2\xBB", "Top level", "ID: R1", "hold", "& last.", "Risk: High",
                             "Verification: Test", "Type: simulation", "Doc Ref: docs/bench",
                             "ID: 1.1", "\xC2\xAB" "contains\xC2\xBB", "\xC2\xAB" "satisfies\xC2\xBB"})
        CHECK(picture.shows(text));
    // Seven boxes, and a line for each of the seven relations.
    CHECK_EQ(picture.regions.size(), 14u);
    // `f1 <- satisfies - bench` runs from the bench to f1.
    CHECK(at(picture, "bench").y < at(picture, "f1").y);
}

TEST_CASE("requirement: direction and styles") {
    const std::string body =
        "requirement a:::hot { id: 1 }\nrequirement b { id: 2 }\na - traces -> b\n"
        "classDef hot fill:#ffdd00,stroke:#aa0000\nclassDef cold fill:#001133\nb:::cold\n"
        "element c { type: x }\nelement d { type: y }\nstyle c,d stroke-width:3px\n";
    const Drawing down = drawn("requirementDiagram\n" + body);
    CHECK_EQ(down.report(), "");
    CHECK(at(down, "a").y < at(down, "b").y);
    CHECK_EQ(down.box_of("a")->style.fill->hex(), "#FFDD00");
    CHECK_EQ(down.box_of("b")->style.fill->hex(), "#001133");
    CHECK(probe::contrast(down.word("b")->color, *down.box_of("b")->style.fill) >= 4.5);
    CHECK_APPROX(down.box_of("d")->style.stroke_width, 3.0);
    const Drawing right = drawn("requirementDiagram\ndirection LR\n" + body);
    CHECK_EQ(right.report(), "");
    CHECK(middle_x(at(right, "a")) < middle_x(at(right, "b")));
    const Drawing up = drawn("requirementDiagram\ndirection BT\n" + body);
    CHECK(at(up, "a").y > at(up, "b").y);
    for (const char* way : {"TB", "BT", "LR", "RL"})
        CHECK_NO_OVERLAPS("requirementDiagram\ndirection " + std::string(way) + "\n" + body +
                          "a - contains -> c\na - contains -> d\nd - satisfies -> b\n"
                          "b - refines -> b\n");
}

TEST_CASE("requirement: unknown fields, values and names are told") {
    const std::string head = "requirementDiagram\nrequirement a {\n";
    CHECK(drawn(head + "  colour: red\n}\n").reports("line 3"));
    CHECK(drawn(head + "  risk: huge\n}\n").reports("huge"));
    CHECK(drawn(head + "}\na - traces -> ghost\n").reports("ghost"));
    CHECK(drawn(head + "}\na - likes -> a\n").reports("line 4"));
    CHECK(drawn(head + "  id: 1\n").reports("never closed"));
}
