// ckplots cdiagram — V1-03 diagnostics: every parser reports, never drops in silence
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The design rules forbids silently coercing or dropping input. Before
// this, only flowchart and sequence routed unrecognized lines through the
// diagnostics channel; the other 21 parsers silently skipped — or worse,
// fabricated bogus nodes/edges from directives and typos (e.g. classDiagram
// turning `classDef red fill:#f00` into a class box). Each case here feeds a
// valid header plus one unrecognized / recognized-but-unrendered / misparse-
// prone line and asserts a diagnostic naming it. The companion guarantee —
// that VALID syntax stays diagnostic-free — is enforced for every diagram
// type by test_catalogue.cpp ("check(example).empty()").
#include <string>
#include <vector>

#include <cworks/microtest.hpp>

#include "cdiagram/render.hpp"
#include "scene_probe.hpp"

namespace {

struct Case {
    const char* name;    ///< diagram type
    const char* source;  ///< a diagram with one offending line
    const char* needle;  ///< text the diagnostic must name
};

const std::vector<Case>& cases() {
    static const std::vector<Case> all = {
        {"architecture",
         "architecture-beta\nservice db(database)[DB]\ngrop api\n", "grop"},
        {"block",
         "block-beta\n  columns 2\n  A[\"S\"]\n  A - B\n", "- B"},
        {"c4",
         "C4Context\nPerson(user, \"User\")\nPrson(bad, \"Typo\")\n", "Prson"},
        {"class",
         "classDiagram\n  Animal <|-- Dog\n  clas Duck\n", "clas Duck"},
        {"er",
         "erDiagram\n  CUSTOMER ||--o{ ORDER : places\n  @@@\n", "@@@"},
        {"gantt",
         "gantt\n  title X\n  section S\n  bogusline\n", "bogusline"},
        {"gitgraph",
         "gitGraph\n  commit\n  comit\n", "comit"},
        {"journey",
         "journey\n  title My day\n  Wake: 5: Me\n  Walk home\n", "Walk"},
        {"kanban",
         "kanban\n  col[To Do]\n  t1[Task]@{ assigned: bob }\n", "@{"},
        {"mindmap",
         "mindmap\n  root\n    ::icon(fa fa-book)\n", "::icon"},
        {"packet",
         "packet-beta\n  0-7: A\n  7-0: B\n", "7-0"},
        {"pie",
         "pie title Pets\n  \"A\" : 1\n  foobar\n", "foobar"},
        {"quadrant",
         "quadrantChart\n  title X\n  style p fill:#f00 [0.5, 0.5]\n", "style"},
        {"radar",
         "radar-beta\n  title X\n  axis a, b, c\n  titled Q1\n", "titled"},
        {"requirement",
         "requirementDiagram\nrequirement test_req {\nid: 1\ntext: t\n}\nzzz garble\n", "zzz"},
        {"sankey",
         "sankey-beta\nA,B,5\nbad,row\n", "bad"},
        {"state",
         "stateDiagram-v2\n  [*] --> A\n  scale 350 width\n", "scale"},
        {"timeline",
         "timeline\n  title X\n  section S\n  classDef bad fill:#f00\n", "classDef"},
        {"treemap",
         "treemap-beta\n\"Root\"\n  \"Child\": 5\n  Bare: 3\n", "Bare"},
        {"treemap undefined class",
         "treemap-beta\n\"Root\"\n  \"Child\":::big: 5\n", "big"},
        {"xychart",
         "xychart-beta\n  title X\n  x-axis [a, b]\n  bar [1, 2]\n  lines [3, 4]\n", "lines"},
        {"zenuml",
         "zenuml\n  A->B\n  @@@nonsense@@@\n", "@@@"},
        // S0 correctness sweep: constructs that previously misparsed or
        // vanished in silence now surface as diagnostics.
        {"flowchart trailing tail",
         "flowchart TD\n  A --> B C\n", "C"},
        {"flowchart @{} icon metadata",
         "flowchart TD\n  A@{ icon: \"aws:s3\" }\n", "icon"},
        {"sequence participant lifecycle",
         "sequenceDiagram\n  A->>B: hi\n  destroy B\n", "destroy"},
        {"gitgraph unknown commit type",
         "gitGraph\n  commit type: WEIRD\n", "WEIRD"},
        {"gitgraph cherry-pick unknown id",
         "gitGraph\n  commit id: \"a\"\n  cherry-pick id: \"nope\"\n", "nope"},
        {"kanban unknown setting",
         "kanban\n  col[To Do]\n    t1[Task]@{ colour: red }\n", "colour"},
        {"mindmap inline :::",
         "mindmap\n  root\n    task:::urgent\n", ":::urgent"},
        {"quadrant point style tail",
         "quadrantChart\n  A: [0.2, 0.4] glow: 5\n", "glow"},
        {"architecture icon",
         "architecture-beta\n  service db(logos:postgresql)[DB]\n", "logos:postgresql"},
    };
    return all;
}

bool any_message_contains(const cworks::Diagnostics& d, const std::string& needle) {
    for (const cworks::Diagnostic& diag : d)
        if (diag.message.find(needle) != std::string::npos) return true;
    return false;
}

} // namespace

TEST_CASE("every parser reports its offending line rather than dropping it") {
    for (const Case& c : cases()) {
        const cworks::Diagnostics d = cdiagram::check(c.source);
        if (d.empty()) {
            microtest::report_failure(__FILE__, __LINE__,
                                      std::string(c.name) + ": expected a diagnostic",
                                      "got none");
            continue;
        }
        if (!any_message_contains(d, c.needle)) {
            std::string got;
            for (const cworks::Diagnostic& x : d) got += "\n  " + x.message;
            microtest::report_failure(__FILE__, __LINE__,
                                      std::string(c.name) + ": a diagnostic names '" +
                                          c.needle + "'",
                                      "got:" + got);
        } else {
            CHECK(true);
        }
    }
}

TEST_CASE("the examples of the catalogue are what Mermaid accepts") {
    for (const auto& entry : cdiagram::catalogue()) {
        for (const auto& source : {entry.example, entry.minimal}) {
            const cworks::Diagnostics found = cdiagram::check(source);
            CHECK_EQ(entry.name + ": " + (found.empty() ? "" : found.front().message), entry.name + ": ");
        }
    }
}

TEST_CASE("a statement for the whole diagram that is written twice is reported") {
    const struct {
        const char* source;
        const char* says; // the second one's line and the word
    } cases[] = {
        {"pie\ntitle One\ntitle Two\n\"a\": 1\n", "(line 3): 'title' stands in line 2 already"},
        {"pie title One\ntitle Two\n\"a\": 1\n", "(line 2): 'title' stands in line 1 already"},
        {"pie\naccTitle: x\naccTitle: y\n\"a\": 1\n", "(line 3): 'accTitle'"},
        {"pie\naccDescr: x\naccDescr {\ny\n}\n\"a\": 1\n", "(line 3): 'accDescr'"},
        {"xychart\nx-axis [a, b]\nx-axis [c, d]\nline [1, 2]\n", "(line 3): 'x-axis'"},
        {"xychart\ny-axis 0 --> 3\ny-axis 0 --> 9\nline [1, 2]\n", "(line 3): 'y-axis'"},
        {"heatmap-beta\nsubtitle A\nsubtitle B\ncolumns [a]\nrow r [1]\n", "(line 3): 'subtitle'"},
        {"quadrantChart\nx-axis a --> b\nx-axis c --> d\n", "(line 3): 'x-axis'"},
        {"quadrantChart\nquadrant-1 A\nquadrant-2 B\nquadrant-1 C\n", "(line 4): 'quadrant-1'"},
        {"radar-beta\naxis a, b, c\ncurve x{1, 2, 3}\nmax 5\nmax 6\n", "(line 5): 'max'"},
        {"requirementDiagram\ndirection LR\ndirection TB\nrequirement a { id: 1 }\n", "(line 3): 'direction'"},
        {"sequenceDiagram\nparticipant A as Ann\nparticipant A as Amy\nA->>A: hi\n",
         "(line 3): participant 'A' is called 'Ann' in line 2; this name counts"}};
    for (const auto& c : cases) {
        const probe::Drawing picture = probe::drawn(c.source);
        CHECK(picture.reports(c.says));
        CHECK_EQ(picture.diagnostics.size(), 1u);
    }
    // Different ones side by side, and a name repeated as it was, are nothing to report.
    for (const char* source :
         {"quadrantChart\nx-axis a --> b\ny-axis c --> d\nquadrant-1 A\nquadrant-2 B\n",
          "sequenceDiagram\nparticipant A as Ann\nparticipant A\nactor B\nA->>B: hi\n"})
        CHECK(probe::drawn(source).diagnostics.empty());
}

TEST_CASE("what Mermaid refuses is drawn, and reported with its line") {
    const struct {
        const char* source;
        const char* says;
        const char* shows;
    } cases[] = {
        {"packet\n0-7: \"a\"\n10-15: \"b\"\n",
         "(line 3): '10-15: \"b\"' begins at bit 10, not at bit 8, behind the field above", "b"},
        {"packet\n8-15: \"a\"\n", "(line 2): '8-15: \"a\"' begins at bit 8, not at bit 0", "a"},
        {"packet\n0-7: \"a\"\n9-8: \"b\"\n", "(line 3): '9-8' names no bits", "a"},
        {"kanban\n    a[Todo]\n        b[x]\n  c[Left]\n",
         "(line 4): 'Left' stands left of the first column", "Left"},
        {"pie\n\"a\": 1\n\"b\": 1\n\"a\": 2\n", "(line 4): the label 'a' is used twice", "50%"}};
    for (const auto& c : cases) {
        const probe::Drawing picture = probe::drawn(c.source);
        CHECK(picture.reports(c.says));
        CHECK(picture.shows(c.shows));
        CHECK_EQ(picture.diagnostics.size(), 1u);
    }
    CHECK(probe::drawn("packet\n0-7: \"a\"\n+8: \"b\"\n16-31: \"c\"\n").diagnostics.empty());
}
