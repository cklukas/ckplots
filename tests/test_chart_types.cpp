// ckplots cdiagram — the chart-like diagram types: pie, radar, quadrant,
// xychart, sankey, treemap, packet and heatmap
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Every construct of Mermaid's syntax for these types, checked by what the
// picture says: which values, names and colours are where.

#include <cworks/format.hpp>
#include <cworks/microtest.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <cplot/svg.hpp>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"
#include "scene_probe.hpp"

namespace {

using probe::Drawing;
using probe::drawn;

double middle_x(const cplot::RectF& box) { return box.x + box.w / 2.0; }
double middle_y(const cplot::RectF& box) { return box.y + box.h / 2.0; }

/// The shapes of a kind, as pointers.
std::vector<const probe::Shape*> shapes(const Drawing& picture, std::string_view kind) {
    std::vector<const probe::Shape*> out;
    for (const probe::Shape& shape : picture.shapes)
        if (shape.kind == kind) out.push_back(&shape);
    return out;
}

/// The message of the error that `source` is refused with.
std::string refusal(const std::string& source) {
    try {
        (void)cdiagram::render(source);
    } catch (const cdiagram::Error& error) {
        return error.what();
    }
    return "";
}

bool contains(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

} // namespace

// -- pie ---------------------------------------------------------------------------

TEST_CASE("pie: showData and title may each stand on a line of their own") {
    const Drawing picture = drawn(
        "pie\n  showData\n  title What the <b>garden</b> grows\n"
        "  \"Beans &amp; peas\" : 40\n  'Kale' : 25.5\n  \"Beets\" : 14.5\n");
    CHECK_EQ(picture.report(), "");
    CHECK(picture.shows("What the garden grows"));
    CHECK_EQ(picture.count("sector"), 3u);
    CHECK(picture.mentions("Beans & peas"));
    CHECK(picture.mentions("Kale"));
    // showData writes the numbers as they were given.
    CHECK(picture.mentions("[25.5]"));
}

TEST_CASE("pie: slices keep the order of the source") {
    const Drawing picture = drawn("pie\n  \"Small\" : 1\n  \"Large\" : 8\n  \"Middle\" : 3\n");
    REQUIRE(picture.regions.size() == 3u);
    CHECK_EQ(picture.regions[0].key, "#0");
    // The first slice begins at twelve o'clock and goes clockwise, so the
    // smallest lies right of the middle, at the top.
    const cplot::RectF& first = picture.regions[0].bounds;
    const cplot::RectF& large = picture.regions[1].bounds;
    CHECK(first.y < middle_y(large));
    CHECK(first.x + 1.0 >= middle_x(large) - large.w);
    CHECK(first.w < large.w);
}

TEST_CASE("pie: a negative value is refused by name and line") {
    const std::string message = refusal("pie\n  \"Up\" : 3\n  \"Down\" : -1\n");
    CHECK(contains(message, "Down"));
    CHECK(contains(message, "line 3"));
}

TEST_CASE("pie: donutHole cuts a hole and is refused outside of its range") {
    const std::string body = "pie\n  \"A\" : 1\n  \"B\" : 2\n";
    const Drawing ring = drawn("---\nconfig:\n  pie:\n    donutHole: 0.5\n---\n" + body);
    CHECK_EQ(ring.report(), "");
    CHECK(cplot::SvgRenderer().render(ring.scene) !=
          cplot::SvgRenderer().render(drawn(body).scene));
    CHECK(drawn("---\nconfig:\n  pie:\n    donutHole: 3\n---\n" + body).reports("donutHole"));
}

// -- radar -------------------------------------------------------------------------

TEST_CASE("radar: labelled axes, values by name, and two of each on a line") {
    const Drawing picture = drawn(
        "radar-beta\n  title Skills\n"
        "  axis r[\"Reading\"], w[\"Writing\"]\n  axis m[\"Maths\"]\n"
        "  curve a[\"Ann\"]{m: 30, r: 90, w: 60}, b[\"Bo\"]{50, 40, 80}\n"
        "  max 100\n  min 0\n");
    CHECK_EQ(picture.report(), "");
    for (const char* text : {"Reading", "Writing", "Maths", "Ann", "Bo", "Skills"})
        CHECK(picture.shows(text));
    // The values by name go to their axes: Ann's best is Reading, which is
    // the axis at the top.
    std::vector<const probe::Shape*> curves;
    for (const probe::Shape* shape : shapes(picture, "polygon"))
        if (shape->points.size() == 3) curves.push_back(shape);
    REQUIRE(curves.size() >= 2u);
    // Each is filled and outlined, Ann's first.
    const double top_of_ann = curves.front()->box.y, top_of_bo = curves.back()->box.y;
    CHECK(top_of_ann < top_of_bo);
}

TEST_CASE("radar: a value by an unknown axis name is refused") {
    const std::string message =
        refusal("radar-beta\n  axis a, b, c\n  curve x{a: 1, b: 2, q: 3}\n");
    CHECK(contains(message, "q"));
    CHECK(contains(message, "line 3"));
}

TEST_CASE("radar: graticule and ticks set the rings, showLegend the legend") {
    const std::string body = "radar-beta\n  axis a, b, c, d\n  curve x[\"Only\"]{1, 2, 3, 4}\n";
    const Drawing round = drawn(body + "  ticks 3\n");
    CHECK_EQ(round.count("circle") >= 3u, true);
    const Drawing cornered = drawn(body + "  ticks 3\n  graticule polygon\n");
    CHECK(cornered.count("circle") < round.count("circle"));
    CHECK(round.shows("Only"));
    CHECK(!drawn(body + "  showLegend false\n").shows("Only"));
    CHECK(drawn(body + "  graticule star\n").reports("star"));
}

TEST_CASE("radar: min moves the centre of the chart") {
    const std::string body = "radar-beta\n  axis a, b, c\n  curve x{60, 80, 100}\n  max 100\n";
    const auto height = [](const Drawing& picture) {
        for (const probe::Shape& shape : picture.shapes)
            if (shape.kind == "polygon" && shape.points.size() == 3) return shape.box.h;
        return 0.0;
    };
    // 60 to 100 of a chart from 50 is a smaller triangle than from 0.
    CHECK(height(drawn(body + "  min 50\n")) < height(drawn(body)));
}

// -- quadrant ----------------------------------------------------------------------

TEST_CASE("quadrant: texts, points, classes and the styles of single points") {
    const Drawing picture = drawn(
        "quadrantChart\n  title Where to <b>start</b>\n"
        "  x-axis \"Little effort\" --> Much effort\n  y-axis Low gain --> High gain\n"
        "  quadrant-1 Plan\n  quadrant-2 Do now\n  quadrant-3 Skip\n  quadrant-4 Rethink\n"
        "  \"Caching: on\": [0.25, 0.75]\n  Rewrite:::late: [0.9, 0.6] radius: 9\n"
        "  classDef late color: #ff3300, stroke-color: #000000, stroke-width: 2px\n");
    CHECK_EQ(picture.report(), "");
    for (const char* text : {"Where to start", "Little effort", "Much effort", "Low gain",
                             "High gain", "Plan", "Do now", "Skip", "Rethink", "Caching: on",
                             "Rewrite"})
        CHECK(picture.shows(text));
    // Quadrant 1 is on the upper right, 2 on the upper left, and so on.
    CHECK(middle_x(picture.word("Plan")->box) > middle_x(picture.word("Do now")->box));
    CHECK(middle_y(picture.word("Skip")->box) > middle_y(picture.word("Do now")->box));
    CHECK(middle_x(picture.word("Rethink")->box) > middle_x(picture.word("Skip")->box));
    const auto points = shapes(picture, "circle");
    REQUIRE(points.size() == 2u);
    CHECK(middle_x(points[0]->box) < middle_x(points[1]->box));
    CHECK_EQ(points[1]->style.fill->hex(), "#FF3300");
    CHECK_APPROX(points[1]->box.w, 18.0);
}

TEST_CASE("quadrant: a chart without points shows its quadrants") {
    const Drawing picture = drawn("quadrantChart\n  quadrant-1 Alone\n");
    CHECK(picture.shows("Alone"));
}

TEST_CASE("quadrant: a class nobody defines and a point outside are told") {
    CHECK(drawn("quadrantChart\n  A:::ghost: [0.5, 0.5]\n").reports("ghost"));
    const std::string message = refusal("quadrantChart\n  A: [0.5, 1.5]\n");
    CHECK(contains(message, "line 2"));
}

// -- xychart -----------------------------------------------------------------------

TEST_CASE("xychart: bars on an axis that begins above zero") {
    const Drawing picture = drawn(
        "xychart-beta\n  title \"Sales [k]\"\n  x-axis [jan, feb, mar]\n"
        "  y-axis \"Revenue\" 4000 --> 11000\n  bar [5000, 6000, 10000]\n");
    CHECK_EQ(picture.report(), "");
    CHECK(picture.shows("Sales [k]"));
    // The bars stand on the lower edge and keep their order of height.
    REQUIRE(picture.regions.size() == 3u);
    const auto& bars = picture.regions;
    CHECK(bars[0].bounds.h < bars[1].bounds.h);
    CHECK(bars[1].bounds.h < bars[2].bounds.h);
    CHECK_APPROX_EPS(bars[0].bounds.y + bars[0].bounds.h, bars[2].bounds.y + bars[2].bounds.h, 0.5);
    // 1000 of 7000 against 6000 of 7000.
    CHECK_APPROX_EPS(bars[2].bounds.h / bars[0].bounds.h, 6.0, 0.3);
}

TEST_CASE("xychart: an axis takes a title, a range, or both") {
    const Drawing titled = drawn("xychart-beta\n  x-axis Months\n  y-axis Rain\n  line [1, 3, 2]\n");
    CHECK_EQ(titled.report(), "");
    CHECK(titled.shows("Months"));
    CHECK(titled.shows("Rain"));
    const Drawing ranged =
        drawn("xychart-beta\n  x-axis \"Depth in m\" 0 --> 40\n  line [1, 3, 2]\n");
    CHECK_EQ(ranged.report(), "");
    CHECK(ranged.shows("Depth in m"));
    CHECK(contains(refusal("xychart-beta\n  y-axis 1 --> x\n  line [1, 2]\n"), "line 2"));
}

TEST_CASE("xychart: a value may carry a label of its own") {
    const Drawing picture = drawn("xychart-beta\n  line \"Size\" [540 \"First &amp; best\", 65, 80]\n");
    CHECK_EQ(picture.report(), "");
    CHECK(picture.shows("First & best"));
    CHECK(drawn("xychart-beta\n  bar [540 \"First\", 65]\n").reports("label"));
}

TEST_CASE("xychart: texts are read as labels") {
    const Drawing picture = drawn(
        "xychart-beta\n  title \"A &amp; B<br>C\"\n  x-axis [\"R&amp;D\", Ops]\n  bar [1, 2]\n");
    CHECK(picture.shows("A & B C"));
    CHECK(picture.shows("R&D"));
}

// -- sankey ------------------------------------------------------------------------

TEST_CASE("sankey: quoted fields hold commas and quotes, and blank lines count for nothing") {
    const Drawing picture = drawn(
        "sankey\n\n\"Heat, lost\",\"The \"\"rest\"\"\",12.5\n\nSun,\"Heat, lost\",12.5\n");
    CHECK_EQ(picture.report(), "");
    CHECK(picture.mentions("Heat, lost"));
    CHECK(picture.mentions("The \"rest\""));
}

TEST_CASE("sankey: colours of links and nodes, and the format of values") {
    const std::string body = "sankey-beta\nCoal,Power,30\nGas,Power,10\n";
    const auto with = [&](const std::string& config) {
        return drawn("---\nconfig:\n  sankey:\n" + config + "---\n" + body);
    };
    const auto wears = [](const Drawing& picture, std::string_view kind, const std::string& hex) {
        return std::any_of(picture.shapes.begin(), picture.shapes.end(), [&](const auto& shape) {
            return shape.kind == kind && shape.style.fill && shape.style.fill->with_alpha(1.0).hex() == hex;
        });
    };
    const Drawing named = with("    nodeColors:\n      Coal: '#112233'\n      Tin: red\n");
    CHECK(wears(named, "rect", "#112233"));
    CHECK(named.reports("Tin"));
    CHECK(wears(with("    linkColor: '#445566'\n"), "polygon", "#445566"));
    CHECK(wears(with("    linkColor: source\n    nodeColors:\n      Coal: '#112233'\n"), "polygon",
                "#112233"));
    // A gradient is one shape for each flow, from the source's colour to the target's.
    const Drawing fading = with("    linkColor: gradient\n    nodeColors:\n      Coal: '#112233'\n      Power: '#445566'\n");
    CHECK_EQ(fading.count("polygon"), 2u);
    const std::string svg = cplot::SvgRenderer().render(fading.scene);
    CHECK(svg.find("stop-color=\"#112233\"") != std::string::npos && svg.find("stop-color=\"#445566\"") != std::string::npos);
    CHECK(with("    linkColor: rainbow\n").reports("rainbow"));
    CHECK(with("    prefix: '~'\n    suffix: ' TWh'\n").shows("Coal ~30 TWh"));
}

TEST_CASE("sankey: a flow of nothing is left out, a negative one refused") {
    const Drawing picture = drawn("sankey-beta\nA,B,5\nA,C,0\n");
    CHECK(picture.reports("line 3"));
    CHECK(!picture.mentions("C"));
    const std::string message = refusal("sankey-beta\nA,B,5\nB,C,-2\n");
    CHECK(contains(message, "line 3"));
    CHECK(contains(message, "-2"));
}

// -- treemap -----------------------------------------------------------------------

TEST_CASE("treemap: sizes, values and their format") {
    const std::string body =
        "treemap-beta\n\"Budget\"\n  \"Rooms\"\n    \"Rent\": 1200\n    \"Heating\", 300\n"
        "  \"Food\": 1500\n";
    const Drawing picture = drawn(body);
    CHECK_EQ(picture.report(), "");
    for (const char* text : {"Budget", "Rooms", "Rent", "Heating", "Food", "1,200", "3,000"})
        CHECK(picture.shows(text));
    REQUIRE(picture.regions.size() == 5u);
    const auto area = [&](const std::string& key) {
        for (const auto& region : picture.regions)
            if (region.key == key) return region.bounds.w * region.bounds.h;
        return 0.0;
    };
    // Rent (#2) is four times Heating (#3), up to the gaps between tiles.
    CHECK(area("#2") > 3.0 * area("#3"));
    const Drawing dollars =
        drawn("---\nconfig:\n  treemap:\n    valueFormat: '$,.2f'\n---\n" + body);
    CHECK(dollars.shows("$1,200.00"));
    CHECK(!drawn("---\nconfig:\n  treemap:\n    showValues: false\n---\n" + body).shows("1,200"));
    CHECK(drawn("---\nconfig:\n  treemap:\n    valueFormat: 'zz'\n---\n" + body).reports("zz"));
}

TEST_CASE("treemap: classes colour tiles and their texts") {
    const Drawing picture = drawn(
        "treemap-beta\n\"All\"\n  \"Hot\":::warm: 5\n  \"Cold\": 5 :::cool\n"
        "classDef warm fill:#7a1f00,color:#ffffff;\nclassDef cool fill:#cfe8ff;\n");
    CHECK_EQ(picture.report(), "");
    REQUIRE(picture.box_of("Hot") != nullptr);
    CHECK_EQ(picture.box_of("Hot")->style.fill->hex(), "#7A1F00");
    CHECK_EQ(picture.word("Hot")->color.hex(), "#FFFFFF");
    CHECK_EQ(picture.box_of("Cold")->style.fill->hex(), "#CFE8FF");
    // Without a colour of its own a label reads well on the tile.
    CHECK(probe::contrast(picture.word("Cold")->color, *picture.box_of("Cold")->style.fill) >= 4.5);
}

TEST_CASE("treemap: a tile without a size is told, not drawn") {
    const Drawing picture = drawn("treemap-beta\n\"All\"\n  \"Some\": 5\n  \"None\": 0\n  \"Empty\"\n");
    CHECK(picture.reports("None"));
    CHECK(picture.reports("Empty"));
    CHECK(picture.shows("Some"));
    CHECK(!picture.shows("None"));
    CHECK(contains(refusal("treemap-beta\n\"All\"\n  \"Bad\": many\n"), "line 3"));
}

// -- packet ------------------------------------------------------------------------

TEST_CASE("packet: +bits goes on after the field before it") {
    const Drawing picture = drawn(
        "packet\ntitle Header\n+8: \"Kind\"\n+24: \"Length\"\n32: \"Flag\"\n33-63: \"Rest\"\n");
    CHECK_EQ(picture.report(), "");
    REQUIRE(picture.regions.size() == 4u);
    CHECK_APPROX_EPS(picture.regions[1].bounds.w / picture.regions[0].bounds.w, 3.0, 0.01);
    CHECK(picture.regions[2].bounds.y > picture.regions[1].bounds.y);
    CHECK_APPROX(picture.regions[2].bounds.x, picture.regions[0].bounds.x);
    // The bits at both ends of a field, and one number for a single bit.
    for (const char* text : {"0", "7", "8", "31", "32", "33", "63"}) CHECK(picture.shows(text));
    CHECK_EQ(picture.overlapping_words(), "");
}

TEST_CASE("packet: a name stays inside of its field") {
    const Drawing picture = drawn(
        "packet\n0: \"Acknowledgement\"\n1-3: \"Reserved for later use\"\n4-31: \"Body\"\n");
    CHECK_EQ(picture.overlapping_words(), "");
    CHECK_EQ(picture.words_outside(), "");
    for (const probe::Word& word : picture.words) {
        if (word.text.find_first_not_of("0123456789–") == std::string::npos) continue;
        const bool inside = std::any_of(
            picture.regions.begin(), picture.regions.end(), [&](const auto& region) {
                return word.box.x >= region.bounds.x - 0.5 &&
                       word.box.x + word.box.w <= region.bounds.x + region.bounds.w + 0.5;
            });
        CHECK(inside);
    }
}

TEST_CASE("packet: a long name in a narrow field stands upright and keeps the bits small") {
    const Drawing picture = drawn("packet\n0-29: \"Body\"\n30: \"Continued\"\n31: \"X\"\n");
    CHECK_EQ(picture.overlapping_words(), "");
    REQUIRE(picture.shows("Continued"));
    const cplot::RectF& name = picture.word("Continued")->box;
    CHECK(name.h > name.w);
    CHECK(picture.word("Body")->box.w > picture.word("Body")->box.h);
    CHECK(picture.scene.width < 800.0);
}

TEST_CASE("packet: a field over two rows is named in every piece with room") {
    const Drawing picture = drawn("packet\n0-3: \"Kind\"\n4-63: \"Payload\"\n");
    CHECK_EQ(picture.all("Payload").size(), 2u);
}

TEST_CASE("packet: overlapping and reversed fields are told and left out") {
    const Drawing picture = drawn("packet\n0-7: A\n4-9: B\n8-15: C\n");
    CHECK(picture.reports("line 3"));
    CHECK(!picture.shows("B"));
    CHECK(picture.shows("C"));
}

TEST_CASE("packet: bitOrder descending puts the highest bit first") {
    const std::string body = "packet\n0-7: Low\n8-31: High\n";
    const Drawing usual = drawn(body);
    const Drawing turned = drawn("---\nconfig:\n  packet:\n    bitOrder: descending\n---\n" + body);
    CHECK_EQ(turned.report(), "");
    CHECK(middle_x(usual.word("Low")->box) < middle_x(usual.word("High")->box));
    CHECK(middle_x(turned.word("Low")->box) > middle_x(turned.word("High")->box));
    CHECK(turned.word("31")->box.x < turned.word("8")->box.x);
}

// -- heatmap -----------------------------------------------------------------------

TEST_CASE("values are written for readers, not as data") {
    CHECK_EQ(cworks::format_double_plain(100000.0), "100000");
    CHECK_EQ(cworks::format_double_plain(0.1 + 0.2), "0.3");
    CHECK_EQ(cworks::format_double_plain(-1234567.875), "-1234567.875");
    CHECK_EQ(cworks::format_double_plain(123456789012345.0), "123456789012345");
    CHECK_EQ(cworks::format_double_plain(0.00000125), "0.00000125");
    CHECK_EQ(cworks::format_double_plain(-0.0), "0");
    CHECK_EQ(cworks::format_double_plain(2e20), "2e+20");
    CHECK_EQ(cworks::format_double_plain(1e-9), "1e-09");
    CHECK_EQ(cworks::format_double_fixed(-0.001, 2), "0");

    CHECK(drawn("pie showData\n  \"a\" : 100000\n  \"b\" : 0.5\n").shows("a [100000]"));
    // A sum, which has no short form of its own.
    CHECK(drawn("treemap-beta\n\"all\"\n  \"a\": 0.1\n  \"b\": 0.2\n").shows("0.3"));
    CHECK(drawn("treemap-beta\n\"all\"\n  \"a\": 100000\n  \"b\": 200000\n").shows("300,000"));
    CHECK(drawn("heatmap-beta\n  columns [a, b]\n  row \"r\" [100000, 0]\n").all("100000").size() == 2u);
}

TEST_CASE("heatmap: the ticks of the legend are exact and all different") {
    const auto ticks = [](const std::string& config, const std::string& cells) {
        const Drawing picture = drawn("---\nconfig:\n  heatmap:\n    showValues: false\n" + config +
                                      "---\nheatmap-beta\n  columns [a, b]\n  row r [" + cells + "]\n");
        std::string out;
        for (const probe::Word& word : picture.words)
            if (!word.text.empty() && word.text.front() >= '0' && word.text.front() <= '9')
                out += (out.empty() ? "" : " ") + word.text;
        return out;
    };
    CHECK_EQ(ticks("", "0, 1.2"), "0 0.2 0.4 0.6 0.8 1 1.2");
    CHECK_EQ(ticks("    valueFormat: percent\n", "0, 1"), "0% 20% 40% 60% 80% 100%");
    CHECK_EQ(ticks("    valueFormat: percent\n", "0, 0.01"), "0% 0.2% 0.4% 0.6% 0.8% 1%");
    CHECK_EQ(ticks("    decimals: 2\n", "0, 1"), "0.00 0.20 0.40 0.60 0.80 1.00");
    CHECK_EQ(ticks("    decimals: 0\n", "0, 1"), "0 0.2 0.4 0.6 0.8 1");
}

TEST_CASE("heatmap: names are read as labels") {
    const Drawing picture = drawn(
        "heatmap-beta\n  title R&amp;D\n  subtitle \"by <i>team</i>\"\n  columns [\"a&lt;b\", c]\n"
        "  row \"one#colon; two\" [1, 2]\n");
    for (const char* text : {"R&D", "by team", "a<b", "one: two"}) CHECK(picture.shows(text));
}
