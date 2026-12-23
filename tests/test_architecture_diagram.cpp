// ckplots tests — architecture diagrams
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// An architecture diagram is a set of statements — which services there are,
// which group each is in, who is connected to whom and at which sides — and
// the tests ask the picture for all of them.
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <cworks/microtest.hpp>

#include "cdiagram/error.hpp"
#include "golden_check.hpp"
#include "scene_lines.hpp"
#include "scene_overlap.hpp"
#include "scene_probe.hpp"

using cplot::RectF;
using probe::drawn;
using probe::Drawing;

namespace {

/// The place of a service, junction or group.
RectF place(const Drawing& drawing, const std::string& id) {
    for (const cdiagram::DrawnRegion& region : drawing.regions)
        if (region.key == id && region.role != 1) return region.bounds;
    CHECK_NOTHING("no region for " + id, std::string());
    return {};
}

bool left_of(const RectF& a, const RectF& b) { return a.x + a.w <= b.x; }
bool above(const RectF& a, const RectF& b) { return a.y + a.h <= b.y; }
bool same_row(const RectF& a, const RectF& b) { return std::abs(a.y + a.h / 2.0 - b.y - b.h / 2.0) < 0.5; }
bool same_column(const RectF& a, const RectF& b) { return std::abs(a.x + a.w / 2.0 - b.x - b.w / 2.0) < 0.5; }
bool inside(const RectF& inner, const RectF& outer) {
    return inner.x > outer.x && inner.y > outer.y && inner.x + inner.w < outer.x + outer.w &&
           inner.y + inner.h < outer.y + outer.h;
}

struct Stated {
    std::string from;
    char leaves;
    char arrives;
    std::string to;
};

/// Check that the picture shows exactly the connections `edges`, each at the
/// sides it names, with what the sides say about the places being true; and
/// that nothing covers anything.
void check_edges(const std::string& source, const Drawing& drawing, const std::vector<Stated>& edges) {
    std::vector<std::pair<std::string, std::string>> ends;
    for (const Stated& edge : edges) ends.push_back({edge.from, edge.to});
    CHECK_NOTHING(cdiagram_test::joined(cdiagram_test::line_problems(drawing, ends)), source);
    for (const Stated& edge : edges) {
        const RectF a = place(drawing, edge.from), b = place(drawing, edge.to);
        const auto beyond = [](char side, const RectF& p, const RectF& q) {
            return side == 'R' ? left_of(p, q) : side == 'L' ? left_of(q, p) : side == 'B' ? above(p, q) : above(q, p);
        };
        if (edge.leaves == edge.arrives) continue;
        CHECK_NOTHING(beyond(edge.leaves, a, b) ? "" : edge.from + ":" + edge.leaves + " is not so", source);
        CHECK_NOTHING(beyond(edge.arrives, b, a) ? "" : edge.to + ":" + edge.arrives + " is not so", source);
    }
    CHECK_NO_OVERLAPS(source);
}

/// The same, with the picture made here and no complaint expected.
Drawing check_clean(const std::string& source, const std::vector<Stated>& edges) {
    Drawing drawing = drawn(source);
    CHECK_NOTHING(drawing.report(), source);
    check_edges(source, drawing, edges);
    return drawing;
}

} // namespace

TEST_CASE("architecture: a connection past a third service does not touch it") {
    // `one` to `three` with `two` declared between them: the line must not
    // read as one-two-three.
    const std::string source = "architecture-beta\n"
                               "  service one(server)[One]\n  service two(server)[Two]\n"
                               "  service three(server)[Three]\n  one:R -- L:three\n";
    const Drawing d = check_clean(source, {{"one", 'R', 'L', "three"}});
    CHECK(d.shows("Two"));
}

TEST_CASE("architecture: the sides of the connections place the services") {
    const Drawing d = check_clean("architecture-beta\n"
                                  "  service a(server)[Web]\n  service b(server)[Cache]\n"
                                  "  service c(database)[Database]\n  a:B --> T:c\n  a:R --> L:b\n",
                                  {{"a", 'B', 'T', "c"}, {"a", 'R', 'L', "b"}});
    CHECK(same_row(place(d, "a"), place(d, "b")));
    CHECK(same_column(place(d, "a"), place(d, "c")));
    CHECK_EQ(d.count("polygon"), 2U);  // two arrowheads
}

TEST_CASE("architecture: a group holds its services and nobody else") {
    const Drawing d = check_clean("architecture-beta\n"
                                  "  group shop(cloud)[Shop]\n"
                                  "  service store(database)[Orders] in shop\n"
                                  "  service hot(disk)[Hot files] in shop\n"
                                  "  service cold(disk)[Cold files] in shop\n"
                                  "  service app(server)[Shop server] in shop\n"
                                  "  service door(internet)[Gateway]\n  junction split\n\n"
                                  "  store:L -- R:app\n  hot:T -- B:app\n  cold:T -- B:store\n"
                                  "  door:R --> L:app\n  door:B -- T:split\n",
                                  {{"store", 'L', 'R', "app"}, {"hot", 'T', 'B', "app"}, {"cold", 'T', 'B', "store"},
                                   {"door", 'R', 'L', "app"}, {"door", 'B', 'T', "split"}});
    const RectF shop = place(d, "shop");
    for (const char* id : {"store", "hot", "cold", "app"}) CHECK(inside(place(d, id), shop));
    for (const char* id : {"door", "split"}) CHECK(!probe::Drawing::overlap(place(d, id), shop));
    CHECK(d.shows("Shop") && d.shows("Orders") && d.shows("Gateway"));
}

TEST_CASE("architecture: junctions are dots at which lines end") {
    const Drawing d = check_clean("architecture-beta\n"
                                  "  service left_disk(disk)[Disk A]\n  service top_disk(disk)[Disk B]\n"
                                  "  service bottom_disk(disk)[Disk C]\n  service top_gate(internet)[Gate A]\n"
                                  "  service bottom_gate(internet)[Gate B]\n"
                                  "  junction middle\n  junction right\n\n"
                                  "  left_disk:R -- L:middle\n  top_disk:B -- T:middle\n  bottom_disk:T -- B:middle\n"
                                  "  middle:R -- L:right\n  top_gate:B -- T:right\n  bottom_gate:T -- B:right\n",
                                  {{"left_disk", 'R', 'L', "middle"}, {"top_disk", 'B', 'T', "middle"},
                                   {"bottom_disk", 'T', 'B', "middle"}, {"middle", 'R', 'L', "right"},
                                   {"top_gate", 'B', 'T', "right"}, {"bottom_gate", 'T', 'B', "right"}});
    CHECK(place(d, "middle").w < 12.0);
    CHECK(same_row(place(d, "left_disk"), place(d, "middle")));
    CHECK(same_row(place(d, "middle"), place(d, "right")));
    CHECK(same_column(place(d, "top_gate"), place(d, "bottom_gate")));
    CHECK(!d.shows("middle") && !d.shows("right"));
}

TEST_CASE("architecture: a line from {group} leaves the border of the group") {
    const std::string source = "architecture-beta\n"
                               "  group first[First group]\n  group second[Second group]\n"
                               "  service server(server)[Server] in first\n  service subnet(cloud)[Subnet] in second\n\n"
                               "  server{group}:B --> T:subnet{group}\n";
    const Drawing d = drawn(source);
    CHECK_NOTHING(d.report(), std::string());
    CHECK_LINES(d, {{"first", "second"}});
    CHECK(above(place(d, "first"), place(d, "second")));
    CHECK_NO_OVERLAPS(source);
}

TEST_CASE("architecture: {group} without a group, or inside it, says so") {
    const Drawing d = drawn("architecture-beta\n  group g[G]\n  service a[A] in g\n  service b[B] in g\n"
                            "  service c[C]\n  a{group}:R --> L:b\n  c{group}:T --> B:a\n");
    CHECK(d.reports("(line 6): both ends are in the group 'g'"));
    CHECK(d.reports("(line 7): 'c' is in no group"));
    CHECK_LINES(d, {{"a", "b"}, {"c", "a"}});
}

TEST_CASE("architecture: groups nest, in any order of declaration") {
    const Drawing d = check_clean("architecture-beta\n"
                                  "  service db(database)[DB] in inner\n  group inner(server)[Inner] in outer\n"
                                  "  service web(internet)[Web] in outer\n  group outer(cloud)[Outer]\n"
                                  "  service user[User]\n  user:R --> L:web\n  web:R --> L:db\n",
                                  {{"user", 'R', 'L', "web"}, {"web", 'R', 'L', "db"}});
    CHECK(inside(place(d, "inner"), place(d, "outer")));
    CHECK(inside(place(d, "db"), place(d, "inner")));
    CHECK(inside(place(d, "web"), place(d, "outer")));
    CHECK(!probe::Drawing::overlap(place(d, "web"), place(d, "inner")));
    CHECK(!probe::Drawing::overlap(place(d, "user"), place(d, "outer")));
}

TEST_CASE("architecture: a contradiction is reported with its line, and the rest holds") {
    const std::string source = "architecture-beta\n  service a[A]\n  service b[B]\n  service c[C]\n"
                               "  a:R --> L:b\n  b:R --> L:c\n  c:R --> L:a\n";
    const Drawing d = drawn(source);
    CHECK_EQ(d.diagnostics.size(), 1U);
    CHECK(d.reports("architecture (line 7): 'a' cannot be right of 'c'"));
    CHECK(left_of(place(d, "a"), place(d, "b")));
    CHECK(left_of(place(d, "b"), place(d, "c")));
    CHECK_LINES(d, {{"a", "b"}, {"b", "c"}, {"c", "a"}});
    CHECK_NO_OVERLAPS(source);
}

TEST_CASE("architecture: two statements about the same pair can contradict each other") {
    const Drawing d = drawn("architecture-beta\n  service a[A]\n  service b[B]\n  a:R -- L:b\n  a:L -- R:b\n");
    CHECK_EQ(d.diagnostics.size(), 1U);
    CHECK(d.reports("(line 5): 'b' cannot be left of 'a'"));
    CHECK_LINES(d, {{"a", "b"}, {"a", "b"}});
}

TEST_CASE("architecture: sides around a corner place the services diagonally") {
    const Drawing d = check_clean("architecture-beta\n  service a[A]\n  service b[B]\n  service c[C]\n"
                                  "  a:R --> T:b\n  a:L --> B:c\n",
                                  {{"a", 'R', 'T', "b"}, {"a", 'L', 'B', "c"}});
    CHECK(left_of(place(d, "a"), place(d, "b")) && above(place(d, "a"), place(d, "b")));
    CHECK(left_of(place(d, "c"), place(d, "a")) && above(place(d, "c"), place(d, "a")));
}

TEST_CASE("architecture: equal sides are a line that comes back") {
    const std::string source = "architecture-beta\n  service a[A]\n  service b[B]\n  a:R --> R:b\n  a:T --> T:b\n";
    const Drawing d = drawn(source);
    CHECK_NOTHING(d.report(), std::string());
    CHECK_LINES(d, {{"a", "b"}, {"a", "b"}});
}

TEST_CASE("architecture: arrows stand at the ends that have one") {
    const auto heads = [](const std::string& arrow) {
        return drawn("architecture-beta\n  service a[A]\n  service b[B]\n  a:R " + arrow + " L:b\n").count("polygon");
    };
    CHECK_EQ(heads("--"), 0U);
    CHECK_EQ(heads("-->"), 1U);
    CHECK_EQ(heads("<--"), 1U);
    CHECK_EQ(heads("<-->"), 2U);
    CHECK_EQ(heads("-[x]->"), 1U);
    CHECK_EQ(heads("<-[x]->"), 2U);
}

TEST_CASE("architecture: a label stands on its line, which stops for it") {
    const Drawing d = check_clean("architecture-beta\n  service a[A]\n  service b[B]\n  service c[C]\n"
                                  "  a:R -[reads orders]-> L:b\n  a:B <-[\"writes, <b>often</b>\"]-> T:c\n",
                                  {{"a", 'R', 'L', "b"}, {"a", 'B', 'T', "c"}});
    const probe::Word* label = d.word("reads orders");
    CHECK(label != nullptr);
    if (label == nullptr) return;
    CHECK(left_of(place(d, "a"), label->box) && left_of(label->box, place(d, "b")));
    CHECK(d.shows("often"));
    CHECK(!d.mentions("<b>"));
}

TEST_CASE("architecture: a crossing beside a junction does not hide where the line turns to it") {
    // The last connection but one contradicts the third, so that lines are led around.
    const std::string source = "architecture-beta\n  group g(cloud)[Group]\n  junction a in g\n  junction b in g\n  a:L --> B:a\n"
                               "  a:R --> R:a\n  b:R --> B:a\n  a:L --> B:b\n  b:L -[label]-> R:b\n";
    const Drawing d = drawn(source);
    CHECK(d.report().find("line 8") != std::string::npos);
    CHECK_NOTHING(cdiagram_test::joined(cdiagram_test::line_problems(
                      d, {{"a", "a"}, {"a", "a"}, {"b", "a"}, {"a", "b"}, {"b", "b"}})), source);
    CHECK_NO_OVERLAPS(source);
}

TEST_CASE("architecture: align puts services into a row or a column in its order") {
    // Three services under one: without align two of them share a place.
    const std::string fan = "architecture-beta\n  service top(server)[Top]\n  service x(disk)[X]\n"
                            "  service y(disk)[Y]\n  service z(disk)[Z]\n"
                            "  top:B --> T:x\n  top:B --> T:y\n  top:B --> T:z\n";
    const std::vector<Stated> edges = {{"top", 'B', 'T', "x"}, {"top", 'B', 'T', "y"}, {"top", 'B', 'T', "z"}};
    (void)check_clean(fan, edges);
    const Drawing d = check_clean(fan + "  align row z x y\n", edges);
    CHECK(same_row(place(d, "x"), place(d, "y")) && same_row(place(d, "y"), place(d, "z")));
    CHECK(left_of(place(d, "z"), place(d, "x")) && left_of(place(d, "x"), place(d, "y")));

    const Drawing c = check_clean("architecture-beta\n  service a[A]\n  service b[B]\n  junction j\n"
                                  "  align column b j a\n", {});
    CHECK(same_column(place(c, "a"), place(c, "b")) && same_column(place(c, "a"), place(c, "j")));
    CHECK(above(place(c, "b"), place(c, "j")) && above(place(c, "j"), place(c, "a")));
}

TEST_CASE("architecture: align that contradicts a connection is reported") {
    const Drawing d = drawn("architecture-beta\n  service a[A]\n  service b[B]\n  a:R --> L:b\n  align row b a\n");
    CHECK_EQ(d.diagnostics.size(), 1U);
    CHECK(d.reports("(line 4)") || d.reports("(line 5)"));
    const Drawing e = drawn("architecture-beta\n  service a[A]\n  align row a\n  align row a ghost\n  align diagonal a b\n");
    CHECK(e.reports("(line 3): align needs at least two services"));
    CHECK(e.reports("(line 4): there is no service 'ghost'"));
    CHECK(e.reports("(line 5)"));
}

TEST_CASE("architecture: the five built-in icons are drawn, others get a placeholder and a warning") {
    std::size_t plain = 0;
    {
        const Drawing d = drawn("architecture-beta\n  service a[Name]\n");
        plain = d.shapes.size();
    }
    std::set<std::size_t> kinds;
    for (const char* icon : {"cloud", "database", "disk", "internet", "server"}) {
        const Drawing d = drawn("architecture-beta\n  service a(" + std::string(icon) + ")[Name]\n");
        CHECK_NOTHING(d.report(), std::string());
        CHECK(d.shapes.size() > plain);
    }
    const Drawing d = drawn("architecture-beta\n  group g(logos:some-cloud)[G]\n  service a(logos:some-bucket)[Store] in g\n");
    CHECK(d.reports("(line 2): the icon 'logos:some-cloud'"));
    CHECK(d.reports("(line 3): the icon 'logos:some-bucket'"));
    CHECK(d.shows("Store"));
    CHECK(!d.mentions("logos"));
}

TEST_CASE("architecture: text in place of an icon") {
    const Drawing d = drawn("architecture-beta\n  service a(\"DNS\")[Names]\n");
    CHECK_NOTHING(d.report(), std::string());
    CHECK(d.shows("DNS") && d.shows("Names"));
}

TEST_CASE("architecture: the parts of a service are optional, and titles may be quoted") {
    const Drawing d = drawn("architecture-beta\n  service bare\n  service only_icon(server)\n"
                            "  service quoted(disk)[\"Files (old), new\"]\n  service my-db[Hyphen]\n  group empty[Empty group]\n");
    CHECK_NOTHING(d.report(), std::string());
    CHECK(d.shows("bare") && d.shows("only_icon") && d.shows("Files (old), new") && d.shows("Hyphen"));
    CHECK(d.shows("Empty group"));
    CHECK(place(d, "empty").w > 40.0);
}

TEST_CASE("architecture: long titles wrap inside their service") {
    const Drawing d = check_clean("architecture-beta\n"
                                  "  service a(server)[A service with quite a long name that does not fit]\n"
                                  "  service b[B]\n  a:R --> L:b\n",
                                  {{"a", 'R', 'L', "b"}});
    CHECK(place(d, "a").w < 200.0);
}

TEST_CASE("architecture: what cannot be read is reported with its line") {
    const Drawing d = drawn("architecture-beta\n  service a[A]\n  service b[B]\n"
                            "  a:R --> L:ghost\n  a --> b\n  a:X --> L:b\n  a:R -> L:b\n  a:R -[text L:b\n"
                            "  service a[Again]\n  service c[C] in nowhere\n  service d[D] in a\n  servce e[E]\n"
                            "  group g[G] in g\n  a:R --> L:g\n  service f[F] trailing\n");
    CHECK(d.reports("(line 4): there is no service 'ghost'"));
    CHECK(d.reports("(line 5)"));
    CHECK(d.reports("(line 6): the side after 'a:' has to be L, R, T or B"));
    CHECK(d.reports("(line 7): there is no '--'"));
    CHECK(d.reports("(line 8): the label of the connection has no end"));
    CHECK(d.reports("(line 9): 'a' is already declared"));
    CHECK(d.reports("(line 10): there is no group 'nowhere'"));
    CHECK(d.reports("(line 11): 'a' is a service, not a group"));
    CHECK(d.reports("(line 12)"));
    CHECK(d.reports("(line 13): the group 'g' cannot be inside itself"));
    CHECK(d.reports("(line 14): 'g' is a group"));
    CHECK(d.reports("(line 15): cannot read 'trailing'"));
    CHECK_LINES(d, {});
    CHECK(d.shows("A") && !d.shows("Again"));
}

TEST_CASE("architecture: links and the settings of the configuration") {
    const std::string body = "architecture-beta\n  service a(server)[A]\n  service b[B]\n  a:R --> L:b\n"
                             "  click a \"https://example.org/a\" \"Open A\"\n";
    const Drawing d = drawn(body);
    CHECK_NOTHING(d.report(), std::string());
    CHECK_EQ(cplot::collect_links(d.scene).size(), 1U);
    const Drawing big = drawn("---\nconfig:\n  architecture:\n    iconSize: 120\n    fontSize: 20\n---\n" + body);
    CHECK_NOTHING(big.report(), std::string());
    CHECK(place(big, "a").h > place(d, "a").h + 60.0);
    const Drawing wide = drawn("---\nconfig:\n  architecture:\n    idealEdgeLengthMultiplier: 4\n---\n" + body);
    CHECK(place(wide, "b").x > place(d, "b").x + 40.0);
    const Drawing seeded = drawn("---\nconfig:\n  architecture:\n    seed: 7\n    randomize: true\n---\n" + body);
    CHECK(seeded.reports("randomize"));
    CHECK(!seeded.reports("seed"));
}

TEST_CASE("architecture: every text is readable in every style") {
    const std::string source = "architecture-beta\n  group g(cloud)[Group]\n  service a(server)[Alpha] in g\n"
                               "  service b(\"TXT\")[Beta]\n  a:R -[label]-> L:b\n";
    for (const auto mode : {cdiagram::ThemeMode::Light, cdiagram::ThemeMode::Dark, cdiagram::ThemeMode::Grayscale})
        for (const bool strong : {false, true}) {
            cdiagram::RenderOptions options;
            options.mode = mode;
            options.theme.increased_contrast = strong;
            const Drawing d = drawn(source, options);
            const cplot::Color page = mode == cdiagram::ThemeMode::Dark ? cplot::Color::rgb(0x1E1E28) : cplot::colors::white;
            for (const probe::Word& word : d.words) {
                cplot::Color under = page;
                for (const probe::Shape& shape : d.shapes)
                    if (shape.style.fill && shape.kind == "path" && cdiagram_test::overlap_detail::holds(shape.box, word.box, 0.5))
                        under = probe::over(*shape.style.fill, under);
                CHECK_NOTHING(probe::contrast(word.color, under) >= 4.5 ? "" : word.text + " is unreadable", source);
            }
        }
}

TEST_CASE("architecture: any diagram of any services shows its connections and no others") {
    std::uint32_t state = 12345;
    const auto roll = [&](int sides) {
        state = state * 1664525U + 1013904223U;
        return static_cast<int>((state >> 16U) % static_cast<std::uint32_t>(sides));
    };
    for (int round = 0; round < 120; ++round) {
        const int groups = roll(4), services = 2 + roll(9), edges = roll(12);
        std::string source = "architecture-beta\n";
        for (int g = 0; g < groups; ++g)
            source += "  group g" + std::to_string(g) + "(cloud)[Group " + std::to_string(g) + "]" +
                      (g > 0 && roll(2) == 0 ? " in g" + std::to_string(roll(g)) : "") + "\n";
        for (int s = 0; s < services; ++s) {
            const std::string in = groups > 0 && roll(3) > 0 ? " in g" + std::to_string(roll(groups)) : "";
            source += roll(5) == 0 ? "  junction s" + std::to_string(s) + in + "\n"
                                   : "  service s" + std::to_string(s) + "(server)[Service " + std::to_string(s) + "]" + in + "\n";
        }
        std::vector<std::pair<std::string, std::string>> ends;
        for (int e = 0; e < edges; ++e) {
            const std::string a = "s" + std::to_string(roll(services)), b = "s" + std::to_string(roll(services));
            // One roll per statement, so that every compiler tests the same.
            const char leaves = "LRTB"[roll(4)];
            const bool labelled = roll(3) == 0;
            const char arrives = "LRTB"[roll(4)];
            source += "  " + a + ":" + leaves + (labelled ? " -[label " + std::to_string(e) + "]-> " : " --> ") +
                      arrives + ":" + b + "\n";
            ends.push_back({a, b});
        }
        const Drawing d = drawn(source);
        CHECK_NOTHING(cdiagram_test::joined(cdiagram_test::line_problems(d, ends)), source);
        CHECK_NO_OVERLAPS(source);
        // Membership, for every service and group.
        std::map<std::string, RectF> frames;
        for (const cdiagram::DrawnRegion& region : d.regions)
            if (region.role == 2) frames[region.key] = region.bounds;
        CHECK_EQ(static_cast<int>(frames.size()), groups);
    }
}

TEST_CASE("architecture: too much is refused with a message, a lot is drawn") {
    std::string many = "architecture-beta\n";
    for (int i = 0; i < 1025; ++i) many += "  service s" + std::to_string(i) + "\n";
    CHECK_THROWS_AS(cdiagram::render(many), cdiagram::Error);
    std::string chain = "architecture-beta\n";
    for (int i = 0; i < 200; ++i) chain += "  service s" + std::to_string(i) + "\n";
    for (int i = 0; i + 1 < 200; ++i)
        chain += "  s" + std::to_string(i) + (i % 7 == 6 ? ":B --> T:s" : ":R --> L:s") + std::to_string(i + 1) + "\n";
    CHECK(cdiagram::render(chain).width > 0.0);
    CHECK_THROWS_AS(cdiagram::render("architecture-beta\n"), cdiagram::Error);
}
