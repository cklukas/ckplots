// ckplots tests — C4 diagrams
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include <cworks/microtest.hpp>

#include "cdiagram/error.hpp"
#include "scene_lines.hpp"
#include "scene_overlap.hpp"
#include "scene_probe.hpp"

using cplot::RectF;
using probe::drawn;
using probe::Drawing;

namespace {

RectF place(const Drawing& drawing, const std::string& id) {
    for (const cdiagram::DrawnRegion& region : drawing.regions)
        if (region.key == id && region.role != 1) return region.bounds;
    CHECK_NOTHING("no region for " + id, std::string());
    return {};
}
bool left_of(const RectF& a, const RectF& b) { return a.x + a.w <= b.x; }
bool above(const RectF& a, const RectF& b) { return a.y + a.h <= b.y; }
bool inside(const RectF& inner, const RectF& outer) {
    return inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.w <= outer.x + outer.w &&
           inner.y + inner.h <= outer.y + outer.h;
}
bool in(const Drawing& d, const std::string& text, const std::string& id) {
    const probe::Word* word = d.word(text);
    return word != nullptr && inside(word->box, place(d, id));
}

using Ends = std::vector<std::pair<std::string, std::string>>;

Drawing check_clean(const std::string& source, const Ends& ends) {
    Drawing drawing = drawn(source);
    CHECK_NOTHING(drawing.report(), source);
    CHECK_NOTHING(cdiagram_test::joined(cdiagram_test::line_problems(drawing, ends)), source);
    CHECK_NO_OVERLAPS(source);
    return drawing;
}

/// The arrowheads at the two ends of the first relation.
std::pair<bool, bool> heads(const Drawing& d) {
    std::pair<bool, bool> found{false, false};
    for (const cdiagram::DrawnRegion& region : d.regions) {
        if (region.key != "#0") continue;
        for (const probe::Shape& shape : d.shapes) {
            if (shape.kind != "polygon") continue;
            const auto at = [&](cplot::Point p) {
                return p.x > shape.box.x - 1.0 && p.x < shape.box.x + shape.box.w + 1.0 &&
                       p.y > shape.box.y - 1.0 && p.y < shape.box.y + shape.box.h + 1.0;
            };
            found.first = found.first || at(region.path.front());
            found.second = found.second || at(region.path.back());
        }
    }
    return found;
}

} // namespace

TEST_CASE("c4: a context diagram with nested boundaries") {
    const std::string source = R"mmd(C4Context
  title Context of the library system
  Enterprise_Boundary(town, "Town hall") {
    Person(reader, "Reader", "Somebody with a library card, and some books at home.")
    Person(clerk, "Clerk")
    Person_Ext(visitor, "Visitor", "without a card")
    System(catalogue, "Catalogue", "Finds books and lends them.")

    Enterprise_Boundary(cellar, "Cellar") {
      SystemDb_Ext(archive, "Archive", "All records since 1890.")
      System_Boundary(old, "Old wing") {
        System(cards, "Card index")
        System(film, "Microfilm", "A reader for microfilm.")
      }
      System_Ext(mail, "Mail system", "The mail server of the town.")
      SystemDb(stock, "Stock", "What is on the shelves.")
      Boundary(depot, "Depot", "building") {
        SystemQueue(returns, "Returns", "Books that came back.")
        SystemQueue_Ext(orders, "Orders", "Books that are to come.")
      }
    }
  }
  BiRel(reader, catalogue, "Uses")
  BiRel(catalogue, mail, "Uses")
  Rel(catalogue, archive, "Sends reminders", "SMTP")
  Rel(mail, clerk, "Sends reminders to")
)mmd";
    const Drawing d = check_clean(source, {{"reader", "catalogue"}, {"catalogue", "mail"},
                                           {"catalogue", "archive"}, {"mail", "clerk"}});
    for (const char* id : {"reader", "clerk", "visitor", "catalogue", "cellar"})
        CHECK(inside(place(d, id), place(d, "town")));
    for (const char* id : {"archive", "mail", "stock", "old", "depot"})
        CHECK(inside(place(d, id), place(d, "cellar")));
    for (const char* id : {"cards", "film"}) CHECK(inside(place(d, id), place(d, "old")));
    CHECK(!inside(place(d, "archive"), place(d, "old")));
    // Statement order, four in a row; the nested boundaries come below.
    CHECK(left_of(place(d, "reader"), place(d, "clerk")) && left_of(place(d, "clerk"), place(d, "visitor")));
    CHECK(above(place(d, "reader"), place(d, "cellar")));
    CHECK(above(place(d, "archive"), place(d, "old")) && above(place(d, "mail"), place(d, "depot")));
    // What each element is, its name and its description.
    CHECK(in(d, "\xC2\xABperson\xC2\xBB", "reader") && in(d, "Reader", "reader"));
    CHECK(in(d, "\xC2\xAB" "external_person\xC2\xBB", "visitor"));
    CHECK(in(d, "\xC2\xAB" "external_system_db\xC2\xBB", "archive"));
    CHECK(in(d, "\xC2\xABsystem_queue\xC2\xBB", "returns"));
    CHECK(d.shows("[ENTERPRISE]") && d.shows("[SYSTEM]") && d.shows("[building]"));
    CHECK(d.shows("[SMTP]"));
}

TEST_CASE("c4: containers and components show their technology") {
    const Drawing d = check_clean(R"mmd(C4Container
  Person(reader, "Reader")
  Container_Boundary(web, "Web catalogue") {
    Container(page, "Search page", "HTML, CSS", "Looks for a title")
    Container_Ext(maps, "Map", "a service", "Shows the shelf")
    ContainerDb(db, "Database", "SQL", "Titles & authors")
    ContainerQueue(jobs, "Jobs", "AMQP")
  }
  Rel(reader, page, "Searches", "HTTPS")
  Rel(page, db, "Reads", "async, JDBC", "only titles")
)mmd", {{"reader", "page"}, {"page", "db"}});
    CHECK(in(d, "[HTML, CSS]", "page") && in(d, "Looks for a title", "page"));
    CHECK(in(d, "\xC2\xAB" "container_db\xC2\xBB", "db") && in(d, "Titles & authors", "db"));
    CHECK(d.shows("[async, JDBC]") && d.shows("only titles"));
    const Drawing c = check_clean("C4Component\n  Component(a, \"Sign in\", \"C++\", \"Checks a password\")\n"
                                  "  ComponentDb(b, \"Users\")\n  ComponentQueue_Ext(c, \"Log\")\n  Rel_Back(a, b, \"Reads\")\n",
                                  {{"a", "b"}});
    CHECK(in(c, "\xC2\xAB" "component\xC2\xBB", "a") && in(c, "\xC2\xAB" "external_component_queue\xC2\xBB", "c"));
}

TEST_CASE("c4: a dynamic diagram numbers its relations in the order of the source") {
    const Drawing d = check_clean(R"mmd(C4Dynamic
  ContainerDb(db, "Database", "SQL")
  Container(page, "Page", "JavaScript")
  Container_Boundary(api, "API") {
    Component(login, "Sign-in", "C++")
  }
  Rel(page, login, "Sends the password to", "JSON/HTTPS")
  RelIndex(7, login, db, "Asks for the user", "SQL")
)mmd", {{"page", "login"}, {"login", "db"}});
    CHECK(d.mentions("1: Sends the password"));
    CHECK(d.mentions("2: Asks for the user"));
    CHECK(!d.mentions("7"));
}

TEST_CASE("c4: deployment nodes nest and have solid frames") {
    const Drawing d = check_clean(R"mmd(C4Deployment
  Deployment_Node(phone, "A reader's phone", "Android") {
    Container(app, "App", "Kotlin")
  }
  Deployment_Node(rack, "Rack", "19 inch", "In the cellar") {
    Node(vm, "Machine 1", "Linux") {
      Node_L(tom, "Server", "nginx") { Container(api, "API") }
    }
    Node_R(spare, "Machine 2") {
      ContainerDb(db, "Database")
    }
  }
  Rel(app, api, "Calls")
  Rel(api, db, "Reads")
)mmd", {{"app", "api"}, {"api", "db"}});
    CHECK(inside(place(d, "api"), place(d, "tom")) && inside(place(d, "tom"), place(d, "vm")));
    CHECK(inside(place(d, "vm"), place(d, "rack")) && inside(place(d, "db"), place(d, "spare")));
    CHECK(d.shows("[Android]") && d.shows("In the cellar"));
    for (const probe::Shape& shape : d.shapes)
        if (shape.box.w == place(d, "rack").w && shape.box.h == place(d, "rack").h) CHECK(shape.style.dash.empty());
    // Node_R has its title at the right.
    const probe::Word* title = d.word("Machine 2");
    CHECK(title != nullptr);
    if (title != nullptr) {
        const RectF frame = place(d, "spare");
        CHECK(title->box.x + title->box.w / 2.0 > frame.x + frame.w / 2.0);
    }
}

TEST_CASE("c4: which end of a relation has an arrowhead") {
    const auto relation = [](const std::string& macro) {
        return heads(drawn("C4Context\n  System(a, \"A\")\n  System(b, \"B\")\n  " + macro + "(a, b, \"x\")\n"));
    };
    CHECK(relation("Rel") == std::pair(false, true));
    CHECK(relation("Rel_Back") == std::pair(true, false));
    CHECK(relation("BiRel") == std::pair(true, true));
    for (const char* macro : {"Rel_R", "Rel_Right"}) CHECK(relation(macro) == std::pair(false, true));
}

TEST_CASE("c4: a direction chooses the side, and one that does not hold is reported") {
    const std::string body = "C4Context\n  System(a, \"A\")\n  System(b, \"B\")\n  System(c, \"C\")\n"
                             "  UpdateLayoutConfig($c4ShapeInRow=\"2\")\n";
    const auto path = [](const Drawing& d) {
        for (const cdiagram::DrawnRegion& region : d.regions)
            if (region.key == "#0") return region.path;
        return std::vector<cplot::Point>{};
    };
    const Drawing right = drawn(body + "  Rel_R(a, b, \"x\")\n");
    CHECK_NOTHING(right.report(), std::string());
    CHECK(std::abs(path(right).front().x - place(right, "a").x - place(right, "a").w) < 1.0);
    const Drawing down = drawn(body + "  Rel_Down(a, c, \"x\")\n");
    CHECK_NOTHING(down.report(), std::string());
    CHECK(std::abs(path(down).front().y - place(down, "a").y - place(down, "a").h) < 1.0);
    for (const char* wrong : {"Rel_U", "Rel_Up", "Rel_L", "Rel_Left"}) {
        const Drawing d = drawn(body + "  " + wrong + "(a, c, \"x\")\n");
        CHECK(d.reports("C4 (line 6): 'c' does not stand") || d.reports("(line 6): 'c' does not stand"));
        CHECK_LINES(d, {{"a", "c"}});
    }
}

TEST_CASE("c4: a relation may end at a boundary") {
    const Drawing d = check_clean("C4Context\n  Person(p, \"P\")\n  System_Boundary(s, \"S\") {\n    System(a, \"A\")\n  }\n"
                                  "  Rel(p, s, \"Uses\")\n",
                                  {{"p", "s"}});
    CHECK(d.shows("Uses"));
}

TEST_CASE("c4: parameters by name, in any order") {
    const Drawing d = drawn("C4Container\n"
                            "  Container(a, $techn=\"Go\", $descr=\"Does, things (well)\", $label=\"Name\")\n"
                            "  Container(b, \"B\", $link=\"https://example.org/b\", $tags=\"v1\", $sprite=\"img\")\n"
                            "  Rel(a, b, $techn=\"HTTP\", $label=\"calls\")\n  Rel(a, b, \"x\", $colour=\"red\")\n");
    CHECK(in(d, "Name", "a") && in(d, "[Go]", "a") && d.mentions("Does, things (well)"));
    CHECK(d.shows("calls") && d.shows("[HTTP]"));
    CHECK_EQ(cplot::collect_links(d.scene).size(), 1U);
    CHECK(d.reports("(line 3): '$tags'") && d.reports("(line 3): '$sprite'"));
    CHECK(d.reports("(line 5): '$colour'"));
    CHECK_EQ(d.diagnostics.size(), 3U);
}

TEST_CASE("c4: styles of elements, boundaries and relations") {
    const std::string body = "C4Context\n  System(a, \"A\")\n  Boundary(z, \"Zone\") {\n    System(b, \"B\")\n  }\n"
                             "  Rel(a, b, \"calls\")\n";
    const Drawing d = drawn(body +
        "  UpdateElementStyle(a, $bgColor=\"#102030\", $fontColor=\"#FFEEDD\", $borderColor=\"#FF0000\")\n"
        "  UpdateElementStyle(z, $borderColor=\"#00AA00\")\n"
        "  UpdateRelStyle(a, b, $textColor=\"#AA0000\", $lineColor=\"#0000AA\")\n");
    CHECK_NOTHING(d.report(), std::string());
    const probe::Shape* const box = d.box_of("A");
    CHECK(box != nullptr && *box->style.fill == cplot::Color::rgb(0x102030) && *box->style.stroke == cplot::Color::rgb(0xFF0000));
    CHECK(d.word("A")->color == cplot::Color::rgb(0xFFEEDD));
    CHECK(d.word("calls")->color == cplot::Color::rgb(0xAA0000));
    CHECK(std::any_of(d.shapes.begin(), d.shapes.end(), [](const probe::Shape& s) {
        return s.kind == "polyline" && s.style.stroke == cplot::Color::rgb(0x0000AA);
    }));
    CHECK(std::any_of(d.shapes.begin(), d.shapes.end(), [](const probe::Shape& s) {
        return s.kind == "path" && s.style.stroke == cplot::Color::rgb(0x00AA00);
    }));
    const Drawing wrong = drawn(body + "  UpdateElementStyle(ghost, $bgColor=\"red\")\n  UpdateRelStyle(b, a, $lineColor=\"red\")\n"
                                       "  UpdateElementStyle(a, $bgColor=\"no colour\", $shape=\"RoundedBoxShape()\")\n");
    CHECK(wrong.reports("(line 7): there is no element 'ghost'"));
    CHECK(wrong.reports("(line 8): there is no relation from 'b' to 'a'"));
    CHECK(wrong.reports("(line 9): unrecognized colour 'no colour'") && wrong.reports("(line 9): '$shape'"));
}

TEST_CASE("c4: a label moves by its offset, as far as there is room") {
    const std::string body = "C4Context\n  System(a, \"A\")\n  System(b, \"B\")\n  Rel(a, b, \"calls\")\n";
    const Drawing still = drawn(body);
    const Drawing moved = drawn(body + "  UpdateRelStyle(a, b, $offsetY=\"-20\", $offsetX=\"0\")\n");
    CHECK_NOTHING(moved.report(), std::string());
    CHECK_APPROX_EPS(moved.word("calls")->box.y, still.word("calls")->box.y - 20.0, 0.01);
    const std::string far = body + "  UpdateRelStyle(a, b, $offsetX=\"400\", $offsetY=\"0\")\n";
    CHECK_NO_OVERLAPS(far);
}

TEST_CASE("c4: a moved label stays closest to its own line") {
    // 100 px down from the upper line is where the lower one runs.
    for (const char* offset : {"60", "90", "120", "150", "200"}) {
        const Drawing d = drawn("C4Context\n  System(a, \"A\")\n  System(b, \"B\")\n  System(c, \"C\")\n  System(d, \"D\")\n"
                                "  Rel(a, b, \"upper\")\n  Rel(c, d, \"lower\")\n  UpdateLayoutConfig($c4ShapeInRow=\"2\")\n"
                                "  UpdateRelStyle(a, b, $offsetY=\"" + std::string(offset) + "\")\n");
        const cplot::RectF label = d.word("upper")->box;
        std::vector<double> distances;
        for (const cdiagram::DrawnRegion& region : d.regions)
            if (region.role == 1) distances.push_back(std::abs(region.path.front().y - label.y - label.h / 2.0));
        CHECK_EQ(distances.size(), 2U);
        CHECK(distances[0] + 5.0 < distances[1]);
        CHECK(distances[0] < 30.0);
    }
}

TEST_CASE("c4: no text of a queue lies on its visible end") {
    const Drawing d = drawn("C4Context\n  SystemQueue(q, \"A queue with a name that needs several lines\", \"Everything that waits here has a long description as well.\")\n");
    const RectF box = place(d, "q");
    CHECK(!d.words.empty());
    for (const probe::Word& word : d.words) {
        CHECK(word.box.x > box.x + 6.0);
        CHECK(word.box.x + word.box.w < box.x + box.w - 18.0);
    }
}

TEST_CASE("c4: the settings of the configuration") {
    const std::string body = "C4Context\n  System(a, \"A system with a name of many words in one line\", \"And a description that is as long as that\")\n"
                             "  System(b, \"B\")\n  System(c, \"C\")\n  Rel(a, b, \"a relation with a text of many words as well\")\n";
    const Drawing wrapped = drawn(body);
    CHECK(!wrapped.shows("A system with a name of many words in one line"));
    const Drawing wide = drawn("---\nconfig:\n  c4:\n    wrap: false\n    c4ShapeInRow: 2\n---\n" + body);
    CHECK_NOTHING(wide.report(), body);
    CHECK(wide.shows("A system with a name of many words in one line") && wide.shows("a relation with a text of many words as well"));
    CHECK(in(wide, "A system with a name of many words in one line", "a"));
    CHECK(above(place(wide, "a"), place(wide, "c")));
    const Drawing wrong = drawn("---\nconfig:\n  c4:\n    c4BoundaryInRow: 0\n    c4ShapeMargin: 7\n---\n" + body);
    CHECK(wrong.reports("c4BoundaryInRow has to be a number from 1") && wrong.reports("c4ShapeMargin"));
}

TEST_CASE("c4: the numbers of elements and boundaries in a row") {
    const std::string four = "  System(a, \"A\")\n  System(b, \"B\")\n  System(c, \"C\")\n"
                             "  Boundary(x, \"X\") {\n  }\n  Boundary(y, \"Y\") {\n  }\n";
    const Drawing d = drawn("C4Context\n" + four);
    CHECK_NOTHING(d.report(), std::string());
    CHECK(left_of(place(d, "b"), place(d, "c")) && left_of(place(d, "x"), place(d, "y")));
    const Drawing one = drawn("C4Context\n" + four + "  UpdateLayoutConfig($c4ShapeInRow=\"2\", $c4BoundaryInRow=\"1\")\n");
    CHECK(above(place(one, "a"), place(one, "c")) && above(place(one, "x"), place(one, "y")));
    CHECK(drawn("C4Context\n" + four + "  UpdateLayoutConfig(\"0\", \"many\")\n").reports("(line 9): c4ShapeInRow"));
}

TEST_CASE("c4: what cannot be read is reported with its line") {
    const Drawing d = drawn("C4Context\n  System(a, \"A\")\n  Prson(b, \"B\")\n  System(a, \"Again\")\n  Rel(a, ghost, \"x\")\n"
                            "  System(c, \"C\"\n  }\n  {\n  AddElementTag(\"v1\", $bgColor=\"red\")\n  Lay_D(a, a)\n  Rel(a)\n  System()\n"
                            "  Boundary(z, \"Z\") {\n");
    CHECK(d.reports("(line 3): unrecognized statement 'Prson"));
    CHECK(d.reports("(line 4): 'a' is already declared"));
    CHECK(d.reports("(line 5): there is no element 'ghost'"));
    CHECK(d.reports("(line 6)"));
    CHECK(d.reports("(line 7): '}' closes nothing"));
    CHECK(d.reports("(line 8): '{' without a boundary"));
    CHECK(d.reports("(line 9): 'AddElementTag'") && d.reports("(line 10): 'Lay_D'"));
    CHECK(d.reports("(line 11): Rel needs two elements") && d.reports("(line 12): System needs an alias"));
    CHECK(d.reports("(line 13): 'z' has no closing '}'"));
    CHECK_LINES(d, {});
}

TEST_CASE("c4: long texts wrap inside their box") {
    const std::string source = "C4Context\n  System(a, \"A system whose name takes several lines of its box\", "
                               "\"Averyveryveryverylongwordwithoutanyspacesinitthatisbroken and then some more text to wrap.\")\n"
                               "  System(b, \"B\")\n  Rel(a, b, \"A relation with a long label that wraps as well\", \"and a technology\")\n";
    const Drawing d = check_clean(source, {{"a", "b"}});
    CHECK_APPROX(place(d, "a").h, place(d, "b").h);
}

TEST_CASE("c4: every text is readable in every style") {
    const std::string source = "C4Container\n  Person(a, \"Pa\", \"d1\")\n  Person_Ext(b, \"Pb\", \"d2\")\n  System(c, \"Sc\", \"d3\")\n"
                               "  System_Ext(d, \"Sd\", \"d4\")\n  Container(e, \"Ce\", \"t\", \"d5\")\n  Container_Ext(f, \"Cf\", \"t\", \"d6\")\n"
                               "  Component(g, \"Cg\", \"t\", \"d7\")\n  Component_Ext(h, \"Ch\", \"t\", \"d8\")\n"
                               "  System(i, \"Own\", \"d9\")\n  UpdateElementStyle(i, $bgColor=\"yellow\")\n";
    for (const auto mode : {cdiagram::ThemeMode::Light, cdiagram::ThemeMode::Dark, cdiagram::ThemeMode::Grayscale})
        for (const bool strong : {false, true}) {
            cdiagram::RenderOptions options;
            options.mode = mode;
            options.theme.increased_contrast = strong;
            const Drawing d = drawn(source, options);
            // Several elements share a text («system»), so by place, not by text.
            const auto behind = [&](const probe::Word& word) {
                const probe::Shape* best = nullptr;
                const double x = word.box.x + word.box.w / 2.0, y = word.box.y + word.box.h / 2.0;
                for (const probe::Shape& shape : d.shapes)
                    if (shape.style.fill && x > shape.box.x && x < shape.box.x + shape.box.w && y > shape.box.y &&
                        y < shape.box.y + shape.box.h &&
                        (best == nullptr || shape.box.w * shape.box.h < best->box.w * best->box.h))
                        best = &shape;
                return best;
            };
            for (const probe::Word& word : d.words) {
                const probe::Shape* const box = behind(word);
                CHECK(box != nullptr);
                if (box == nullptr) continue;
                CHECK_NOTHING(probe::contrast(word.color, *box->style.fill) >= 4.5 ? "" : word.text + " is unreadable", source);
            }
        }
}

TEST_CASE("c4: any set of relations is drawn without a false one") {
    std::uint32_t state = 99;
    const auto roll = [&](int sides) {
        state = state * 1664525U + 1013904223U;
        return static_cast<int>((state >> 16U) % static_cast<std::uint32_t>(sides));
    };
    for (int round = 0; round < 60; ++round) {
        std::string source = "C4Context\n";
        std::vector<std::string> ids;
        int open = 0;
        for (int i = 0, n = 3 + roll(9); i < n; ++i) {
            if (roll(4) == 0 && open < 3) {
                source += "Boundary(z" + std::to_string(i) + ", \"Zone " + std::to_string(i) + "\") {\n";
                ++open;
            }
            const char* macros[] = {"System", "SystemDb", "SystemQueue", "Person"};
            ids.push_back("s" + std::to_string(i));
            source += std::string(macros[roll(4)]) + "(" + ids.back() + ", \"Name " + std::to_string(i) + "\")\n";
            if (open > 0 && roll(3) == 0) {
                source += "}\n";
                --open;
            }
        }
        for (; open > 0; --open) source += "}\n";
        Ends ends;
        for (int k = 0, n = roll(12); k < n; ++k) {
            ends.push_back({ids[static_cast<std::size_t>(roll(static_cast<int>(ids.size())))],
                            ids[static_cast<std::size_t>(roll(static_cast<int>(ids.size())))]});
            source += "Rel(" + ends.back().first + ", " + ends.back().second + ", \"does it " + std::to_string(k) + "\")\n";
        }
        (void)check_clean(source, ends);
    }
}

TEST_CASE("c4: what is written twice is reported, and the last counts") {
    const Drawing d = drawn("C4Context\n  title One\n  title Two\n  System(a, \"A\", \"first\", $descr=\"second\")\n"
                            "  UpdateLayoutConfig($c4ShapeInRow=\"2\")\n  UpdateLayoutConfig($c4ShapeInRow=\"3\")\n");
    CHECK(d.reports("(line 3): 'title' stands in line 2 already"));
    CHECK(d.reports("(line 4): System has 'descr' twice; 'second' counts, not 'first'"));
    CHECK(d.reports("(line 6): 'c4ShapeInRow' stands in line 5 already"));
    CHECK(d.shows("second") && !d.mentions("first"));
}
