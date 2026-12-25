// ckplots cdiagram — what all diagram sources have in common
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cworks/microtest.hpp>

#include <string>
#include <vector>

#include "cdiagram/diagram.hpp"
#include "scene_probe.hpp"
#include "source.hpp"

using cdiagram::DiagramType;
using cdiagram::detail::Document;
using cdiagram::detail::SourceLine;
using probe::drawn;

namespace {

/// The statements as "line:text", one after the other.
std::string statements(const std::string& source, DiagramType type) {
    const cdiagram::RenderOptions options;
    const Document document(source, type, options);
    std::string out;
    for (const SourceLine& line : document.statements()) {
        if (!out.empty()) out += "|";
        out += std::to_string(line.number) + ":" + line.text;
    }
    return out;
}

/// One small diagram of every type, its first line apart.
struct Sample {
    const char* header;
    const char* body;
};

const std::vector<Sample>& samples() {
    static const std::vector<Sample> all = {
        {"flowchart TD", "  A --> B\n"},
        {"sequenceDiagram", "  A->>B: hi\n"},
        {"classDiagram", "  A <|-- B\n"},
        {"stateDiagram-v2", "  [*] --> S\n"},
        {"erDiagram", "  A ||--o{ B : has\n"},
        {"gantt", "  dateFormat YYYY-MM-DD\n  section S\n  Work :a1, 2024-01-01, 3d\n"},
        {"pie", "  \"A\" : 1\n  \"B\" : 2\n"},
        {"journey", "  section S\n  Walk: 5: Me\n"},
        {"mindmap", "  root\n    leaf\n"},
        {"timeline", "  2001 : one\n"},
        {"gitGraph", "  commit\n  commit\n"},
        {"quadrantChart", "  P: [0.2, 0.3]\n"},
        {"requirementDiagram", "  requirement r {\n  id: 1\n  text: t\n  }\n"},
        {"C4Context", "  Person(u, \"User\")\n"},
        {"xychart-beta", "  x-axis [a, b]\n  bar [1, 2]\n"},
        {"sankey-beta", "  A,B,5\n"},
        {"block-beta", "  a b\n"},
        {"packet-beta", "  0-7: \"A\"\n"},
        {"kanban", "  c1[To do]\n    t1[Task]\n"},
        {"architecture-beta", "  service db[DB]\n"},
        {"radar-beta", "  axis a, b, c\n  curve k{1, 2, 3}\n"},
        {"treemap-beta", "  \"R\"\n    \"L\": 5\n"},
        {"zenuml", "  A->B: hi\n"},
    };
    return all;
}

} // namespace

TEST_CASE("accTitle and accDescr name every type of diagram and are drawn in none") {
    for (const Sample& sample : samples()) {
        const std::string source = std::string(sample.header) +
                                   "\n  accTitle: Spoken name\n  accDescr: What it shows\n" +
                                   sample.body;
        const probe::Drawing d = drawn(source);
        const std::string name = sample.header;
        CHECK_EQ(name + ": " + d.scene.meta_title, name + ": Spoken name");
        CHECK_EQ(name + ": " + d.scene.meta_description, name + ": What it shows");
        CHECK(!d.mentions("acc"));
        CHECK(!d.mentions("Spoken"));
        CHECK_EQ(name + ": " + d.report(), name + ": ");
        // The picture is the one without them.
        const probe::Drawing plain = drawn(std::string(sample.header) + "\n" + sample.body);
        CHECK_EQ(d.words.size(), plain.words.size());
        CHECK_EQ(d.shapes.size(), plain.shapes.size());
        CHECK_EQ(d.scene.height, plain.scene.height);
    }
}

TEST_CASE("a description in braces runs over several lines in every type") {
    for (const Sample& sample : samples()) {
        const std::string source = std::string(sample.header) +
                                   "\n  accDescr {\n    First line;\n    second: \"line\n  }\n" +
                                   sample.body;
        const probe::Drawing d = drawn(source);
        const std::string name = sample.header;
        CHECK_EQ(name + ": " + d.scene.meta_description,
                 name + ": First line;\nsecond: \"line");
        CHECK_EQ(name + ": " + d.report(), name + ": ");
    }
}

TEST_CASE("comments and directives are read before every parser") {
    for (const Sample& sample : samples()) {
        const std::string source = "%%{init: {\"securityLevel\": \"loose\"}}%%\n%% first\n" +
                                   std::string(sample.header) + "\n  %% a comment: [x] --> \"y\n" +
                                   sample.body + "%% last";
        const probe::Drawing d = drawn(source);
        const std::string name = sample.header;
        CHECK(!d.mentions("comment"));
        CHECK_EQ(name + ": " + d.report(), name + ": ");
    }
}

TEST_CASE("front matter titles every type of diagram") {
    for (const Sample& sample : samples()) {
        const probe::Drawing d = drawn("---\ntitle: The & title\n---\n" +
                                       std::string(sample.header) + "\n" + sample.body);
        const std::string name = sample.header;
        CHECK_EQ(name + ": " + std::to_string(d.all("The & title").size()), name + ": 1");
        CHECK_EQ(d.scene.meta_title, std::string("The & title"));
        CHECK_EQ(name + ": " + d.words_outside(), name + ": ");
        CHECK_EQ(name + ": " + d.overlapping_words(), name + ": ");
    }
}

TEST_CASE("a picture without a title is named after its type") {
    const probe::Drawing d = drawn("sequenceDiagram\n  A->>B: hi\n");
    CHECK(d.scene.meta_title.empty());
    CHECK_EQ(d.scene.meta_label, std::string("Sequence diagram"));
    CHECK_EQ(d.scene.meta_role_description, std::string("Sequence diagram"));
}

TEST_CASE("the title statement wins over the front matter, and accTitle over both") {
    const std::string body = "sequenceDiagram\n  title: Body title\n  A->>B: hi\n";
    const probe::Drawing d = drawn("---\ntitle: Front\n---\n" + body);
    CHECK(d.shows("Body title"));
    CHECK(!d.shows("Front"));
    CHECK_EQ(d.scene.meta_title, std::string("Body title"));
    const probe::Drawing named = drawn(body + "  accTitle: Spoken\n");
    CHECK(named.shows("Body title"));
    CHECK_EQ(named.scene.meta_title, std::string("Spoken"));
}

TEST_CASE("a title wraps and widens a picture too narrow for it") {
    const probe::Drawing plain = drawn("flowchart TD\n  A\n");
    const probe::Drawing d =
        drawn("---\ntitle: A title that is a good deal longer than the one small box below it is "
              "wide\n---\nflowchart TD\n  A\n");
    CHECK(d.words.size() >= 3u); // the title in at least two lines, and A
    CHECK(d.scene.width > plain.scene.width);
    CHECK_EQ(d.words_outside(), std::string());
    CHECK_EQ(d.overlapping_words(), std::string());
    // A is still in its box, and so is the region an editor would select.
    REQUIRE(d.word("A") != nullptr);
    REQUIRE(d.regions.size() == 1u);
    const cplot::RectF& a = d.word("A")->box;
    const cplot::RectF& region = d.regions[0].bounds;
    CHECK(region.x < a.x && a.x + a.w < region.x + region.w);
    CHECK(region.y < a.y && a.y + a.h < region.y + region.h);
}

TEST_CASE("the parts of a picture name the line of their statement") {
    const auto lines = [](std::string_view source) {
        std::string out;
        for (const cdiagram::DrawnRegion& region : drawn(source).regions)
            out += (out.empty() ? "" : " ") + region.key + "=" + std::to_string(region.line);
        return out;
    };
    const struct {
        const char* source;
        const char* lines;
    } cases[] = {
        {"flowchart TD\n  subgraph s\n    A --> B & C\n  end\n  B --> D\n",
         "s=2 #0=3 #1=3 #2=5 A=0 B=0 C=0 D=0"},
        {"stateDiagram-v2\n  A --> B\n  note left of A : x\n  B --> A\n", "#0=2 #1=4 #0=3 A=0 B=0"},
        {"classDiagram\n  A <|-- B\n  note \"n\"\n  B --> C\n", "#0=2 #1=4 A=0 B=0 C=0 note0=3"},
        {"erDiagram\n  A {\n    int x\n  }\n  A ||--o{ B : has\n", "#0=5 A=0 B=0"},
        {"C4Context\n  System_Boundary(s, \"S\") {\n    System(a, \"A\")\n  }\n"
         "  Person(p, \"P\")\n  Rel(p, a, \"asks\")\n",
         "s=2 #0=6 a=3 p=5"},
        // Front matter counts.
        {"---\ntitle: T\n---\nblock-beta\n  a b\n  c\n  a --> c\n", "#0=7 a=5 b=5 c=6"},
        {"architecture-beta\n  group g(cloud)[G]\n  service a(server)[A] in g\n"
         "  service b(disk)[B] in g\n  a:R -- L:b\n",
         "g=2 #0=5 a=3 b=4"},
        {"requirementDiagram\nrequirement a {\nid: 1\n}\nelement b {\ntype: x\n}\nb - satisfies -> a\n",
         "#0=8 a=0 b=0"},
        {"sequenceDiagram\n  A->>B: hi\n  Note over A: n\n  B->>A: ho\n", "A=0 B=0 #0=2 #0=3 #1=4"},
        // A call and its answer are on one line.
        {"zenuml\n  A->B: hello\n  x = B->C.get()\n", "A=0 B=0 C=0 #0=2 #1=3 #2=3"},
        {"mindmap\n  root\n    ::icon(x)\n    leaf\n", "#0=2 #1=4"},
        {"gitGraph\n  commit\n  branch dev\n  commit\n  checkout main\n  merge dev\n  commit\n",
         "#0=2 #1=4 #2=6 #3=7"},
        {"gantt\n  dateFormat YYYY-MM-DD\n  section S\n  a : 2026-01-01, 1d\n  b : 1d\n", "#0=4 #1=5"},
        {"journey\n  title T\n  section S\n    a: 3: Me\n    b: 4: Me\n", "#0=4 #1=5"},
        {"timeline\n  title T\n  1800 : a : b\n       : c\n", "#0=3 #1=3 #2=4"},
        {"kanban\n  todo[To do]\n    a[A]\n  done[Done]\n    b[B]\n", "todo[To do]=2 #0=3 done[Done]=4 #1=5"},
        {"packet\n  0-7: \"a\"\n  %% spare\n  8-15: \"b\"\n", "#0=2 #1=4"},
        {"pie\n  \"a\": 1\n  \"none\": 0\n  \"b\": 2\n", "#0=2 #2=4"},
        {"quadrantChart\n  x-axis l --> r\n  a: [0.2, 0.3]\n  b: [0.7, 0.6]\n", "#0=3 #1=4"},
        {"radar-beta\n  axis a, b, c\n  curve x{1, 2, 3}\n  curve y{3, 2, 1}\n", "#0=3 #1=4"},
        {"sankey-beta\nA,B,5\nA,C,0\nA,D,2\n", "#0=2 #2=4"},
        {"treemap-beta\n\"Root\"\n  \"a\": 5\n  \"b\": 3\n", "#0=2 #1=3 #2=4"},
        {"xychart-beta\n  x-axis [a]\n  bar [1]\n  bar [2]\n", "#0=3 #1=4"},
        {"heatmap-beta\n  columns [a]\n  row r [1]\n  separator\n  row s [2]\n", "#0=3 #1=5"},
    };
    for (const auto& c : cases) CHECK_EQ(lines(c.source), std::string(c.lines));
}

TEST_CASE("an element may be called title or accTitle") {
    const probe::Drawing d = drawn("flowchart TD\n  title --> accTitle\n  accTitle[Box]\n");
    CHECK(d.shows("title"));
    CHECK(d.shows("Box"));
    CHECK(d.scene.meta_title.empty());
}

TEST_CASE("an issue number before a semicolon stays in the title and in a message") {
    const probe::Drawing d =
        drawn("sequenceDiagram\n  title Plan #1; next\n  A->>B: fixes #2; done\n");
    CHECK_EQ(d.report(), "");
    CHECK_EQ(std::string(d.scene.meta_title), "Plan #1; next");
    CHECK(d.shows("Plan #1; next"));
    CHECK(d.shows("fixes #2; done"));
}

TEST_CASE("statements end where the type's grammar ends them") {
    CHECK_EQ(statements("flowchart TD; A-->B; B-->C", DiagramType::Flowchart),
             std::string("1:flowchart TD|1:A-->B|1:B-->C"));
    // Not inside quotes, brackets, edge labels or an entity.
    CHECK_EQ(statements("graph TD\nA[\"x; y\"] --> B(p; q)\nA -->|a; b| B\nC[#59;]\n",
                        DiagramType::Flowchart),
             std::string("1:graph TD|2:A[\"x; y\"] --> B(p; q)|3:A -->|a; b| B|4:C[#59;]"));
    // Nor behind a number that only looks like one: Mermaid keeps that `;` out
    // of its grammars before it knows whether there is such a character.
    CHECK_EQ(statements("sequenceDiagram\nA->>B: fixes #1; now\nA->>B: &#1; x; B->>A: y\n",
                        DiagramType::Sequence),
             std::string("1:sequenceDiagram|2:A->>B: fixes #1; now|3:A->>B: &#1; x|3:B->>A: y"));
    // A quoted label over several lines is one statement on its first line.
    CHECK_EQ(statements("graph TD\nA[\"one\n   two\"] --> B\nC\n", DiagramType::Flowchart),
             std::string("1:graph TD|2:A[\"one\ntwo\"] --> B|4:C"));
    // A grammar without the separator keeps it.
    CHECK_EQ(statements("mindmap\n  a; b\n", DiagramType::Mindmap),
             std::string("1:mindmap|2:a; b"));
    // An unclosed quote does not swallow the rest of the diagram.
    CHECK_EQ(statements("graph TD\nA[\"open]\nB --> C\n", DiagramType::Flowchart),
             std::string("1:graph TD|2:A[\"open]|3:B --> C"));
}

TEST_CASE("line ends, a byte order mark and a comment behind a statement") {
    CHECK_EQ(statements("\xEF\xBB\xBFpie\r\n\"A\" : 1\r\n\r\n\"B\" : 2\r\n", DiagramType::Pie),
             std::string("1:pie|2:\"A\" : 1|4:\"B\" : 2"));
    CHECK_EQ(statements("graph TD\nA --> B %% why\nC[50 %% off]\n", DiagramType::Flowchart),
             std::string("1:graph TD|2:A --> B|3:C[50 %% off]"));
}

TEST_CASE("a statement no rule knows is reported with its line and a suggestion") {
    const cdiagram::RenderOptions quiet;
    cworks::Diagnostics diagnostics;
    cdiagram::RenderOptions options;
    options.diagnostics = &diagnostics;
    const Document document("timeline\nalpha 1\nbeto 2\n", DiagramType::Timeline, quiet);
    cdiagram::detail::for_each_statement(
        document, options, {"alpha", "beta"},
        [](const SourceLine& line) { return line.text.rfind("alpha", 0) == 0; });
    REQUIRE(diagnostics.size() == 1u);
    CHECK(diagnostics[0].message.find("line 3") != std::string::npos);
    CHECK(diagnostics[0].message.find("beto 2") != std::string::npos);
    CHECK(diagnostics[0].message.find("'beta'") != std::string::npos);
}

TEST_CASE("a directive configures a diagram as front matter does") {
    const std::string body = "\nsankey-beta\n  A,B,5\n";
    const probe::Drawing matter =
        drawn("---\nconfig:\n  sankey:\n    showValues: false\n---" + body);
    CHECK(matter.shows("A"));
    for (const char* directive :
         {"%%{init: {\"sankey\": {\"showValues\": false}}}%%",
          "%%{init: {'sankey': {'showValues': false}}}%%",
          "%%{init:{\"sankey\":{\"showValues\":false}}}%%",
          "%%{\n  init: {\n    \"sankey\": {\n      \"showValues\": false\n    }\n  }\n}%%"}) {
        const probe::Drawing d = drawn(directive + body);
        CHECK(d.shows("A"));
        CHECK_EQ(d.report(), std::string());
    }
}

TEST_CASE("configuration without an effect is reported, except what is about the browser") {
    const probe::Drawing d =
        drawn("---\nconfig:\n  look: handDrawn\n  securityLevel: loose\n  sankey:\n"
              "    showValue: false\n    useMaxWidth: true\n    width: 700\n---\n"
              "sankey-beta\n  A,B,5\n");
    CHECK(d.reports("'look'"));
    CHECK(d.reports("'sankey.showValue'"));
    CHECK(!d.reports("securityLevel"));
    CHECK(!d.reports("useMaxWidth"));
    CHECK(!d.reports("width'"));
    CHECK_EQ(d.diagnostics.size(), 2u);
}

TEST_CASE("bytes that are no text are replaced and reported") {
    const probe::Drawing d = drawn(std::string("flowchart TD\n  A[a\x01z] --> B[\xFF]\n"));
    CHECK(d.shows("a\xEF\xBF\xBDz"));
    CHECK(d.reports("line 2"));
    CHECK(d.reports("2 characters that are not text"));
}

TEST_CASE("the header ends at white space, a semicolon or a colon") {
    CHECK(cdiagram::detect_type("graph TD;A-->B;") == DiagramType::Flowchart);
    CHECK(cdiagram::detect_type("graph;") == DiagramType::Flowchart);
    CHECK(cdiagram::detect_type("gitGraph:\n commit") == DiagramType::Git);
    CHECK(cdiagram::detect_type("gitGraph TB:\n commit") == DiagramType::Git);
    CHECK(cdiagram::detect_type("flowchart-elk TD\n A") == DiagramType::Flowchart);
    CHECK(cdiagram::detect_type("%%{init: {}}%% pie\n \"A\": 1") == DiagramType::Pie);
}

TEST_CASE("a line of a note is no title, whatever it begins with") {
    const auto title = [](const std::string& source) {
        return Document(source, DiagramType::State, cdiagram::RenderOptions{}).title();
    };
    CHECK_EQ(title("stateDiagram-v2\n  A --> B\n  title The door\n"), std::string("The door"));
    CHECK_EQ(title("stateDiagram-v2\n  A --> B\n  note right of A\n    title page\n  end note\n"),
             std::string());
    // Behind the note, and where no note is closed, it is one again.
    CHECK_EQ(title("stateDiagram-v2\n  note right of A\n    title page\n    x End Note;\n  title Real\n"),
             std::string("Real"));
    CHECK_EQ(title("stateDiagram-v2\n  note right of A : one line\n  title Real\n  A --> B\n"),
             std::string("Real"));
    CHECK_EQ(title("stateDiagram-v2\n  note right of A\n  title Real\n  A --> B\n"), std::string("Real"));
}

TEST_CASE("a text may still hold brackets and end on a later line") {
    const Document document("flowchart TD\nA[one (two)\nthree] --> B\nC[open\nD[\"x ] y\"] --> E\n",
                            DiagramType::Flowchart, {});
    REQUIRE(document.statements().size() == 4u);
    CHECK_EQ(document.statements()[1].text, std::string("A[one (two)\nthree] --> B"));
    CHECK_EQ(document.statements()[2].text, std::string("C[open"));
    CHECK_EQ(document.statements()[3].text, std::string("D[\"x ] y\"] --> E"));
}
