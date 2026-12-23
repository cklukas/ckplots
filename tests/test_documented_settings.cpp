// ckplots cdiagram — the settings that docs/mermaid-support.md names
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A setting that a page of the documentation promises must be read, not
// reported as unknown; and one it does not name must not pass in silence.

#include <cworks/microtest.hpp>

#include <string>
#include <vector>

#include "scene_probe.hpp"

namespace {

struct Documented {
    const char* section; ///< the key under `config`
    const char* body;
    std::vector<std::string> settings;
};

std::string with(const Documented& type, const std::string& setting) {
    return "---\nconfig:\n  " + std::string(type.section) + ":\n    " + setting + "\n---\n" +
           type.body;
}

const std::vector<Documented>& documented() {
    static const std::vector<Documented> all{
        {"sequence", "sequenceDiagram\n  participant C\n  A->>B: hello\n",
         {"actorMargin: 60", "height: 50", "hideUnusedParticipants: true", "messageAlign: left",
          "mirrorActors: true", "noteAlign: left", "showSequenceNumbers: true", "width: 120",
          "wrap: true"}},
        {"state", "stateDiagram-v2\n  a --> b\n", {"nodeSpacing: 60", "rankSpacing: 80"}},
        {"pie", "pie\n  \"a\" : 1\n  \"b\" : 2\n",
         {"donutHole: 0.4", "legendPosition: bottom", "legendPosition: top",
          "legendPosition: left", "legendPosition: right"}},
        {"sankey", "sankey-beta\na,b,2\nb,c,1\n",
         {"height: 300", "linkColor: gradient", "linkColor: source", "linkColor: target",
          "linkColor: '#aabbcc'", "nodeAlignment: left", "nodeColors: {a: '#ff0000'}",
          "prefix: $", "showValues: false", "suffix: t", "width: 500"}},
        {"treemap", "treemap-beta\n\"A\"\n  \"B\": 1200\n  \"C\": 900\n",
         {"borderWidth: 2", "diagramPadding: 20", "height: 300", "labelFontSize: 18",
          "nodeHeight: 40", "nodeWidth: 100", "padding: 10", "showValues: false",
          "valueFontSize: 12", "valueFormat: '$0,0'", "valueFormat: ','", "valueFormat: '.2f'",
          "valueFormat: '%'", "width: 500"}},
        {"packet", "packet\n0-7: \"A\"\n8-31: \"B\"\n",
         {"bitOrder: descending", "bitOrder: ascending", "bitWidth: 20", "bitsPerRow: 16",
          "rowHeight: 40", "showBits: false"}},
        {"timeline", "timeline\n  1900 : a\n  1950 : b\n", {"disableMulticolor: true"}},
        {"kanban", "kanban\n  a[A]\n    b[B]@{ ticket: T-1 }\n",
         {"sectionWidth: 240", "ticketBaseUrl: 'https://example.org/#TICKET#'"}},
        {"mindmap", "mindmap\n  a\n    b\n      c\n",
         {"colorBy: depth", "colorBy: branch", "maxNodeWidth: 120"}},
        {"gitGraph", "gitGraph\n  commit\n  branch b\n  commit id: \"x\"\n",
         {"mainBranchName: trunk", "mainBranchOrder: 2", "parallelCommits: true",
          "rotateCommitLabel: false", "showBranches: false", "showCommitLabel: false"}},
    };
    return all;
}

} // namespace

TEST_CASE("every documented setting is read") {
    for (const Documented& type : documented())
        for (const std::string& setting : type.settings) {
            const probe::Drawing picture = probe::drawn(with(type, setting));
            CHECK_EQ(picture.report(), "");
        }
}

TEST_CASE("a setting nobody knows is reported for every one of those types") {
    for (const Documented& type : documented())
        CHECK(probe::drawn(with(type, "noSuchSetting: 1")).reports("noSuchSetting"));
}
