// ckplots tests — ER diagrams: entities, attributes, relations and their ends
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cworks/microtest.hpp>

#include <chrono>
#include <string>
#include <vector>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"
#include "relation_probe.hpp"

using probe::Drawing;
using probe::drawn;
using probe::ends;
using probe::inside;
using probe::region;
using probe::relation;

namespace {

/// The examples of https://mermaid.js.org/syntax/entityRelationshipDiagram.html,
/// every one of which has to be drawn without a complaint.
const std::vector<const char*>& documented() {
    static const std::vector<const char*> all = {
        "---\ntitle: Order example\n---\nerDiagram\n    CUSTOMER ||--o{ ORDER : places\n"
        "    ORDER ||--|{ LINE-ITEM : contains\n    CUSTOMER }|..|{ DELIVERY-ADDRESS : uses\n",
        "erDiagram\n    CUSTOMER ||--o{ ORDER : places\n    CUSTOMER {\n        string name\n"
        "        string custNumber\n        string sector\n    }\n    ORDER ||--|{ LINE-ITEM : contains\n"
        "    ORDER {\n        int orderNumber\n        string deliveryAddress\n    }\n    LINE-ITEM {\n"
        "        string productCode\n        int quantity\n        float pricePerUnit\n    }\n",
        "erDiagram\n    \"This ❤ Unicode\"\n",
        "erDiagram\n    \"This **is** _Markdown_\"\n",
        "erDiagram\n    CAR ||--o{ NAMED-DRIVER : allows\n    PERSON }o..o{ NAMED-DRIVER : is\n",
        "erDiagram\n    CAR 1 to zero or more NAMED-DRIVER : allows\n"
        "    PERSON many(0) optionally to 0+ NAMED-DRIVER : is\n",
        "erDiagram\n    CAR ||--o{ NAMED-DRIVER : allows\n    CAR {\n        string registrationNumber\n"
        "        string make\n        string model\n    }\n    PERSON ||--o{ NAMED-DRIVER : is\n    PERSON {\n"
        "        string firstName\n        string? middleName\n        string lastName\n        int age\n    }\n",
        "erDiagram\n    p[Person] {\n        string firstName\n        string lastName\n    }\n"
        "    a[\"Customer Account\"] {\n        string email\n    }\n    p ||--o| a : has\n",
        "erDiagram\n    CAR ||--o{ NAMED-DRIVER : allows\n    CAR {\n        string registrationNumber PK\n"
        "        string make\n        string model\n        string[] parts\n    }\n"
        "    PERSON ||--o{ NAMED-DRIVER : is\n    PERSON {\n        string driversLicense PK \"The license #\"\n"
        "        string(99) firstName \"Only 99 characters are allowed\"\n        string lastName\n"
        "        string phone UK\n        int age\n    }\n    NAMED-DRIVER {\n"
        "        string carRegistrationNumber PK, FK\n        string driverLicence PK, FK\n    }\n"
        "    MANUFACTURER only one to zero or more CAR : makes\n",
        "erDiagram\n    direction TB\n    CUSTOMER ||--o{ ORDER : places\n    CUSTOMER {\n        string name\n"
        "        string custNumber\n        string sector\n    }\n    ORDER ||--|{ LINE-ITEM : contains\n",
        "erDiagram\n    direction LR\n    CUSTOMER ||--o{ ORDER : places\n    CUSTOMER {\n        string name\n"
        "    }\n    ORDER ||--|{ LINE-ITEM : contains\n",
        "erDiagram\n    subgraph title1\n        CUSTOMER\n        CUSTOMER {\n            string name\n"
        "            string custNumber\n            string sector\n        }\n    end\n    subgraph title2\n"
        "        CAR ||--o{ NAMED-DRIVER : allows\n        subgraph title3\n            PERSON\n"
        "            PERSON {\n                string firstName\n                string lastName\n"
        "                int age\n            }\n        end\n    end\n",
        "erDiagram\n    subgraph title1\n        CUSTOMER\n    end\n",
        "erDiagram\n    subgraph \"Customer Domain\"\n        CUSTOMER\n    end\n",
        "erDiagram\n    subgraph id1 [title 1]\n        CUSTOMER\n    end\n",
        "erDiagram\n    subgraph title1\n        A1 ||--|| A2 : links\n    end\n\n    subgraph title2\n"
        "        B1 ||--|| B2 : links\n    end\n\n    subgraph title3\n        C1 ||--|| C2 : links\n    end\n\n"
        "    title1 ||--|| title2 : links\n    title2 ||--|| title3 : links\n    title2 ||--|| C2 : links\n",
        "erDiagram\n    direction LR\n    subgraph TOP\n        direction TB\n        subgraph B1\n"
        "            direction RL\n            I1 ||--|| F1 : links\n        end\n        subgraph B2\n"
        "            direction BT\n            I2 ||--|| F2 : links\n        end\n    end\n"
        "    A ||--|| TOP : links\n    TOP ||--|| B : links\n    B1 ||--|| B2 : links\n",
        "erDiagram\n    id1||--||id2 : label\n    style id1 fill:#f9f,stroke:#333,stroke-width:4px\n"
        "    style id2 fill:#bbf,stroke:#f66,stroke-width:2px,color:#fff,stroke-dasharray: 5 5\n",
        "erDiagram\n    direction TB\n    CAR:::someclass {\n        string registrationNumber\n"
        "        string make\n        string model\n    }\n    PERSON:::someclass {\n        string firstName\n"
        "        string lastName\n        int age\n    }\n    HOUSE:::someclass\n\n    classDef someclass fill:#f96\n",
        "erDiagram\n    CAR {\n        string registrationNumber\n        string make\n        string model\n    }\n"
        "    PERSON {\n        string firstName\n        string lastName\n        int age\n    }\n"
        "    PERSON:::foo ||--|| CAR : owns\n    PERSON o{--|| HOUSE:::bar : has\n\n"
        "    classDef foo stroke:#f00\n    classDef bar stroke:#0f0\n    classDef foobar stroke:#00f\n",
        "erDiagram\n    CAR {\n        string registrationNumber\n        string make\n    }\n    PERSON {\n"
        "        string firstName\n    }\n    PERSON:::foo ||--|| CAR : owns\n"
        "    PERSON o{--|| HOUSE:::bar : has\n\n    classDef default fill:#f9f,stroke-width:4px\n"
        "    classDef foo stroke:#f00\n    classDef bar stroke:#0f0\n",
    };
    return all;
}

std::string problems(const Drawing& d) {
    std::string out = d.report();
    for (const std::string& problem : cdiagram_test::overlap_problems(d.scene, d.regions)) out += problem + "\n";
    return out;
}

bool within(const cplot::RectF* in, const cplot::RectF* out) {
    return in != nullptr && out != nullptr && cdiagram_test::overlap_detail::holds(*out, *in, 0.0);
}

} // namespace

TEST_CASE("ER: every documented example is drawn, without a warning or an overlap") {
    for (const char* source : documented()) {
        CHECK_EQ(problems(drawn(source)), std::string());
        for (const char* dir : {"BT", "LR", "RL"})
            CHECK_EQ(problems(drawn(probe::turned(source, "erDiagram", dir))), std::string());
    }
}

TEST_CASE("ER: every cardinality in symbols and in words, at the end where it is written") {
    const struct {
        const char* relation;
        const char* expected;
    } cases[] = {
        {"||--o{", "A [||] -- [o{] B"},
        {"|o--o|", "A [|o] -- [|o] B"},
        {"}o--o{", "A [o{] -- [o{] B"},
        {"}|--|{", "A [|{] -- [|{] B"},
        {"||..||", "A [||] .. [||] B"},
        {"||.-||", "A [||] .. [||] B"},
        {"||-.||", "A [||] .. [||] B"},
        {"o{--|o", "A [o{] -- [|o] B"},
        {"|{--}|", "A [|{] -- [|{] B"},
        {"o|--}o", "A [|o] -- [o{] B"},
        {"one or zero to zero or one", "A [|o] -- [|o] B"},
        {"one or more to one or many", "A [|{] -- [|{] B"},
        {"many(1) to 1+", "A [|{] -- [|{] B"},
        {"zero or more to zero or many", "A [o{] -- [o{] B"},
        {"many(0) optionally to 0+", "A [o{] .. [o{] B"},
        {"only one to 1", "A [||] -- [||] B"},
        {"one to many", "A [||] -- [o{] B"},
        {"Only One  to   ZERO or more", "A [||] -- [o{] B"},
        {"1--0+", "A [||] -- [o{] B"},
        {"|| to 1+", "A [||] -- [|{] B"},
    };
    for (const char* dir : {"TB", "BT", "LR", "RL"})
        for (const auto& c : cases) {
            const Drawing d =
                drawn(std::string("erDiagram\n  direction ") + dir + "\n  A " + c.relation + " B : x\n");
            CHECK_EQ(ends(relation(d, 0)), std::string(c.expected));
            CHECK_EQ(problems(d), std::string());
            CHECK_EQ(d.regions.size(), 3u);
            CHECK(d.shows("x"));
        }
}

TEST_CASE("ER: relations need no blanks and no label") {
    const Drawing d = drawn("erDiagram\n  A||--o{B:has\n  B ||--|| C\n  C ||--|| D : \"\"\n"
                            "  D ||--|| E : is part of the whole\n  E ||--|| F : \"quoted: text\"\n"
                            "  \"G h\"|o..o|\"J: k\" : \"\"\n");
    CHECK(cdiagram_test::overlap_problems(d.scene, d.regions).empty());
    CHECK_EQ(d.diagnostics.size(), 1u);
    CHECK(d.reports("er (line 3): Mermaid wants a label"));
    CHECK_EQ(ends(relation(d, 0)), std::string("A [||] -- [o{] B"));
    CHECK_EQ(ends(relation(d, 1)), std::string("B [||] -- [||] C"));
    CHECK_EQ(ends(relation(d, 5)), std::string("G h [|o] .. [|o] J: k"));
    for (const char* text : {"has", "is part of the whole", "quoted: text", "G h", "J: k"}) CHECK(d.shows(text));
    CHECK_EQ(d.words.size(), 11u);
}

TEST_CASE("ER: a self-relation and several between the same pair") {
    for (const char* dir : {"TB", "BT", "LR", "RL"}) {
        const Drawing d = drawn(std::string("erDiagram\n  direction ") + dir +
                                "\n  EMPLOYEE ||--o{ EMPLOYEE : manages\n  EMPLOYEE |o..|{ EMPLOYEE : mentors\n"
                                "  EMPLOYEE }|--|| TEAM : \"works in\"\n  TEAM |o--|| EMPLOYEE : \"is led by\"\n"
                                "  EMPLOYEE }o..o{ TEAM : visits\n");
        CHECK_EQ(problems(d), std::string());
        CHECK_EQ(ends(relation(d, 0)), std::string("EMPLOYEE [||] -- [o{] EMPLOYEE"));
        CHECK_EQ(ends(relation(d, 1)), std::string("EMPLOYEE [|o] .. [|{] EMPLOYEE"));
        CHECK_EQ(ends(relation(d, 2)), std::string("EMPLOYEE [|{] -- [||] TEAM"));
        CHECK_EQ(ends(relation(d, 3)), std::string("TEAM [|o] -- [||] EMPLOYEE"));
        CHECK_EQ(ends(relation(d, 4)), std::string("EMPLOYEE [o{] .. [o{] TEAM"));
        for (const char* text : {"manages", "mentors", "works in", "is led by", "visits"}) CHECK(d.shows(text));
    }
}

TEST_CASE("ER: many relations at one entity leave room for each crow's foot") {
    std::string source = "erDiagram\n";
    for (int i = 0; i < 10; ++i) source += "  HUB }|--o{ E" + std::to_string(i) + " : r" + std::to_string(i) + "\n";
    for (const char* dir : {"TB", "LR"}) {
        const Drawing d = drawn(probe::turned(source, "erDiagram", dir));
        CHECK_EQ(problems(d), std::string());
        for (std::size_t i = 0; i < 10; ++i) {
            const probe::Relation one = relation(d, i);
            CHECK_EQ(ends(one), "HUB [|{] -- [o{] E" + std::to_string(i));
            for (std::size_t j = 0; j < i; ++j)
                CHECK(probe::distance(one.from.at, relation(d, j).from.at) > 13.0);
        }
    }
}

TEST_CASE("ER: attributes stand in columns: type, name, keys, comment") {
    const Drawing d = drawn("erDiagram\n"
                            "  PERSON {\n"
                            "    string license PK \"The license } #\"\n"
                            "    string(99) firstName \"Only 99\"\n"
                            "    decimal(10, 2) balance UK\n"
                            "    int[] parts\n"
                            "    string? middle\n"
                            "    varchar *id PK,FK , UK \"all\"\n"
                            "    List~Map~int, x~~ generic\n"
                            "    größe_x-y höhe\n"
                            "    int x\"tight\"\n"
                            "  }\n");
    CHECK_EQ(problems(d), std::string());
    const std::vector<std::vector<std::string>> rows = {
        {"string", "license", "PK", "The license } #"},
        {"string(99)", "firstName", "", "Only 99"},
        {"decimal(10, 2)", "balance", "UK", ""},
        {"int[]", "parts", "", ""},
        {"string?", "middle", "", ""},
        {"varchar", "*id", "PK, FK, UK", "all"},
        {"List<Map<int, x>>", "generic", "", ""},
        {"größe_x-y", "höhe", "", ""},
        {"int", "x", "", "tight"},
    };
    std::size_t at = 1;  // behind the title
    std::vector<double> column(4, -1.0);
    double below = 0.0;
    for (const std::vector<std::string>& row : rows) {
        double row_top = below;
        for (std::size_t c = 0; c < 4; ++c) {
            if (row[c].empty()) continue;
            CHECK(at < d.words.size());
            if (at >= d.words.size()) return;
            const probe::Word& word = d.words[at++];
            CHECK_EQ(word.text, row[c]);
            CHECK(inside(&word, region(d, "PERSON")));
            if (column[c] < 0.0) column[c] = word.box.x;
            CHECK_APPROX_EPS(word.box.x, column[c], 0.01);
            CHECK(word.box.y >= row_top);
            below = std::max(below, word.box.y + word.box.h);
        }
    }
    CHECK_EQ(at, d.words.size());
    CHECK(column[0] < column[1] && column[1] < column[2] && column[2] < column[3]);
}

TEST_CASE("ER: blocks on one line, in pieces and empty") {
    const Drawing d = drawn("erDiagram\n  A { int id PK string name \"the name\" }\n  B {}\n  C{\n    int x}\n"
                            "  A {\n    int more\n  }\n  D { int y } \n  D ||--|| A : z\n");
    CHECK_EQ(problems(d), std::string());
    for (const char* text : {"id", "PK", "name", "the name", "more"}) CHECK(inside(d.word(text), region(d, "A")));
    CHECK(inside(d.word("x"), region(d, "C")) && inside(d.word("y"), region(d, "D")));
    CHECK_EQ(ends(relation(d, 0)), std::string("D [||] -- [||] A"));
}

TEST_CASE("ER: names, quoted names and aliases") {
    const Drawing d = drawn("erDiagram\n  p[Person] {\n    int id\n  }\n  a[\"Customer & <br/>Account\"]\n"
                            "  \"Kunden Übersicht\"\n  Straße_1\n  注文\n  \"the **bold** name\"\n  shop.order-line\n"
                            "  p ||--o| a : has\n  p ||--|| \"Kunden Übersicht\" : x\n  注文 ||--|| Straße_1 : y\n"
                            "  one ||--|| to : z\n  u-boot[\"U\"] ||--|| w : t\n");
    CHECK_EQ(problems(d), std::string());
    for (const char* text : {"Person", "Customer &", "Account", "Kunden Übersicht", "Straße_1", "注文",
                             "shop.order-line", "one", "to", "U"})
        CHECK(d.shows(text));
    CHECK(!d.shows("p") && !d.shows("a") && !d.mentions("**") && !d.mentions("\"") && !d.shows("u-boot"));
    CHECK_EQ(ends(relation(d, 0)), std::string("p [||] -- [|o] a"));
    CHECK_EQ(ends(relation(d, 1)), std::string("p [||] -- [||] Kunden Übersicht"));
    CHECK_EQ(ends(relation(d, 2)), std::string("注文 [||] -- [||] Straße_1"));
}

TEST_CASE("ER: a name or an alias in quotes is Markdown, a bare one is not") {
    const Drawing d = drawn("erDiagram\n  \"This **is** _Markdown_\"\n  a[\"an _alias_\"]\n  b[\"`with _ticks_`\"]\n"
                            "  __init__\n  c[__bare__]\n  \"This **is** _Markdown_\" ||--|| a : x\n");
    CHECK_EQ(problems(d), std::string());
    for (const char* text : {"Markdown", "alias", "ticks"}) {
        const probe::Word* word = d.word(text);
        REQUIRE(word != nullptr);
        CHECK(word->font.style == cplot::FontStyle::Italic);
    }
    CHECK(d.shows("__init__") && d.shows("__bare__"));
    CHECK(!d.mentions("**") && !d.mentions("`") && !d.mentions("_Markdown_"));
}

TEST_CASE("ER: a word of the language can name an entity") {
    const Drawing d = drawn("erDiagram\n  style ||--|| class : a\n  title ||--o{ end : b\n"
                            "  direction {\n    int x\n  }\n  order only one to many click : c\n"
                            "  many many to one one : d\n  1 1 to 1 to : e\n");
    CHECK_EQ(problems(d), std::string());
    CHECK_EQ(ends(relation(d, 0)), std::string("style [||] -- [||] class"));
    CHECK_EQ(ends(relation(d, 1)), std::string("title [||] -- [o{] end"));
    CHECK_EQ(ends(relation(d, 2)), std::string("order [||] -- [o{] click"));
    CHECK_EQ(ends(relation(d, 3)), std::string("many [o{] -- [||] one"));
    CHECK_EQ(ends(relation(d, 4)), std::string("1 [||] -- [||] to"));
    CHECK(inside(d.word("x"), region(d, "direction")));
}

TEST_CASE("ER: subgraphs are frames, nested, with relations and directions of their own") {
    const Drawing d = drawn("erDiagram\n  direction TB\n  subgraph \"Customer Domain\"\n    CUSTOMER {\n"
                            "      int id\n    }\n    subgraph inner [Inner part]\n      direction LR\n"
                            "      X ||--|| Y : near\n    end\n  end\n  subgraph id1 [title 1]\n    ORDER\n  end\n"
                            "  \"Customer Domain\" ||--o{ ORDER : contains\n  id1 |o--|| REPORT : feeds\n"
                            "  CUSTOMER ||--|| X : has\n  style id1 fill:#eef,stroke:#00f\n");
    CHECK_EQ(problems(d), std::string());
    const cplot::RectF *domain = region(d, "Customer Domain", 2), *inner = region(d, "inner", 2),
                       *one = region(d, "id1", 2);
    CHECK(within(inner, domain) && !within(one, domain));
    CHECK(within(region(d, "CUSTOMER"), domain) && !within(region(d, "CUSTOMER"), inner));
    CHECK(within(region(d, "X"), inner) && within(region(d, "Y"), inner));
    CHECK(within(region(d, "ORDER"), one) && !within(region(d, "REPORT"), one));
    // The title of the second one takes two lines to stand beside the relation
    // that comes in there.
    CHECK(inside(d.word("Inner part"), inner) && inside(d.word("title"), one) && inside(d.word("1"), one));
    CHECK(!d.shows("id1"));
    CHECK_EQ(ends(relation(d, 0)), std::string("X [||] -- [||] Y"));
    CHECK_EQ(ends(relation(d, 1)), std::string("Customer Domain [||] -- [o{] ORDER"));
    CHECK_EQ(ends(relation(d, 2)), std::string("id1 [|o] -- [||] REPORT"));
    CHECK(region(d, "Customer Domain") == nullptr && region(d, "id1") == nullptr);
    // The other direction holds inside, here where nothing else reaches in.
    const Drawing alone = drawn("erDiagram\n  subgraph s\n    direction LR\n    X ||--|| Y : near\n  end\n"
                                "  A ||--|| B : down\n");
    CHECK_EQ(problems(alone), std::string());
    CHECK(region(alone, "Y")->x > region(alone, "X")->x + region(alone, "X")->w);
    CHECK(region(alone, "B")->y > region(alone, "A")->y + region(alone, "A")->h);
}

TEST_CASE("ER: styles reach the entity they name, and stay readable") {
    const Drawing d = drawn("erDiagram\n  A:::hot {\n    int x\n  }\n  B\n  C:::cold,wide\n  \"D e\"\n"
                            "  style B,\"D e\" fill:#003,stroke:#0f0,stroke-width:3px\n  class A wide\n"
                            "  classDef hot fill:#f96,color:#123456\n  classDef cold fill:#000050\n"
                            "  classDef wide,other stroke-width:5px,font-size:18px,font-weight:normal\n");
    CHECK_EQ(problems(d), std::string());
    const auto fill = [&](const char* text) { return *d.box_of(text)->style.fill; };
    CHECK(fill("A") == cplot::Color::rgb(0xFF9966) && d.word("A")->color == cplot::Color::rgb(0x123456));
    CHECK(fill("B") == cplot::Color::rgb(0x000033) && fill("D e") == cplot::Color::rgb(0x000033));
    CHECK(fill("C") == cplot::Color::rgb(0x000050));
    CHECK_EQ(d.box_of("C")->style.stroke_width, 5.0);
    CHECK_EQ(d.word("C")->font.size, 18.0);
    CHECK(d.word("C")->font.weight == cplot::FontWeight::Normal && d.word("B")->font.weight == cplot::FontWeight::Bold);
    for (const char* text : {"B", "C", "D e"}) CHECK(probe::contrast(d.word(text)->color, fill(text)) >= 4.5);
}

TEST_CASE("ER: text has contrast in every mode") {
    const std::string source = "erDiagram\n  subgraph S\n    subgraph T\n      A {\n        int id PK \"why\"\n"
                               "      }\n      B\n    end\n  end\n  A ||--o{ B : label\n";
    for (const cdiagram::ThemeMode mode :
         {cdiagram::ThemeMode::Light, cdiagram::ThemeMode::Dark, cdiagram::ThemeMode::Grayscale}) {
        cdiagram::RenderOptions options;
        options.mode = mode;
        const Drawing d = drawn(source, options);
        for (const probe::Word& word : d.words) {
            cplot::Color ground = mode == cdiagram::ThemeMode::Dark ? cplot::Color::rgb(0x1E1E28)
                                                                    : cplot::Color::rgb(0xFFFFFF);
            for (const probe::Shape& shape : d.shapes)
                if (shape.style.fill && shape.kind != "polygon" && inside(&word, &shape.box))
                    ground = probe::over(*shape.style.fill, ground);
            CHECK(probe::contrast(word.color, ground) >= 4.5);
        }
    }
}

TEST_CASE("ER: what has no effect is reported with its line") {
    const struct {
        const char* statement;
        const char* part;
    } cases[] = {
        {"direction up", "up"},
        {"A ||-- B : x", "A ||-- B"},
        {"A --> B", "A --> B"},
        {"A ||--|| B extra", "A ||--|| B extra"},
        {"A ||--|| : x", "A ||--||"},
        {"two words", "two words"},
        {"style Z fill:#f00", "Z"},
        {"style A", "'style'"},
        {"class Z hot", "Z"},
        {"class A cold", "cold"},
        {"A:::cold", "cold"},
        {"click A call f()", "'click'"},
        {"click A", "no address"},
        {"click A \"javascript:alert(1)\"", "could run a script"},
        {"click Z \"https://x.example\"", "Z"},
        {"end", "'end'"},
        {"style", "'style'"},
        {"subgraph", "'subgraph'"},
        {"}", "'}'"},
        {"A[Other]", "First"},
        {"A { int }", "'int' has no name"},
        {"A { \"x\" }", "is no attribute"},
    };
    for (const auto& c : cases) {
        const Drawing d = drawn(std::string("erDiagram\n  A[First]\n  ") + c.statement +
                                "\n  classDef hot fill:#f96\n");
        CHECK_EQ(d.diagnostics.size(), 1u);
        CHECK(d.reports("er (line 3): "));
        CHECK(d.reports(c.part));
        CHECK(region(d, "A") != nullptr && d.shows("First"));
        for (const char* phantom : {"Z", "two", "words", "B", "up"}) CHECK(region(d, phantom) == nullptr);
    }
    const Drawing extra = drawn("erDiagram\n  A {\n    int id PK FK \"c\" more words\n    int next\n  }\n");
    CHECK(extra.reports("(line 3): 'more words' behind the attribute 'id'"));
    CHECK(extra.shows("PK, FK") && extra.shows("next") && !extra.shows("words"));
    CHECK(drawn("erDiagram\n  A {\n    int x\n").reports("(line 2): the attributes of 'A' are never closed"));
    CHECK(drawn("erDiagram\n  subgraph s\n    A\n").reports("(line 2): the subgraph is never closed"));
    CHECK(drawn("---\nconfig:\n  er:\n    layoutDirection: up\n---\nerDiagram\n  A\n").reports("layoutDirection"));
    CHECK(drawn("---\nconfig:\n  er:\n    fontSize: 1000\n---\nerDiagram\n  A\n").reports("fontSize"));
    CHECK_THROWS_AS(cdiagram::render("erDiagram\n"), cdiagram::Error);
}

TEST_CASE("ER: what is said twice, in two ways, is reported with its line") {
    const struct {
        const char* source;
        const char* says;
        const char* shows;
    } cases[] = {
        {"direction LR\n  direction TB\n  A", "(line 3): 'direction' stands in line 2 already", "A"},
        {"direction LR\n  subgraph s\n    direction TB\n    direction LR\n    A\n  end",
         "(line 5): 'direction' stands in line 4 already", "A"},
        {"A[One]\n  A[Two]", "(line 3): entity 'A' is already shown as 'One'", "One"},
        {"subgraph s\n    A\n  end\n  subgraph t\n    A\n    B\n  end",
         "(line 6): entity 'A' already stands in the subgraph 's'", "B"},
        {"subgraph s\n    A\n  end\n  subgraph s\n    B\n  end", "(line 5): a subgraph 's' exists already", "B"},
        {"A\n  click A \"https://a.example\"\n  click A \"https://b.example\"",
         "(line 4): entity 'A' has another link already", "A"},
        {"A ||--|| B", "(line 2): Mermaid wants a label behind a relation", "B"},
    };
    for (const auto& c : cases) {
        const Drawing d = drawn(std::string("erDiagram\n  ") + c.source + "\n");
        CHECK(d.reports(c.says));
        CHECK(d.shows(c.shows));
        CHECK_EQ(d.diagnostics.size(), 1u);
    }
    const Drawing d = drawn("erDiagram\n  A[One] {\n    int x\n  }\n  A[One] {\n    int y\n  }\n  A ||--|| B : \"\"\n");
    CHECK_EQ(d.report(), std::string());
    CHECK(d.shows("x") && d.shows("y"));
}

TEST_CASE("ER: the accessibility texts are no entities") {
    const Drawing d = drawn("erDiagram\n  accTitle: The orders\n  accDescr {\n    Who orders\n    what\n  }\n"
                            "  A ||--o{ B : has\n");
    CHECK_EQ(problems(d), std::string());
    CHECK_EQ(ends(relation(d, 0)), std::string("A [||] -- [o{] B"));
    for (const char* phantom : {"accTitle", "accDescr", "Who", "what"})
        CHECK(region(d, phantom) == nullptr);
}

TEST_CASE("ER: the configuration changes the drawing") {
    const std::string body = "erDiagram\n  A ||--|| B : x\n  A ||--|| C : y\n";
    const auto with = [&](const std::string& config) {
        const Drawing d = drawn("---\nconfig:\n  er:\n    " + config + "\n---\n" + body);
        CHECK_EQ(problems(d), std::string());
        return d;
    };
    const Drawing usual = drawn(body);
    const auto gap = [](const Drawing& d) {
        return cplot::Point{std::abs(region(d, "C")->x - region(d, "B")->x) - region(d, "B")->w,
                            region(d, "B")->y - region(d, "A")->y - region(d, "A")->h};
    };
    CHECK(region(with("layoutDirection: LR"), "B")->x > region(usual, "A")->x + region(usual, "A")->w);
    CHECK(region(with("minEntityWidth: 220"), "B")->w >= 220.0);
    CHECK_EQ(with("fontSize: 20").word("B")->font.size, 20.0);
    CHECK(region(with("minEntityHeight: 90"), "B")->h >= 90.0);
    CHECK(region(with("entityPadding: 30"), "B")->h > region(usual, "B")->h + 30.0);
    CHECK(with("diagramPadding: 70").scene.width > usual.scene.width + 80.0);
    CHECK(gap(with("nodeSpacing: 120")).x > gap(usual).x + 60.0);
    CHECK(gap(with("rankSpacing: 160")).y > gap(usual).y + 60.0);
}

TEST_CASE("ER: long texts wrap and boxes hold them") {
    const std::string words = "a rather long text that nobody would want to read on one single line of a picture";
    const Drawing d = drawn("erDiagram\n  A[\"" + words + "\"] {\n    int x \"" + words + "\"\n    int y\n  }\n"
                            "  A ||--o{ B : \"" + words + "\"\n");
    CHECK_EQ(problems(d), std::string());
    CHECK(region(d, "A")->w < 400.0);
    CHECK_EQ(d.words_outside(), std::string());
    CHECK(d.word("y")->box.y > d.word("x")->box.y + 20.0);  // below the whole comment
}

TEST_CASE("ER: hostile input is bounded") {
    const auto repeated = [](const char* text, int times) {
        std::string out;
        for (int i = 0; i < times; ++i) out += text;
        return out;
    };
    for (const std::string& body :
         {repeated("}", 50000), repeated("A{}", 20000), "A{" + repeated("(", 50000),
          "A{" + repeated("( ", 25000), "A{" + repeated("~a", 50000), "A{" + repeated("a~b ", 20000),
          "A{" + repeated("a b ", 20000) + "}", repeated("subgraph a\n", 20000) + "A", repeated("\"", 50001),
          repeated("A.", 50000) + "A", repeated("A[", 50000), "A" + repeated(":::a", 30000),
          "A ||--|| " + repeated("one or ", 30000), "A{" + repeated("x\"", 40000)})
    {
        const auto started = std::chrono::steady_clock::now();
        (void)cdiagram::check("erDiagram\n" + body + "\n");
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
        CHECK(elapsed.count() < 5.0);  // milliseconds; the margin is for a loaded machine
    }
    std::string deep = "erDiagram\n";
    for (int i = 0; i < 60; ++i) deep += "subgraph s" + std::to_string(i) + "\n";
    deep += "A\n" + repeated("end\n", 60);
    CHECK(drawn(deep).reports("24 deep"));
}
