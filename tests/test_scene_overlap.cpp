// ckplots tests — nothing covers anything in the drawings of the graph types
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <string>
#include <vector>

#include <cworks/microtest.hpp>

#include "scene_overlap.hpp"

using cdiagram::DrawnRegion;
using cdiagram_test::overlap_problems;
using cplot::RectF;
using cplot::Scene;

namespace {

/// Does the checker report `what` for these items?
bool reports(const Scene& scene, const std::vector<DrawnRegion>& regions, std::string_view what) {
    const std::vector<std::string> problems = overlap_problems(scene, regions);
    return std::any_of(problems.begin(), problems.end(), [&](const std::string& p) {
        return p.find(what) != std::string::npos;
    });
}

Scene canvas(std::vector<cplot::SceneItem> items) {
    Scene scene;
    scene.width = 200.0;
    scene.height = 200.0;
    for (cplot::SceneItem& item : items) scene.root.children.push_back(std::move(item));
    return scene;
}

cplot::TextItem text_at(double x, double y) {
    cplot::TextItem text;
    text.text = "a label";
    text.pos = {x, y};
    text.halign = cplot::HAlign::Center;
    text.valign = cplot::VAlign::Middle;
    text.font.size = 12.0;
    return text;
}

cplot::PolylineItem stroke(std::vector<cplot::Point> points) {
    cplot::PolylineItem line;
    line.points = std::move(points);
    line.style.stroke = cplot::colors::black;
    return line;
}

cplot::PolygonItem head_at(double x, double y) {
    cplot::PolygonItem head;
    head.points = {{x - 4, y - 8}, {x + 4, y - 8}, {x, y}};
    head.style.fill = cplot::colors::black;
    return head;
}

} // namespace

TEST_CASE("the overlap checker finds what it is for") {
    const DrawnRegion a{"a", 0, RectF{20, 20, 60, 30}, {}};
    const DrawnRegion b{"b", 0, RectF{60, 40, 60, 30}, {}};
    const DrawnRegion far{"far", 0, RectF{120, 150, 60, 30}, {}};
    CHECK(overlap_problems(canvas({}), {a, far}).empty());
    CHECK(reports(canvas({}), {a, b}, "node 'a' [20 20 60x30] lies on node 'b'"));
    CHECK(reports(canvas({}), {DrawnRegion{"x", 0, RectF{180, 20, 60, 30}, {}}}, "sticks out"));

    CHECK(overlap_problems(canvas({text_at(50, 35)}), {a}).empty());
    CHECK(reports(canvas({text_at(80, 35)}), {a}, "lies on the edge of node 'a'"));
    CHECK(reports(canvas({text_at(100, 100), text_at(110, 104)}), {}, "lies on text"));
    CHECK(reports(canvas({text_at(5, 100)}), {}, "sticks out"));
    CHECK(reports(canvas({text_at(100, 100), head_at(100, 104)}), {}, "arrowhead"));
    CHECK(reports(canvas({head_at(50, 39)}), {a}, "hidden under node 'a'"));
    CHECK(overlap_problems(canvas({stroke({{50, 0}, {50, 13}}), head_at(50, 20)}), {a}).empty());

    // A line under a text, one that stops beside it, one under a backdrop.
    const cplot::PolylineItem through = stroke({{100, 60}, {100, 140}});
    CHECK(reports(canvas({through, text_at(100, 100)}), {}, "a line runs through text"));
    CHECK(overlap_problems(canvas({stroke({{100, 60}, {100, 90}}), stroke({{100, 110}, {100, 140}}),
                                   text_at(100, 100)}),
                           {})
              .empty());
    cplot::RectItem backdrop;
    backdrop.rect = {70, 88, 60, 24};
    backdrop.style.fill = cplot::colors::white;
    CHECK(overlap_problems(canvas({through, backdrop, text_at(100, 100)}), {}).empty());
    CHECK(reports(canvas({backdrop, through, text_at(100, 100)}), {}, "a line runs through text"));

    DrawnRegion path{"#0", 1, RectF{40, 40, 20, 120}, {}};
    path.path = {{50, 5}, {50, 160}};
    CHECK(reports(canvas({}), {a, path}, "connection #0 runs through node 'a'"));
    path.path = {{50, 50}, {50, 160}};
    CHECK(overlap_problems(canvas({stroke({{50, 50}, {50, 160}})}), {a, path}).empty());

    const DrawnRegion frame{"f", 2, RectF{10, 10, 100, 100}, {}};
    CHECK(overlap_problems(canvas({}), {frame, a}).empty());
    CHECK(reports(canvas({}), {frame, DrawnRegion{"c", 0, RectF{90, 40, 60, 30}, {}}}, "crosses frame"));
    CHECK(reports(canvas({}), {frame, DrawnRegion{"g", 2, RectF{90, 40, 60, 100}, {}}}, "crosses frame"));
}

TEST_CASE("the overlap checker follows every line from end to end") {
    const auto line = [](std::vector<cplot::Point> points) {
        DrawnRegion path{"#0", 1, RectF{0, 0, 200, 200}, {}};
        path.path = std::move(points);
        return std::vector<DrawnRegion>{path};
    };
    const std::vector<DrawnRegion> down = line({{50, 10}, {50, 160}});
    // In one piece up to its head, or interrupted for a text with enough of it on both sides.
    CHECK(overlap_problems(canvas({stroke({{50, 10}, {50, 153}}), head_at(50, 160)}), down).empty());
    CHECK(overlap_problems(canvas({stroke({{50, 10}, {50, 90}}), stroke({{50, 110}, {50, 153}}), head_at(50, 160)}),
                           down)
              .empty());
    // The line stops at the text, and only its head is left beyond it.
    const Scene cut = canvas({stroke({{50, 10}, {50, 110}}), head_at(50, 160)});
    CHECK(reports(cut, down, "connection #0 ends with 50 px that are not drawn"));
    CHECK(reports(cut, down, "arrowhead [46 152 8x8] stands at no line"));
    const Scene stump = canvas({stroke({{50, 10}, {50, 130}}), stroke({{50, 146}, {50, 153}}), head_at(50, 160)});
    CHECK(reports(stump, down, "connection #0 shows only 7.0 px of line at its end"));
    CHECK(reports(stump, down, "stands at no line"));
    CHECK(reports(canvas({stroke({{50, 10}, {50, 16}}), stroke({{50, 40}, {50, 160}})}), down,
                  "shows only 6.0 px of line at its start"));
    CHECK(reports(canvas({}), down, "connection #0 is not drawn"));
    // It goes under the text at one place and comes out at another.
    const std::vector<DrawnRegion> shifted = line({{50, 10}, {50, 90}, {90, 110}, {90, 160}});
    CHECK(reports(canvas({stroke({{50, 10}, {50, 90}}), stroke({{90, 110}, {90, 160}})}), shifted,
                  "goes on out of line behind a text, 63 and 63 degrees off"));
    CHECK(overlap_problems(canvas({stroke({{50, 10}, {50, 90}, {90, 110}, {90, 160}})}), shifted).empty());
    // A head beside its line, and one that points elsewhere.
    CHECK(reports(canvas({stroke({{60, 10}, {60, 153}}), head_at(50, 160)}), {}, "stands at no line"));
    CHECK(reports(canvas({stroke({{10, 156}, {48, 156}}), head_at(50, 160)}), {}, "stands at no line"));
}

TEST_CASE("the overlap checker finds lines that look like one") {
    const auto pair = [](std::vector<cplot::Point> a, std::vector<cplot::Point> b) {
        DrawnRegion one{"#0", 1, RectF{0, 0, 200, 200}, {}}, two{"#1", 1, RectF{0, 0, 200, 200}, {}};
        one.path = a;
        two.path = b;
        return overlap_problems(canvas({stroke(std::move(a)), stroke(std::move(b))}), {one, two});
    };
    const auto merge = [](const std::vector<std::string>& problems) {
        return problems.size() == 1 && problems[0].find("connections #0 and #1 run on top of each other") == 0;
    };
    CHECK(merge(pair({{10, 50}, {190, 50}}, {{10, 53}, {190, 53}})));
    // In opposite directions, or a little aslant.
    CHECK(merge(pair({{10, 50}, {190, 50}}, {{190, 53}, {10, 53}})));
    CHECK(merge(pair({{10, 50}, {190, 50}}, {{10, 50}, {190, 62}})));
    // On tracks of their own, only for a moment, or crossing.
    CHECK(pair({{10, 50}, {190, 50}}, {{10, 57}, {190, 57}}).empty());
    CHECK(pair({{10, 50}, {100, 50}}, {{85, 53}, {190, 53}}).empty());
    CHECK(pair({{10, 50}, {190, 50}}, {{100, 10}, {110, 90}}).empty());
    // They meet at a dot, and nowhere else; for longer when they go the same way.
    const auto at_dot = [](double x, bool same_way) {
        DrawnRegion one{"#0", 1, RectF{0, 0, 200, 200}, {}}, two{"#1", 1, RectF{0, 0, 200, 200}, {}};
        one.path = {{10, 50}, {190, 50}};
        two.path = {{x, 10}, {x, 53}, {190, 53}};
        if (!same_way) std::reverse(two.path.begin(), two.path.end());
        return overlap_problems(canvas({stroke(one.path), stroke(two.path)}),
                                {one, two, DrawnRegion{"dot", 0, RectF{188, 47, 8, 8}, {}}});
    };
    CHECK(at_dot(150, false).empty());
    CHECK(merge(at_dot(100, false)));
    CHECK(at_dot(100, true).empty());
    CHECK(merge(at_dot(20, true)));
}

TEST_CASE("no label of a graph covers anything, in all four directions") {
    for (const char* dir : {"TD", "BT", "LR", "RL"}) {
        const std::string head = std::string("flowchart ") + dir + "\n";
        CHECK_NO_OVERLAPS(head +
                          "  Client -->|sends the request| Server\n"
                          "  Server -->|answers with a document| Client\n"
                          "  Server -->|looks the user up| Database[(Database)]\n"
                          "  Database -->|returns rows| Server\n");
        CHECK_NO_OVERLAPS(head +
                          "  A{Decision} -->|yes, please do| B[Accept]\n"
                          "  A -->|no, thank you| C[Reject]\n"
                          "  A -->|maybe later| D[Postpone]\n"
                          "  A -->|one label far longer than the node it leads to| E[X]\n");
        CHECK_NO_OVERLAPS(head +
                          "  A -->|first| B\n  A -->|second| B\n  A -->|third| B\n  B -->|back| A\n"
                          "  A -->|again and again| A\n  B -->|once more| B\n  B --> C\n");
        CHECK_NO_OVERLAPS(head +
                          "  subgraph outer [The outer group with a long title]\n"
                          "    A -->|inside| B\n"
                          "    subgraph inner [Inner group]\n      C -->|deeper| D\n    end\n"
                          "    B -->|into the inner one| C\n"
                          "  end\n"
                          "  X -->|to the group| outer\n  outer -->|and out| Y\n  X -->|past it| Y\n"
                          "  D -->|out of both| Z\n");
    }
}

TEST_CASE("no label covers anything in the other graph types") {
    CHECK_NO_OVERLAPS("classDiagram\n"
                      "  Animal <|-- Duck : is a kind of\n  Animal <|-- Fish\n  Animal --> Animal : parent of\n"
                      "  Duck *-- Beak : has one\n  Duck ..> Water : swims in\n  Fish ..> Water : lives in\n");
    CHECK_NO_OVERLAPS("erDiagram\n"
                      "  CUSTOMER ||--o{ ORDER : places\n  ORDER ||--|{ LINE_ITEM : contains\n"
                      "  CUSTOMER }|..|{ ADDRESS : \"is reached at\"\n  EMPLOYEE |o--o{ EMPLOYEE : manages\n"
                      "  CUSTOMER ||--o{ ADDRESS : \"pays from\"\n");
    CHECK_NO_OVERLAPS("stateDiagram-v2\n"
                      "  [*] --> Idle\n  Idle --> Running : start button pressed\n"
                      "  Running --> Idle : stopped by hand\n  Running --> Running : tick\n"
                      "  Running --> Failed : an error occurred\n  Failed --> Idle : reset\n  Idle --> [*]\n");
    CHECK_NO_OVERLAPS("requirementDiagram\n"
                      "  requirement speed {\n    id: 1\n    text: it is fast\n  }\n"
                      "  requirement size {\n    id: 2\n    text: it is small\n  }\n"
                      "  element engine {\n    type: simulation\n  }\n"
                      "  engine - satisfies -> speed\n  engine - verifies -> size\n  speed - derives -> size\n");
    CHECK_NO_OVERLAPS("C4Context\n"
                      "  Person(user, \"A user\", \"Somebody at a desk\")\n"
                      "  System(core, \"The core\", \"Does the work\")\n"
                      "  System_Ext(mail, \"Mail\", \"Sends messages\")\n"
                      "  Rel(user, core, \"Asks for something\", \"HTTPS\")\n"
                      "  Rel(core, mail, \"Sends a message with\", \"SMTP\")\n"
                      "  Rel(mail, user, \"Delivers it to\")\n");
    CHECK_NO_OVERLAPS("mindmap\n  root((The middle))\n    One\n      One and a half\n    Two [Squared]\n"
                      "    Three\n      ((Round))\n      (Rounded)\n");
}

TEST_CASE("a frame's title gives way to the lines that enter there") {
    // Both lines come from the left, where the title would stand.
    const std::string source = "flowchart TD\n"
                               "  A --> B\n  A --> C\n"
                               "  subgraph group [Title]\n    B\n    C\n    D[A wide node beside the others]\n  end\n";
    CHECK_NO_OVERLAPS(source);
    // Where the title fills its frame, the line stops at it instead.
    CHECK_NO_OVERLAPS("flowchart TD\n  A --> B\n  subgraph group [A title much wider than the node]\n    B\n  end\n");
}

TEST_CASE("nodes placed by hand take their edges and labels along") {
    const std::string source = "---\nplacement:\n  version: 1\n  objects:\n    A: {pin: {x: 40, y: 40}}\n"
                               "    C: {pin: {x: 420, y: 300}}\n---\n"
                               "flowchart TD\n  A -->|to the middle| B\n  B -->|onwards| C\n"
                               "  C -->|round and round| C\n  B -->|and back| A\n";
    std::vector<DrawnRegion> regions;
    cdiagram::RenderOptions options;
    options.regions = &regions;
    (void)cdiagram::render(source, options);
    const auto middle = [&](std::string_view key) {
        for (const DrawnRegion& r : regions)
            if (r.role == 0 && r.key == key)
                return cplot::Point{r.bounds.x + r.bounds.w / 2.0, r.bounds.y + r.bounds.h / 2.0};
        return cplot::Point{};
    };
    CHECK_APPROX_EPS(middle("C").x - middle("A").x, 380.0, 1e-9);
    CHECK_APPROX_EPS(middle("C").y - middle("A").y, 260.0, 1e-9);
    CHECK_NO_OVERLAPS(source);
}
