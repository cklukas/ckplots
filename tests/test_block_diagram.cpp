// ckplots tests — block diagrams
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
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
std::size_t blocks(const Drawing& d) {
    return static_cast<std::size_t>(std::count_if(d.regions.begin(), d.regions.end(),
                                                  [](const auto& region) { return region.role == 0; }));
}
bool left_of(const RectF& a, const RectF& b) { return a.x + a.w <= b.x + 0.01; }
bool above(const RectF& a, const RectF& b) { return a.y + a.h <= b.y + 0.01; }
bool same_row(const RectF& a, const RectF& b) { return std::abs(a.y + a.h / 2.0 - b.y - b.h / 2.0) < 0.5; }
bool near(double a, double b) { return std::abs(a - b) < 0.02; }
bool inside(const RectF& inner, const RectF& outer) {
    return inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.w <= outer.x + outer.w &&
           inner.y + inner.h <= outer.y + outer.h;
}

using Ends = std::vector<std::pair<std::string, std::string>>;

Drawing check_clean(const std::string& source, const Ends& ends = {}) {
    Drawing drawing = drawn(source);
    CHECK_NOTHING(drawing.report(), source);
    CHECK_NOTHING(cdiagram_test::joined(cdiagram_test::line_problems(drawing, ends)), source);
    CHECK_NO_OVERLAPS(source);
    return drawing;
}

} // namespace

TEST_CASE("block: without columns all blocks stand in one row") {
    for (const char* header : {"block", "block-beta"}) {
        const Drawing d = check_clean(std::string(header) + "\n  a b c\n");
        CHECK(left_of(place(d, "a"), place(d, "b")) && left_of(place(d, "b"), place(d, "c")));
        CHECK(same_row(place(d, "a"), place(d, "c")));
        CHECK(near(place(d, "a").w, place(d, "b").w) && near(place(d, "a").h, place(d, "c").h));
    }
    const Drawing d = check_clean("block\n  columns auto\n  a b\n  c\n");
    CHECK(same_row(place(d, "a"), place(d, "c")));
}

TEST_CASE("block: columns, widths and long texts") {
    const Drawing d = check_clean("block\n  columns 3\n  a[\"A label\"] b:2 c:2 d\n");
    CHECK(same_row(place(d, "a"), place(d, "b")) && same_row(place(d, "c"), place(d, "d")));
    CHECK(above(place(d, "a"), place(d, "c")));
    CHECK(near(place(d, "a").w, place(d, "d").w) && near(place(d, "b").w, place(d, "c").w));
    CHECK(place(d, "b").w > 2.0 * place(d, "a").w);
    CHECK(near(place(d, "a").x, place(d, "c").x) && near(place(d, "b").x + place(d, "b").w, place(d, "d").x + place(d, "d").w));
}

TEST_CASE("block: spaces leave cells empty") {
    const Drawing d = check_clean("block\n  columns 3\n  a space b\n  c   d   e\n  space:2 f\n");
    CHECK_EQ(blocks(d), 6U);
    CHECK(near(place(d, "b").x, place(d, "e").x) && near(place(d, "f").x, place(d, "e").x));
    CHECK(!d.mentions("space"));
    CHECK(check_clean("block\n  ida space:3 idb idc\n").regions.size() == 3U);
}

TEST_CASE("block: composite blocks hold a grid of their own") {
    const Drawing d = check_clean("block\n  block\n    d\n  end\n  a[\"wide A\"]\n");
    CHECK_EQ(blocks(d), 2U);
    CHECK(left_of(place(d, "d"), place(d, "a")));
    const Drawing n = check_clean("block\n  columns 3\n  a:3\n  block:group1:2\n    columns 2\n    h i j k\n  end\n  g\n"
                                  "  block:group2:3\n    %% as wide as all of it\n    l m n o p q r\n  end\n");
    for (const char* id : {"h", "i", "j", "k"}) CHECK(inside(place(n, id), place(n, "group1")));
    for (const char* id : {"l", "r"}) CHECK(inside(place(n, id), place(n, "group2")));
    CHECK(!inside(place(n, "g"), place(n, "group1")) && same_row(place(n, "group1"), place(n, "g")));
    CHECK(above(place(n, "h"), place(n, "j")) && same_row(place(n, "h"), place(n, "i")));
    CHECK(same_row(place(n, "l"), place(n, "r")));
    CHECK(near(place(n, "a").w, place(n, "group2").w));
}

TEST_CASE("block: composites nest and may have a title") {
    const Drawing d = check_clean("block\n  block:outer[\"The outer one\"]\n    a\n    block:inner\n      b c\n    end\n  end\n");
    CHECK(inside(place(d, "inner"), place(d, "outer")) && inside(place(d, "b"), place(d, "inner")));
    CHECK(d.shows("The outer one") && !d.shows("inner"));
    CHECK(above(d.word("The outer one")->box, place(d, "a")));
}

TEST_CASE("block: a row with too much in it follows the rule and says so") {
    const Drawing d = drawn("block\n  columns 3\n  a b\n  c:2\n  d\n");
    CHECK_EQ(d.diagnostics.size(), 1U);
    CHECK(d.reports("block (line 4): 'c' is 2 columns wide, but only 1 are left in its row"));
    CHECK(same_row(place(d, "a"), place(d, "c")) && near(place(d, "a").w, place(d, "c").w));
    CHECK(above(place(d, "a"), place(d, "d")) && near(place(d, "a").x, place(d, "d").x));
    CHECK(drawn("block\n  columns 1\n  a:3\n").reports("(line 3): 'a' is 3 columns wide"));
}

TEST_CASE("block: every shape is drawn around its text") {
    struct Case { const char* open; const char* close; const char* kind; };
    const Case cases[] = {{"[", "]", ""}, {"(", ")", ""}, {"([", "])", ""}, {"[[", "]]", ""}, {"[(", ")]", ""}, {"((", "))", "circle"},
                          {"(((", ")))", "circle"}, {">", "]", ""}, {"{", "}", ""}, {"{{", "}}", ""}, {"[/", "/]", ""},
                          {"[\\", "\\]", ""}, {"[/", "\\]", ""}, {"[\\", "/]", ""}, {"(-", "-)", ""}};
    std::vector<std::string> svgs;
    for (const Case& shape : cases) {
        const std::string source = std::string("block\n  x") + shape.open + "\"Some text\"" + shape.close + "\n  y\n  x --> y\n";
        const Drawing d = check_clean(source, {{"x", "y"}});
        CHECK(d.shows("Some text"));
        CHECK_NOTHING(cdiagram_test::overlap_detail::holds(place(d, "x"), d.word("Some text")->box, 0.0) ? "" : "text outside", source);
        if (std::string(shape.kind) == "circle") CHECK(d.count("circle") > 0U);
        std::string look;
        for (const probe::Shape& s : d.shapes) look += s.kind + std::to_string(s.points.size()) + " " + std::to_string(s.box.w) + ";";
        svgs.push_back(look);
    }
    std::sort(svgs.begin(), svgs.end());
    CHECK(static_cast<std::size_t>(std::unique(svgs.begin(), svgs.end()) - svgs.begin()) >= svgs.size() - 4U);
}

TEST_CASE("block: block arrows point where they say") {
    const auto arrow = [](const std::string& directions) {
        const Drawing d = check_clean("block\n  go<[\"Label\"]>(" + directions + ")\n");
        CHECK(d.shows("Label"));
        for (const probe::Shape& shape : d.shapes)
            if (shape.kind == "polygon") return shape;
        return probe::Shape{};
    };
    // The tip of a head is the only point at its side, and the outline goes
    // back equally far on both sides of it. It does not at the wing of a head
    // that points elsewhere.
    const auto points_at = [](const probe::Shape& s, char side) {
        const cplot::RectF& r = s.box;
        const bool level = side == 'l' || side == 'r';
        const double border = side == 'r' ? r.x + r.w : side == 'l' ? r.x : side == 'u' ? r.y : r.y + r.h;
        const auto depth = [&](std::size_t i) {
            const cplot::Point p = s.points[i % s.points.size()];
            return std::abs((level ? p.x : p.y) - border);
        };
        std::size_t at_border = 0, tip = 0;
        for (std::size_t i = 0; i < s.points.size(); ++i) {
            if (depth(i) >= 0.01) continue;
            ++at_border;
            tip = i;
        }
        return at_border == 1 && near(depth(tip + 1), depth(tip + s.points.size() - 1));
    };
    const auto is = [&](const std::string& directions, const std::string& sides) {
        const probe::Shape s = arrow(directions);
        std::string found;
        for (const char side : {'l', 'r', 'u', 'd'})
            if (points_at(s, side)) found += side;
        CHECK_NOTHING(found == sides ? "" : "points to '" + found + "'", directions);
    };
    is("right", "r");
    is("left", "l");
    is("up", "u");
    is("down", "d");
    is("x", "lr");
    is("y", "ud");
    is("x, down", "lrd");
    is("right, up", "ru");
    is("x, y", "lrud");
    CHECK(drawn("block\n  a<[\"x\"]>(sideways)\n").reports("(line 2): a block arrow points right"));
    CHECK(drawn("block\n  a<[\"x\"]>\n").reports("(line 2): the block arrow 'a' has no direction"));
}

TEST_CASE("block: connections, their strokes, ends and texts") {
    const Drawing d = check_clean("block\n  A space B\n  A --> B\n", {{"A", "B"}});
    CHECK_EQ(d.count("polygon"), 1U);
    const Drawing text = check_clean("block\n  A space:2 B\n  A -- \"some words\" --> B\n", {{"A", "B"}});
    CHECK(text.shows("some words"));
    CHECK(left_of(place(text, "A"), text.word("some words")->box) && left_of(text.word("some words")->box, place(text, "B")));

    const auto line = [](const std::string& arrow) { return check_clean("block\n  A space B\n  A " + arrow + " B\n", {{"A", "B"}}); };
    const auto stroke = [](const Drawing& e) {
        for (const probe::Shape& shape : e.shapes)
            if (shape.kind == "polyline") return shape.style;
        return cplot::ShapeStyle{};
    };
    CHECK_EQ(line("---").count("polygon"), 0U);
    CHECK_EQ(line("<-->").count("polygon"), 2U);
    CHECK_EQ(line("--o").count("circle"), 1U);
    CHECK_EQ(line("o--o").count("circle"), 2U);
    CHECK_EQ(line("--x").count("line"), 2U);
    CHECK(stroke(line("==>")).stroke_width > stroke(line("-->")).stroke_width);
    CHECK(!stroke(line("-.->")).dash.empty() && stroke(line("-->")).dash.empty());
    CHECK(!stroke(line("-.-")).dash.empty());
    CHECK(line("-. \"dots\" .->").shows("dots"));
    CHECK(line("== \"thick\" ==>").shows("thick"));
    CHECK(line("-->|\"bar\"|").shows("bar"));
    CHECK(line("-- plain words -->").shows("plain words"));
    // `~~~` is there for the order only.
    CHECK_EQ(check_clean("block\n  A ~~~ B\n").count("polyline"), 0U);
}

TEST_CASE("block: a connection may define its blocks and be a chain") {
    const Drawing d = check_clean("block\n  id1(\"Start\")-->id2(\"Stop\")\n  id2 --> id3[\"After\"] --> id1\n",
                                  {{"id1", "id2"}, {"id2", "id3"}, {"id3", "id1"}});
    CHECK_EQ(blocks(d), 3U);
    CHECK(d.shows("Start") && d.shows("Stop") && d.shows("After"));
    // A later mention gives the block its text, not a second place.
    const Drawing late = check_clean("block\n  a b\n  a --> b[\"Named later\"]\n", {{"a", "b"}});
    CHECK_EQ(blocks(late), 2U);
    CHECK(late.shows("Named later") && !late.shows("b"));
}

TEST_CASE("block: connections reach into and out of composites") {
    const Drawing d = check_clean("block\n  columns 1\n  db((\"DB\"))\n  down<[\"&nbsp;&nbsp;&nbsp;\"]>(down)\n"
                                  "  block:ID\n    A\n    B[\"A wide one in the middle\"]\n    C\n  end\n  space\n  D\n"
                                  "  ID --> D\n  C --> D\n  style B fill:#969,stroke:#333,stroke-width:4px\n",
                                  {{"ID", "D"}, {"C", "D"}});
    CHECK(above(place(d, "db"), place(d, "down")) && above(place(d, "down"), place(d, "ID")));
    CHECK(!d.mentions("nbsp"));
    const probe::Shape* const box = d.box_of("A wide one in the middle");
    CHECK(box != nullptr && *box->style.fill == cplot::Color::rgb(0x996699) && box->style.stroke_width == 4.0);
}

TEST_CASE("block: a process with decisions") {
    (void)check_clean("block\n  columns 3\n  Start((\"Start\")) space:2\n  down<[\" \"]>(down) space:2\n"
                      "  Ask{{\"Decide\"}} right<[\"Yes\"]>(right) First[\"Do one\"]\n  down2<[\"No\"]>(down) space down3<[\" \"]>(down)\n"
                      "  Second[\"Do two\"] right2<[\" \"]>(right) End((\"End\"))\n"
                      "  style Start fill:#969;\n  style End fill:#696;\n");
    (void)check_clean("block\n  columns 3\n  Front blockArrow<[\" \"]>(right) Back\n  space:2 down<[\" \"]>(down)\n"
                      "  Disk left<[\" \"]>(left) Database[(\"Database\")]\n"
                      "  classDef front fill:#696,stroke:#333;\n  classDef back fill:#969,stroke:#333;\n"
                      "  class Front front\n  class Back,Database back\n");
}

TEST_CASE("block: lines go around the blocks between their ends") {
    const Drawing d = check_clean("block\n  columns 3\n  a b c\n  d e f\n  g h i\n  a --> c\n  a --> i\n  c --> g\n  d --> f\n  b --> h\n",
                                  {{"a", "c"}, {"a", "i"}, {"c", "g"}, {"d", "f"}, {"b", "h"}});
    CHECK_EQ(blocks(d), 9U);
}

TEST_CASE("block: several lines at one side of a small circle can be told apart") {
    const Drawing d = check_clean("block\n  columns 3\n  b0((\"B 0\")) space b1[\"Box one\"]\n  b0 --> b1\n  b0 --> b1\n"
                                  "  b1 -- \"back again\" --> b0\n",
                                  {{"b0", "b1"}, {"b0", "b1"}, {"b1", "b0"}});
    std::vector<double> at;
    for (const cdiagram::DrawnRegion& region : d.regions)
        if (region.role == 1) at.push_back((region.path.front().x < region.path.back().x ? region.path.front() : region.path.back()).y);
    std::sort(at.begin(), at.end());
    CHECK_EQ(at.size(), 3U);
    for (std::size_t i = 1; i < at.size(); ++i) CHECK(at[i] - at[i - 1] >= 9.99);
}

TEST_CASE("block: a labelled line from a circle to itself has an arrowhead at a line") {
    // The text over the loop takes most of its width.
    check_clean("block\n  columns 1\n  a((\"B 1\"))\n  a -- \"no. 0\" --> a\n", {{"a", "a"}});
    check_clean("block\n  columns 2\n  a((\"B 0\"))\n  space\n  b[(\"B 1\")]\n  c\n  a --> b\n  a -- \"no. 1\" --> a\n"
                "  a -- \"no. 2\" --> c\n",
                {{"a", "b"}, {"a", "a"}, {"a", "c"}});
}

TEST_CASE("block: lines that end at a cylinder still show where they cross") {
    // They are led on from the box to the round border, and stay level.
    check_clean("block\n  columns 4\n  b0\n  b1[\"B 1\"]\n  block:g2\n    columns 1\n    b2[(\"B 2\")]\n    block:g3\n"
                "      columns 1\n      b3\n      b4[(\"B 4\")]\n      b5[(\"B 5\")]\n    end\n    b6\n  end\n  b6 --> b0\n"
                "  b0 -- \"no. 1\" --> b3\n  b2 -- \"no. 2\" --> b3\n  b4 --> b0\n  b1 --> b2\n  b3 --> b0\n"
                "  b2 -- \"no. 6\" --> b1\n",
                {{"b6", "b0"}, {"b0", "b3"}, {"b2", "b3"}, {"b4", "b0"}, {"b1", "b2"}, {"b3", "b0"}, {"b2", "b1"}});
}

TEST_CASE("block: a circle and a diamond keep their form in a wide cell") {
    const Drawing d = check_clean("block\n  columns 1\n  wide[\"A block that makes the column a good deal wider\"]\n"
                                  "  c((\"C\"))\n  r{\"R\"}\n  wide --> c\n  c --> r\n",
                                  {{"wide", "c"}, {"c", "r"}});
    CHECK(near(place(d, "c").w, place(d, "c").h));
    CHECK(place(d, "c").w < place(d, "wide").w / 2.0);
}

TEST_CASE("block: styles and classes") {
    const Drawing d = drawn("block\n  a b c:::hot\n  classDef hot fill:#FF0000,color:#FFFFFF,stroke-dasharray:4 2\n"
                            "  class a hot\n  style b fill:#000000\n");
    CHECK_NOTHING(d.report(), std::string());
    CHECK(*d.box_of("a")->style.fill == cplot::Color::rgb(0xFF0000) && d.word("a")->color == cplot::colors::white);
    CHECK(*d.box_of("c")->style.fill == cplot::Color::rgb(0xFF0000) && !d.box_of("c")->style.dash.empty());
    CHECK(probe::contrast(d.word("b")->color, cplot::colors::black) >= 4.5);
}

TEST_CASE("block: what cannot be read is reported with its line") {
    const Drawing d = drawn("block\n  A - B\n  columns many\n  C:x\n  end\n  D[\"open\n  a b\n");
    CHECK(d.reports("(line 2): cannot read '- B'"));
    CHECK(d.reports("(line 3): columns needs a number or 'auto', got 'many'"));
    CHECK(d.reports("(line 4): a width is a number of columns"));
    CHECK(d.reports("(line 5): 'end' without a 'block'"));
    CHECK(d.reports("(line 6)"));
    const Drawing e = drawn("block\n  a b a\n  a -->\n  block:q\n    c\n  click ghost \"https://example.org\"\n  = !\n");
    CHECK(e.reports("(line 2): the block 'a' already has its place in line 2"));
    CHECK(e.reports("(line 3): the connection from 'a' leads nowhere"));
    CHECK(e.reports("(line 4): 'block' has no 'end'"));
    CHECK(e.reports("(line 6): there is no block 'ghost'"));
    CHECK(e.reports("(line 7): unrecognized statement '= !'"));
    CHECK_THROWS_AS(cdiagram::render("block\n  space\n"), cdiagram::Error);
}

TEST_CASE("block: every text is readable in every style") {
    const std::string source = "block\n  a b[\"Beta\"]\n  block:g[\"Group\"]\n    c((\"Gamma\"))\n  end\n  d<[\"Delta\"]>(right)\n"
                               "  style b fill:#222222\n  style d fill:#FFFFAA\n  style g fill:#112233\n";
    for (const auto mode : {cdiagram::ThemeMode::Light, cdiagram::ThemeMode::Dark, cdiagram::ThemeMode::Grayscale})
        for (const bool strong : {false, true}) {
            cdiagram::RenderOptions options;
            options.mode = mode;
            options.theme.increased_contrast = strong;
            const Drawing d = drawn(source, options);
            const cplot::Color page = mode != cdiagram::ThemeMode::Dark ? cplot::colors::white
                                      : strong ? cplot::colors::black : cplot::Color::rgb(0x1E1E28);
            for (const char* text : {"a", "Beta", "Group", "Gamma", "Delta"}) {
                const probe::Shape* const box = d.box_of(text);
                CHECK(box != nullptr);
                if (box == nullptr) continue;
                const double contrast = probe::contrast(d.word(text)->color, probe::over(*box->style.fill, page));
                CHECK_NOTHING(contrast >= 4.5 ? "" : text + std::string(" is unreadable"), source);
            }
        }
}

TEST_CASE("block: any grid with any connections says nothing false") {
    std::uint32_t state = 4242;
    const auto roll = [&](int sides) {
        state = state * 1664525U + 1013904223U;
        return static_cast<int>((state >> 16U) % static_cast<std::uint32_t>(sides));
    };
    const char* const shapes[] = {"", "[\"%\"]", "(\"%\")", "((\"%\"))", "{\"%\"}", "{{\"%\"}}", "[(\"%\")]", "[/\"%\"/]", "([\"%\"])", "<[\"%\"]>(right)"};
    for (int round = 0; round < 100; ++round) {
        std::string source = "block\n  columns " + std::to_string(1 + roll(4)) + "\n";
        const int count = 2 + roll(9);
        int open = 0;
        for (int i = 0; i < count; ++i) {
            if (roll(5) == 0 && open < 2) {
                source += "  block:g" + std::to_string(i) + "\n  columns " + std::to_string(1 + roll(3)) + "\n";
                ++open;
            }
            std::string shape = shapes[roll(10)];
            if (const std::size_t at = shape.find('%'); at != std::string::npos) shape.replace(at, 1, "B " + std::to_string(i));
            source += "  b" + std::to_string(i) + shape + "\n";
            if (roll(6) == 0) source += "  space\n";
            if (open > 0 && roll(3) == 0) {
                source += "  end\n";
                --open;
            }
        }
        for (; open > 0; --open) source += "  end\n";
        Ends ends;
        for (int k = 0, n = roll(count + 3); k < n; ++k) {
            ends.push_back({"b" + std::to_string(roll(count)), "b" + std::to_string(roll(count))});
            source += "  " + ends.back().first + (roll(3) == 0 ? " -- \"no. " + std::to_string(k) + "\" --> " : " --> ") + ends.back().second + "\n";
        }
        (void)check_clean(source, ends);
    }
}

TEST_CASE("block: a number of columns that is written twice is reported") {
    const Drawing d = drawn("block\n  columns 3\n  columns 1\n  a b\n");
    CHECK(d.reports("(line 3): 'columns' stands in line 2 already"));
    CHECK(place(d, "b").y > place(d, "a").y);
    // Each composite has its own.
    (void)check_clean("block\n  columns 2\n  block:g\n    columns 1\n    a b\n  end\n  c\n");
}
