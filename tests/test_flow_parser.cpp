// ckplots cdiagram — what the flowchart parser understands
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The grammar, construct by construct: what a source says is compared with the
// model it is read into, not with a picture. Links are compared in a short
// notation of their own, see Read::drawn.

#include <string>
#include <vector>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"
#include "cworks/microtest.hpp"
#include "flow_model.hpp"

using namespace cdiagram;
using namespace cdiagram::detail;
using namespace cdiagram::detail::flow;

namespace {

struct Read {
    Model model{};
    cworks::Diagnostics said{};

    const Node* node(const std::string& id) const {
        for (const Node& n : model.nodes)
            if (n.id == id) return &n;
        return nullptr;
    }
    std::string text(const std::string& id) const { return node(id) ? node(id)->text : "<no node " + id + ">"; }
    Shape shape(const std::string& id) const {
        REQUIRE(node(id) != nullptr);
        return node(id)->shape;
    }
    std::string cluster(const std::string& id) const {
        REQUIRE(node(id) != nullptr);
        const int c = node(id)->cluster;
        return c < 0 ? "" : model.clusters[static_cast<std::size_t>(c)].id;
    }
    std::string ids() const {
        std::string all;
        for (const Node& n : model.nodes) all += (all.empty() ? "" : " ") + n.id;
        return all;
    }
    std::string end(DagEnd e) const {
        return e.is_cluster ? "[" + model.clusters[static_cast<std::size_t>(e.index)].id + "]"
                            : model.nodes[static_cast<std::size_t>(e.index)].id;
    }
    /// Every link: its ends, between them the markers around the stroke
    /// (`-` normal, `=` thick, `.` dotted, `~` invisible) once per rank, then
    /// the text in quotes.
    std::string drawn() const {
        std::string all;
        for (const Edge& e : model.edges) {
            const char stroke = e.stroke == Stroke::Normal   ? '-'
                                : e.stroke == Stroke::Thick  ? '='
                                : e.stroke == Stroke::Dotted ? '.'
                                                             : '~';
            const auto marker = [](Marker m, char arrow) {
                return m == Marker::Arrow    ? std::string(1, arrow)
                       : m == Marker::Circle ? std::string("o")
                       : m == Marker::Cross  ? std::string("x")
                                             : std::string();
            };
            if (!all.empty()) all += "; ";
            all += end(e.from) + " " + marker(e.start, '<') + std::string(static_cast<std::size_t>(e.length), stroke) +
                   marker(e.end, '>') + " " + end(e.to);
            const std::string& text = model.link_words[e.words].text;
            if (!text.empty()) all += " '" + text + "'";
        }
        return all;
    }
    /// The messages, one per line, without the type's name.
    std::string messages() const {
        std::string all;
        for (const cworks::Diagnostic& d : said) all += d.message + "\n";
        return all;
    }
    bool says(const std::string& needle) const { return messages().find(needle) != std::string::npos; }
};

Read read(const std::string& source) {
    Read out;
    RenderOptions options;
    options.diagnostics = &out.said;
    const Document document(source, DiagramType::Flowchart, options);
    out.model = parse(document, options);
    return out;
}

/// The links of one statement, which must be read without any message.
std::string links(const std::string& statement) {
    const Read r = read("flowchart TD\n" + statement + "\n");
    CHECK_EQ(r.messages(), std::string());
    return r.drawn();
}

} // namespace

TEST_CASE("flowchart grammar: the header names the direction") {
    CHECK(read("flowchart\nA").model.dir == FlowDir::Down);
    CHECK(read("graph TD\nA").model.dir == FlowDir::Down);
    CHECK(read("graph TB\nA").model.dir == FlowDir::Down);
    CHECK(read("flowchart BT\nA").model.dir == FlowDir::Up);
    CHECK(read("flowchart LR\nA").model.dir == FlowDir::Right);
    CHECK(read("flowchart RL\nA").model.dir == FlowDir::Left);
    CHECK(read("graph >\nA").model.dir == FlowDir::Right);
    CHECK(read("graph <\nA").model.dir == FlowDir::Left);
    CHECK(read("graph ^\nA").model.dir == FlowDir::Up);
    CHECK(read("graph v\nA").model.dir == FlowDir::Down);
    const Read odd = read("flowchart XY\nA --> B");
    CHECK(odd.says("flowchart (line 1): unknown direction 'XY'"));
    CHECK_EQ(odd.drawn(), std::string("A -> B"));
}

TEST_CASE("flowchart grammar: several statements on a line") {
    CHECK_EQ(read("graph TD; A-->B; A-->C;").drawn(), std::string("A -> B; A -> C"));
    CHECK_EQ(read("graph LR;A-->B\nB-->C;C-->D").drawn(), std::string("A -> B; B -> C; C -> D"));
    CHECK_EQ(read("graph TD; A[one; two]-->B").text("A"), std::string("one; two"));
    // Behind the direction even without the semicolon, but not silently.
    const Read r = read("flowchart LR A-->B");
    CHECK_EQ(r.drawn(), std::string("A -> B"));
    CHECK(r.model.dir == FlowDir::Right);
    CHECK_EQ(r.said.size(), std::size_t{1});
}

TEST_CASE("flowchart grammar: every kind of link") {
    CHECK_EQ(links("A-->B"), std::string("A -> B"));
    CHECK_EQ(links("A --- B"), std::string("A - B"));
    CHECK_EQ(links("A --o B"), std::string("A -o B"));
    CHECK_EQ(links("A --x B"), std::string("A -x B"));
    CHECK_EQ(links("A <--> B"), std::string("A <-> B"));
    CHECK_EQ(links("A o--o B"), std::string("A o-o B"));
    CHECK_EQ(links("A x--x B"), std::string("A x-x B"));
    CHECK_EQ(links("A -.-> B"), std::string("A .> B"));
    CHECK_EQ(links("A -.- B"), std::string("A . B"));
    CHECK_EQ(links("A <-.-> B"), std::string("A <.> B"));
    CHECK_EQ(links("A -.-x B"), std::string("A .x B"));
    CHECK_EQ(links("A ==> B"), std::string("A => B"));
    CHECK_EQ(links("A === B"), std::string("A = B"));
    CHECK_EQ(links("A <==> B"), std::string("A <=> B"));
    CHECK_EQ(links("A o==o B"), std::string("A o=o B"));
    CHECK_EQ(links("A ~~~ B"), std::string("A ~ B"));
}

TEST_CASE("flowchart grammar: a longer link spans more ranks") {
    CHECK_EQ(links("A ---> B"), std::string("A --> B"));
    CHECK_EQ(links("A ----> B"), std::string("A ---> B"));
    CHECK_EQ(links("A ---- B"), std::string("A -- B"));
    CHECK_EQ(links("A -..-> B"), std::string("A ..> B"));
    CHECK_EQ(links("A -...- B"), std::string("A ... B"));
    CHECK_EQ(links("A ===> B"), std::string("A ==> B"));
    CHECK_EQ(links("A ==== B"), std::string("A == B"));
    CHECK_EQ(links("A ~~~~ B"), std::string("A ~~ B"));
    // With the text in the middle, the right side says how long.
    CHECK_EQ(links("A -- far ---> B"), std::string("A --> B 'far'"));
    CHECK_EQ(links("A == far ===> B"), std::string("A ==> B 'far'"));
    CHECK_EQ(links("A -. far ..-> B"), std::string("A ..> B 'far'"));
    // Mermaid's limit: no more than ten ranks, however many dashes.
    CHECK_EQ(read("graph TD\nA " + std::string(400, '-') + "> B").model.edges.at(0).length, 10);
}

TEST_CASE("flowchart grammar: link texts in both notations") {
    CHECK_EQ(links("A -->|yes| B"), std::string("A -> B 'yes'"));
    CHECK_EQ(links("A-->| yes, sir |B"), std::string("A -> B 'yes, sir'"));
    CHECK_EQ(links("A -- yes --> B"), std::string("A -> B 'yes'"));
    CHECK_EQ(links("A--yes---B"), std::string("A - B 'yes'"));
    CHECK_EQ(links("A -- semi-automatic --> B"), std::string("A -> B 'semi-automatic'"));
    CHECK_EQ(links("A == very much ==> B"), std::string("A => B 'very much'"));
    CHECK_EQ(links("A -. at times .-> B"), std::string("A .> B 'at times'"));
    CHECK_EQ(links("A -. v1.2 .-> B"), std::string("A .> B 'v1.2'"));
    CHECK_EQ(links("A <-- both --> B"), std::string("A <-> B 'both'"));
    CHECK_EQ(links("A o-- both --o B"), std::string("A o-o B 'both'"));
    CHECK_EQ(links("A -->|\"a | b --> c\"| B"), std::string("A -> B '\"a | b --> c\"'"));
    CHECK_EQ(links("A -- \"a --> b\" --> B"), std::string("A -> B '\"a --> b\"'"));
    CHECK_EQ(links("A -- to the box --> B"), std::string("A -> B 'to the box'"));
}

TEST_CASE("flowchart grammar: a word behind a link stays whole") {
    // The marker belongs to the link only where the link's own dashes end in
    // it; "output" keeps its o.
    CHECK_EQ(links("input-->output"), std::string("input -> output"));
    CHECK_EQ(links("input-->xray"), std::string("input -> xray"));
    CHECK_EQ(links("box-->ox"), std::string("box -> ox"));
    CHECK_EQ(links("demo --> x --> o"), std::string("demo -> x; x -> o"));
    CHECK_EQ(links("tomato --- potato"), std::string("tomato - potato"));
    // And here Mermaid takes the letter for a marker. So does this parser,
    // but it says what happened.
    const Read r = read("flowchart TD\nA---oB");
    CHECK_EQ(r.drawn(), std::string("A --o B"));
    CHECK(r.says("flowchart (line 2): the 'o' behind the link is the marker at its end"));
    CHECK_EQ(links("A --- oB"), std::string("A - oB"));
}

TEST_CASE("flowchart grammar: chains and lists of nodes") {
    CHECK_EQ(links("A --> B --> C"), std::string("A -> B; B -> C"));
    CHECK_EQ(links("A -->|x| B -- y --> C ==> D"), std::string("A -> B 'x'; B -> C 'y'; C => D"));
    CHECK_EQ(links("A & B --> C & D"), std::string("A -> C; A -> D; B -> C; B -> D"));
    CHECK_EQ(links("A --> B & C --> D"), std::string("A -> B; A -> C; B -> D; C -> D"));
    CHECK_EQ(links("A[One] & B(Two) --> C{Three}"), std::string("A -> C; B -> C"));
    CHECK_EQ(read("graph TD\nA & B & C").ids(), std::string("A B C"));
    // An ampersand inside an id is part of it.
    CHECK_EQ(links("R&D --> B"), std::string("R&D -> B"));
}

TEST_CASE("flowchart grammar: what an id may consist of") {
    CHECK_EQ(links("a-b --> c.d"), std::string("a-b -> c.d"));
    CHECK_EQ(links("1 --> 2nd"), std::string("1 -> 2nd"));
    CHECK_EQ(links("a_b-->c/d"), std::string("a_b -> c/d"));
    CHECK_EQ(links("Größe --> 名前"), std::string("Größe -> 名前"));
    CHECK_EQ(links("ns:type --> x#1"), std::string("ns:type -> x#1"));
    CHECK_EQ(links("a-b-c-->d-e"), std::string("a-b-c -> d-e"));
    CHECK_EQ(links("style --> click"), std::string("style -> click"));
    CHECK_EQ(links("class --> direction --> B"), std::string("class -> direction; direction -> B"));
    CHECK_EQ(links("End --> endpoint --> bend"), std::string("End -> endpoint; endpoint -> bend"));
    // `end` alone closes a subgraph in Mermaid.
    const Read r = read("graph TD\nA --> end --> B");
    CHECK_EQ(r.drawn(), std::string("A -> end; end -> B"));
    CHECK(r.says("flowchart (line 2): 'end' closes a subgraph in Mermaid"));
}

TEST_CASE("flowchart grammar: the shapes in brackets") {
    const Read r = read(R"(flowchart TD
    a[rect]
    b(round)
    c([stadium])
    d[[sub]]
    e[(base)]
    f((circle))
    g(((double)))
    h>flag]
    i{choice}
    j{{hexagon}}
    k[/right/]
    l[\left\]
    m[/trapezoid\]
    n[\inverted/]
    o(-oval-))");
    CHECK_EQ(r.messages(), std::string());
    const std::vector<std::pair<std::string, Shape>> expected{
        {"rect", Shape::Rect},         {"round", Shape::Rounded},     {"stadium", Shape::Stadium},
        {"sub", Shape::Subroutine},    {"base", Shape::Cylinder},     {"circle", Shape::Circle},
        {"double", Shape::DoubleCircle}, {"flag", Shape::Odd},        {"choice", Shape::Diamond},
        {"hexagon", Shape::Hexagon},   {"right", Shape::LeanRight},   {"left", Shape::LeanLeft},
        {"trapezoid", Shape::Trapezoid}, {"inverted", Shape::InvTrapezoid}, {"oval", Shape::Ellipse}};
    REQUIRE(r.model.nodes.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CHECK_EQ(r.model.nodes[i].text, expected[i].first);
        CHECK(r.model.nodes[i].shape == expected[i].second);
        CHECK_EQ(r.model.nodes[i].id, std::string(1, static_cast<char>('a' + i)));
    }
}

TEST_CASE("flowchart grammar: slanted shapes side by side stay two nodes") {
    const Read r = read("flowchart LR\nA[/up\\] --> B[\\down/]\nC[/in/] --> D[\\out\\]");
    CHECK_EQ(r.drawn(), std::string("A -> B; C -> D"));
    CHECK_EQ(r.text("A"), std::string("up"));
    CHECK_EQ(r.text("B"), std::string("down"));
    CHECK_EQ(r.text("D"), std::string("out"));
}

TEST_CASE("flowchart grammar: brackets, slashes and quotes in a text") {
    CHECK_EQ(read("graph TD\nA[call(x)] --> B[a[0]]").text("A"), std::string("call(x)"));
    CHECK_EQ(read("graph TD\nA[call(x)] --> B[a[0]]").text("B"), std::string("a[0]"));
    CHECK_EQ(read("graph TD\nA{is it (x)?}").text("A"), std::string("is it (x)?"));
    CHECK_EQ(read("graph TD\nA[\"a ] b --> c\"] --> B").text("A"), std::string("\"a ] b --> c\""));
    CHECK_EQ(read("graph TD\nA(-5) --> B").text("A"), std::string("-5"));
    // A path is a text that begins with a slash.
    const Read path = read("graph TD\nA[/etc/hosts] --> B[/usr/lib/]");
    CHECK_EQ(path.text("A"), std::string("/etc/hosts"));
    CHECK(path.shape("A") == Shape::Rect);
    CHECK(path.shape("B") == Shape::LeanRight);
    CHECK(path.says("flowchart (line 2): a text that begins with a slash needs quotes"));
    CHECK_EQ(path.drawn(), std::string("A -> B"));
}

TEST_CASE("flowchart grammar: a quoted text over several lines") {
    const Read r = read("flowchart TD\nA[\"first\nsecond\"] --> B\nB -->|\"up\nand down\"| C\nstray words here\n");
    CHECK_EQ(r.text("A"), std::string("\"first\nsecond\""));
    CHECK_EQ(r.drawn(), std::string("A -> B; B -> C '\"up\nand down\"'"));
    CHECK(r.says("flowchart (line 6): unrecognized statement 'stray words here'"));
}

TEST_CASE("flowchart grammar: a node said again") {
    const Read r = read("flowchart TD\nA --> B\nA[Start]\nB{Really?}\nA --> C\nA(Begin)\nB");
    CHECK_EQ(r.ids(), std::string("A B C"));
    CHECK_EQ(r.text("A"), std::string("Begin"));
    CHECK(r.shape("A") == Shape::Rounded);
    CHECK_EQ(r.text("B"), std::string("Really?"));
    CHECK(r.shape("B") == Shape::Diamond);
}

TEST_CASE("flowchart grammar: shapes by name") {
    const Read r = read(R"(flowchart TD
    A@{ shape: doc, label: "A sheet, or two" }
    B@{ shape: manual-input } --> C@{shape: delay, label: Wait}
    D[Text]@{ shape: cloud }
    E@{
        shape: hourglass
        label: "Over
        lines"
    }
    F@{ shape: dok })");
    CHECK(r.shape("A") == Shape::Document);
    CHECK_EQ(r.text("A"), std::string("\"A sheet, or two\""));
    CHECK(r.shape("B") == Shape::SlopedRect);
    CHECK_EQ(r.text("B"), std::string("B"));
    CHECK(r.shape("C") == Shape::Delay);
    CHECK_EQ(r.text("C"), std::string("Wait"));
    CHECK(r.shape("D") == Shape::Cloud);
    CHECK_EQ(r.text("D"), std::string("Text"));
    CHECK(r.shape("E") == Shape::Hourglass);
    CHECK_EQ(r.drawn(), std::string("B -> C"));
    CHECK(r.shape("F") == Shape::Rect);
    CHECK_EQ(r.said.size(), std::size_t{1});
    CHECK(r.says("flowchart (line 10): unknown shape 'dok' — did you mean 'doc'? (drawn as a rectangle)"));
}

TEST_CASE("flowchart grammar: properties of several nodes in one statement") {
    const Read r = read("flowchart LR\nA@{ shape: circle } & B@{ shape: hex } --> C@{ shape: tri }:::big & D\nclassDef big fill:#fff");
    CHECK_EQ(r.messages(), std::string());
    CHECK(r.shape("A") == Shape::Circle);
    CHECK(r.shape("B") == Shape::Hexagon);
    CHECK(r.shape("C") == Shape::Triangle);
    CHECK_EQ(r.drawn(), std::string("A -> C; A -> D; B -> C; B -> D"));
    CHECK(r.model.sheet.resolve("C").fill.has_value());
}

TEST_CASE("flowchart grammar: icons and images are placeholders, and say so") {
    const Read r = read(R"(flowchart TD
    A@{ icon: "fa:user", form: "circle", label: "User", pos: "t", h: 60 }
    B@{ img: "https://example.com/i.png", label: "Picture", pos: "b", w: 120, h: 80, constraint: "on" }
    C@{ icon: "x", form: "star", h: big })");
    REQUIRE(r.node("A") != nullptr && r.node("A")->picture.has_value());
    CHECK_EQ(r.node("A")->picture->form, std::string("circle"));
    CHECK(r.node("A")->picture->label_above);
    CHECK_EQ(r.node("A")->picture->h, 60.0);
    REQUIRE(r.node("B")->picture.has_value());
    CHECK(r.node("B")->picture->image);
    CHECK_EQ(r.node("B")->picture->w, 120.0);
    CHECK_EQ(r.text("B"), std::string("\"Picture\""));
    CHECK(r.says("(line 2): 'fa:user' is an icon of a web page: a placeholder is drawn"));
    CHECK(r.says("(line 3): the image is not loaded: a placeholder of its size is drawn"));
    CHECK(r.says("(line 4): unknown form 'star'"));
    CHECK(r.says("(line 4): 'h: big' is not a size in pixels"));
}

TEST_CASE("flowchart grammar: subgraphs with ids, titles and neither") {
    const Read r = read(R"(flowchart TD
    subgraph one
      A --> B
    end
    subgraph two [The second]
      C
      subgraph three["In it"]
        D
      end
    end
    subgraph A title of words
      E
    end
    subgraph
      F
    end
    G --> A)");
    CHECK_EQ(r.messages(), std::string());
    REQUIRE(r.model.clusters.size() == 5);
    const std::vector<std::pair<std::string, std::string>> expected{
        {"one", "one"}, {"two", "The second"}, {"three", "\"In it\""}, {"", "A title of words"}, {"", ""}};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CHECK_EQ(r.model.clusters[i].id, expected[i].first);
        CHECK_EQ(r.model.clusters[i].text, expected[i].second);
    }
    CHECK_EQ(r.model.clusters[2].parent, 1);
    CHECK_EQ(r.cluster("A"), std::string("one"));
    CHECK_EQ(r.cluster("B"), std::string("one"));
    CHECK_EQ(r.cluster("C"), std::string("two"));
    CHECK_EQ(r.cluster("D"), std::string("three"));
    CHECK_EQ(r.node("E")->cluster, 3);
    CHECK_EQ(r.node("F")->cluster, 4);
    CHECK_EQ(r.node("G")->cluster, -1);
}

TEST_CASE("flowchart grammar: a node belongs to the innermost subgraph that names it") {
    const Read r = read(R"(flowchart TD
    A --> B
    subgraph outer
      A --> C
      subgraph inner
        C --> D
      end
    end
    subgraph late
      D --> E
    end)");
    CHECK_EQ(r.cluster("A"), std::string("outer")); // named before it, still inside
    CHECK_EQ(r.cluster("B"), std::string(""));
    CHECK_EQ(r.cluster("C"), std::string("inner"));
    CHECK_EQ(r.cluster("D"), std::string("inner")); // and not stolen by a later one
    CHECK_EQ(r.cluster("E"), std::string("late"));
}

TEST_CASE("flowchart grammar: links to and from subgraphs") {
    // Even before the subgraph is written.
    const Read r = read("flowchart TD\nA --> one\none --> two\nsubgraph one\n B\nend\nsubgraph two\n C\nend\ntwo -->|x| D");
    CHECK_EQ(r.messages(), std::string());
    CHECK_EQ(r.drawn(), std::string("A -> [one]; [one] -> [two]; [two] -> D 'x'"));
    CHECK_EQ(r.ids(), std::string("A B C D"));
}

TEST_CASE("flowchart grammar: directions of subgraphs") {
    const Read r = read(R"(flowchart TD
    subgraph a
      direction LR
      A --> B
      subgraph b
        direction BT
        C
      end
    end
    direction RL
    subgraph c
      direction sideways
      D
    end)");
    CHECK(r.model.dir == FlowDir::Down);
    CHECK(r.model.clusters.at(0).dir == FlowDir::Right);
    CHECK(r.model.clusters.at(1).dir == FlowDir::Up);
    CHECK(!r.model.clusters.at(2).dir.has_value());
    CHECK(r.says("(line 10): 'direction' stands inside a subgraph"));
    CHECK(r.says("(line 12): unknown direction 'sideways'"));
}

TEST_CASE("flowchart grammar: an empty subgraph is a box with its title") {
    const Read r = read("flowchart TD\nsubgraph s [Later]\nend\nA --> s\nsubgraph out\n subgraph in\n end\nend");
    CHECK_EQ(r.messages(), std::string());
    CHECK_EQ(r.drawn(), std::string("A -> s"));
    CHECK_EQ(r.text("s"), std::string("Later"));
    REQUIRE(r.model.clusters.size() == 1);
    CHECK_EQ(r.cluster("in"), std::string("out"));
}

TEST_CASE("flowchart grammar: a collapsed subgraph is a box, and links go to it") {
    const Read r = read(R"(flowchart TD
    subgraph box [Contents]
      A --> B
      subgraph deep
        C --> C
      end
    end
    S --> A
    B --> T
    deep --> T
    A --> C
    box@{ view: collapsed })");
    CHECK_EQ(r.messages(), std::string());
    CHECK_EQ(r.drawn(), std::string("S -> box; box -> T; box -> T"));
    CHECK_EQ(r.text("box"), std::string("Contents"));
    CHECK(r.model.clusters.empty());
    CHECK(read("flowchart TD\nsubgraph s\nA\nend\ns@{ view: expanded }").model.clusters.size() == 1);
}

TEST_CASE("flowchart grammar: unbalanced subgraphs are reported") {
    const Read open = read("flowchart TD\nsubgraph s\nA --> B");
    CHECK(open.says("(line 2): unterminated 'subgraph'"));
    CHECK_EQ(open.cluster("A"), std::string("s"));
    const Read shut = read("flowchart TD\nA\nend\nB");
    CHECK(shut.says("(line 3): 'end' without a 'subgraph'"));
    CHECK_EQ(shut.ids(), std::string("A B"));
}

TEST_CASE("flowchart grammar: classes and styles") {
    const Read r = read(R"(flowchart TD
    A:::warm --> B[Text]:::cold:::warm
    C & D
    classDef warm fill:#ff0000
    classDef cold,icy stroke:#0000ff,stroke-width:3px
    classDef default color:#00ff00
    class C,D icy
    style D fill:#123456, stroke-dasharray: 4 2)");
    CHECK_EQ(r.messages(), std::string());
    const StyleProps a = r.model.sheet.resolve("A"), b = r.model.sheet.resolve("B"), d = r.model.sheet.resolve("D");
    CHECK(a.fill == cplot::parse_css_color("#ff0000"));
    CHECK(!a.stroke.has_value());
    CHECK(a.text == cplot::parse_css_color("#00ff00"));
    CHECK(b.fill == cplot::parse_css_color("#ff0000"));
    CHECK(b.stroke == cplot::parse_css_color("#0000ff"));
    CHECK_EQ(d.stroke_width.value_or(0.0), 3.0);
    CHECK(d.fill == cplot::parse_css_color("#123456"));
    CHECK(d.dash.has_value());
}

TEST_CASE("flowchart grammar: styles for something that is not there") {
    const Read r = read("flowchart TD\nA --> B\nstyle C fill:#fff\nclass A,D known\nclassDef known fill:#fff\nA:::unknown\nclick E \"https://example.com\"");
    CHECK(r.says("(line 3): 'C' in 'style'"));
    CHECK(r.says("(line 4): 'D' in 'class'"));
    CHECK(r.says("(line 6): no classDef defines the class 'unknown'"));
    CHECK(r.says("(line 7): 'E' in 'click'"));
    CHECK_EQ(r.said.size(), std::size_t{4});
}

TEST_CASE("flowchart grammar: linkStyle, by number and by default") {
    const Read r = read(R"(flowchart TD
    A --> B
    B --> C
    C --> D
    linkStyle 0, 2 stroke:#ff0000,stroke-width:4px
    linkStyle default stroke:#0000ff,color:#00ff00
    linkStyle 1 interpolate stepAfter stroke-dasharray: 3
    linkStyle 7 stroke:#ff0000)");
    const std::vector<Edge>& e = r.model.edges;
    REQUIRE(e.size() == 3);
    // The default is what every link starts from, wherever it is written.
    CHECK(e[0].style.stroke == cplot::parse_css_color("#ff0000"));
    CHECK(e[1].style.stroke == cplot::parse_css_color("#0000ff"));
    CHECK(e[2].style.stroke == cplot::parse_css_color("#ff0000"));
    CHECK(e[0].style.text == cplot::parse_css_color("#00ff00"));
    CHECK(e[1].curve == DagCurve::StepAfter);
    CHECK(!e[0].curve.has_value());
    CHECK_EQ(r.said.size(), std::size_t{1});
    CHECK(r.says("(line 8): there is no link 7: they are counted from 0 and there are 3"));
}

TEST_CASE("flowchart grammar: ids and properties of links") {
    const Read r = read(R"(flowchart LR
    A e1@--> B
    B e2@-- text --> C & D
    e1@{ curve: linear, animate: true }
    e2@{ animation: fast }
    class e1,e2 hot
    classDef hot stroke:#ff0000
    classDef default stroke:#00ff00
    linkStyle 0 stroke-width: 5px)");
    CHECK_EQ(r.drawn(), std::string("A -> B; B -> C 'text'; B -> D 'text'"));
    CHECK_EQ(r.ids(), std::string("A B C D"));
    CHECK_EQ(r.model.link_words.at(r.model.edges.at(0).words).id, std::string("e1"));
    CHECK(r.model.edges.at(0).curve == DagCurve::Linear);
    CHECK(r.model.edges.at(0).style.stroke == cplot::parse_css_color("#ff0000"));
    CHECK_EQ(r.model.edges.at(0).style.stroke_width.value_or(0.0), 5.0);
    CHECK(r.model.edges.at(2).style.stroke == cplot::parse_css_color("#ff0000"));
    // One word about all animations.
    CHECK_EQ(r.said.size(), std::size_t{1});
    CHECK(r.says("(line 4): a picture stands still: 'animate' has no effect"));
    CHECK(read("flowchart LR\nA e1@--> B\ne1@{ curve: wobbly }").says("(line 3): unknown curve 'wobbly'"));
}

TEST_CASE("flowchart grammar: every curve Mermaid documents is known") {
    for (const char* name : {"basis", "bumpX", "bumpY", "cardinal", "catmullRom", "linear", "monotoneX", "monotoneY",
                             "natural", "step", "stepAfter", "stepBefore"})
        CHECK(curve_by_name(name).has_value());
    CHECK(!curve_by_name("zigzag").has_value());
}

TEST_CASE("flowchart grammar: click with links, tooltips and callbacks") {
    const Read r = read(R"(flowchart LR
    A --> B --> C --> D
    click A "https://example.com/a" "Open A" _blank
    click B href "https://example.com/b"
    click C call show() "Tooltip"
    click D show)");
    CHECK_EQ(r.model.links.at("A")->href, std::string("https://example.com/a"));
    CHECK_EQ(r.model.links.at("A")->title, std::string("Open A"));
    CHECK_EQ(r.model.links.at("A")->target, std::string("_blank"));
    CHECK_EQ(r.model.links.at("B")->href, std::string("https://example.com/b"));
    CHECK_EQ(r.model.links.count("C"), std::size_t{0});
    CHECK_EQ(r.said.size(), std::size_t{2});
    CHECK(r.says("(line 5): 'click' is not supported"));
}

TEST_CASE("flowchart grammar: what cannot be read is said, with its line") {
    const Read r = read(R"(flowchart TD
    A --> B
    some words that are no statement
    A --> B extra
    C -->
    A -- never closed
    subgrph x
    A[ok] B[lost])");
    CHECK_EQ(r.ids(), std::string("A B C"));
    CHECK(r.says("(line 3): unrecognized statement 'some words that are no statement'"));
    CHECK(r.says("(line 4): 'extra' cannot be read here"));
    CHECK(r.says("(line 5): this link leads nowhere"));
    CHECK(r.says("(line 6): the text of this link is never closed"));
    CHECK(r.says("(line 7): unrecognized statement 'subgrph x' — did you mean 'subgraph'?"));
    CHECK(r.says("(line 8): 'B[lost]' cannot be read here"));
    CHECK_THROWS_AS(read("flowchart TD\nA[never closed"), cdiagram::Error);
    CHECK_THROWS_AS(read("flowchart TD\nA@{ shape: doc"), cdiagram::Error);
}

TEST_CASE("flowchart grammar: every documented shape name has a shape") {
    // Short names and aliases of Mermaid's table, each with its first name.
    const std::vector<std::vector<std::string>> table{
        {"bang"}, {"notch-rect", "card", "notched-rectangle"}, {"cloud"}, {"hourglass", "collate"},
        {"bolt", "com-link", "lightning-bolt"}, {"brace", "brace-l", "comment"}, {"brace-r"}, {"braces"},
        {"lean-r", "in-out", "lean-right"}, {"lean-l", "lean-left", "out-in"}, {"datastore", "data-store"},
        {"cyl", "cylinder", "database", "db"}, {"diam", "decision", "diamond", "question"},
        {"delay", "half-rounded-rectangle"}, {"h-cyl", "das", "horizontal-cylinder"},
        {"lin-cyl", "disk", "lined-cylinder"}, {"curv-trap", "curved-trapezoid", "display"},
        {"div-rect", "div-proc", "divided-process", "divided-rectangle"}, {"doc", "document"}, {"rounded", "event"},
        {"tri", "extract", "triangle"}, {"fork", "join"}, {"win-pane", "internal-storage", "window-pane"},
        {"f-circ", "filled-circle", "junction"}, {"lin-doc", "lined-document"},
        {"lin-rect", "lin-proc", "lined-process", "lined-rectangle", "shaded-process"},
        {"notch-pent", "loop-limit", "notched-pentagon"}, {"flip-tri", "flipped-triangle", "manual-file"},
        {"sl-rect", "manual-input", "sloped-rectangle"}, {"trap-t", "inv-trapezoid", "manual", "trapezoid-top"},
        {"docs", "documents", "st-doc", "stacked-document"}, {"st-rect", "processes", "procs", "stacked-rectangle"},
        {"odd"}, {"flag", "paper-tape"}, {"hex", "hexagon", "prepare"},
        {"trap-b", "priority", "trapezoid", "trapezoid-bottom"}, {"rect", "proc", "process", "rectangle"},
        {"circle", "circ"}, {"sm-circ", "small-circle", "start"}, {"dbl-circ", "double-circle"},
        {"fr-circ", "framed-circle", "stop"}, {"bow-rect", "bow-tie-rectangle", "stored-data"},
        {"fr-rect", "framed-rectangle", "subproc", "subprocess", "subroutine"},
        {"cross-circ", "crossed-circle", "summary"}, {"tag-doc", "tagged-document"},
        {"tag-rect", "tag-proc", "tagged-process", "tagged-rectangle"}, {"stadium", "pill", "terminal"}, {"text"},
        {"browser"}, {"bucket"}, {"console"}, {"folder", "directory"}, {"person"}};
    std::size_t names = 0;
    for (const std::vector<std::string>& row : table)
        for (const std::string& name : row) {
            ++names;
            const std::optional<Shape> shape = shape_by_name(name);
            CHECK(shape.has_value());
            CHECK(shape == shape_by_name(row.front()));
        }
    // `ellipse` is written with brackets in Mermaid; the name works here too.
    CHECK_EQ(shape_names().size(), names + 1);
}
