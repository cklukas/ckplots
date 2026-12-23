// ckplots cdiagram — state diagrams
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// First what a source means — which state stands in which composite state and
// region, which start and end belong to it, what each transition joins — read
// from the model; then that the picture says the same, by its texts, shapes
// and reported regions. The examples of Mermaid's documentation page are among
// the sources.
#include <cworks/microtest.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <cplot/svg.hpp>
#include <cworks/app_error.hpp>

#include "cdiagram/diagram.hpp"
#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"
#include "golden_check.hpp"
#include "scene_overlap.hpp"
#include "scene_probe.hpp"
#include "state_model.hpp"
#include "style.hpp"

using cdiagram::DiagramType;
using cdiagram::DrawnRegion;
using cdiagram::RenderOptions;
using cdiagram::ThemeMode;
using cdiagram::detail::Document;
using cplot::Point;
using cplot::RectF;
using probe::Drawing;
using probe::drawn;
namespace state = cdiagram::detail::state;

namespace {

/// A source read, and what was said about it.
struct Read {
    state::Model model;
    cworks::Diagnostics diagnostics;

    std::string name(int s) const {
        const state::State& state = model.states[s];
        const int c = model.regions[state.region].composite;
        const std::string home = c < 0 ? "" : model.states[model.composites[c].state].id;
        if (state.kind == state::Kind::Start) return home + "(*)";
        if (state.kind == state::Kind::End) return home + "(o)";
        return state.id;
    }
    std::string region(int r) const {
        std::string out;
        for (std::size_t s = 0; s < model.states.size(); ++s) {
            const state::State& state = model.states[s];
            if (state.region != r) continue;
            if (!out.empty()) out += " ";
            if (state.kind == state::Kind::Start) out += "*";
            else if (state.kind == state::Kind::End) out += "o";
            else out += state.id;
            if (state.kind == state::Kind::Fork) out += "<fork>";
            if (state.kind == state::Kind::Join) out += "<join>";
            if (state.kind == state::Kind::Choice) out += "<choice>";
            if (state.composite >= 0) out += "{" + regions(model.composites[state.composite].regions) + "}";
        }
        return out;
    }
    std::string regions(const std::vector<int>& all) const {
        std::string out;
        for (const int r : all) out += (out.empty() ? "" : " | ") + region(r);
        return out;
    }
    /// The states as a tree: `* A B{* C o | D} o`.
    std::string tree() const { return regions(model.top); }
    /// The transitions: `(*)>A, A>B:label`.
    std::string transitions() const {
        std::string out;
        for (const state::Transition& t : model.transitions) {
            if (!out.empty()) out += ", ";
            out += name(t.from) + ">" + name(t.to);
            if (t.label) out += ":" + t.label->source;
        }
        return out;
    }
    const state::State* find(std::string_view id) const {
        for (const state::State& s : model.states)
            if (s.id == id) return &s;
        return nullptr;
    }
    std::string texts(std::string_view id) const {
        std::string out;
        if (const state::State* s = find(id))
            for (const state::Text& text : s->texts) out += (out.empty() ? "" : "|") + text.source;
        return out;
    }
    std::string notes(std::string_view id) const {
        std::string out;
        if (const state::State* s = find(id))
            for (const state::Note& note : s->notes)
                out += (out.empty() ? "" : "|") + std::string(note.side == state::Side::Left ? "left:" : "right:") +
                       note.text.source;
        return out;
    }
    std::string report() const {
        std::string out;
        for (const auto& d : diagnostics) out += d.message + "\n";
        return out;
    }
    bool reports(std::string_view part) const { return report().find(part) != std::string::npos; }
};

Read read(const std::string& source) {
    Read out;
    RenderOptions options;
    options.diagnostics = &out.diagnostics;
    const Document document(source, DiagramType::State, options);
    out.model = state::parse(document, options);
    return out;
}

std::string diagram(const std::string& body) { return "stateDiagram-v2\n" + body; }

/// The box the drawing reports for a state or a composite state.
RectF box(const Drawing& d, std::string_view id) {
    for (const DrawnRegion& region : d.regions)
        if (region.role != 1 && region.key == id) return region.bounds;
    return {};
}
/// The drawn route of transition number `k`.
std::vector<Point> route(const Drawing& d, std::size_t k) {
    for (const DrawnRegion& region : d.regions)
        if (region.role == 1 && region.key == "#" + std::to_string(k)) return region.path;
    return {};
}
std::vector<RectF> note_boxes(const Drawing& d) {
    std::vector<RectF> out;
    for (const DrawnRegion& region : d.regions)
        if (region.object_kind == "state.note") out.push_back(region.bounds);
    return out;
}

bool inside(const RectF& outer, const RectF& inner) {
    return inner.w > 0.0 && inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.w <= outer.x + outer.w &&
           inner.y + inner.h <= outer.y + outer.h;
}
Point middle(const RectF& r) { return {r.x + r.w / 2.0, r.y + r.h / 2.0}; }

/// Does `p` lie on the line around `r`?
bool on_edge(const RectF& r, Point p) {
    const bool within = p.x >= r.x - 0.6 && p.x <= r.x + r.w + 0.6 && p.y >= r.y - 0.6 && p.y <= r.y + r.h + 0.6;
    const double to_edge = std::min({std::abs(p.x - r.x), std::abs(p.x - r.x - r.w), std::abs(p.y - r.y),
                                     std::abs(p.y - r.y - r.h)});
    return within && to_edge < 0.7;
}

struct Example {
    const char* source;
    const char* tree;
    const char* transitions;
};

/// The examples of https://mermaid.js.org/syntax/stateDiagram.html, by what
/// they show, with their meaning.
const std::vector<Example>& documentation() {
    static const std::vector<Example> all = {
        {"---\ntitle: Simple sample\n---\nstateDiagram-v2\n    [*] --> Still\n    Still --> [*]\n\n"
         "    Still --> Moving\n    Moving --> Still\n    Moving --> Crash\n    Crash --> [*]\n",
         "* Still o Moving Crash",
         "(*)>Still, Still>(o), Still>Moving, Moving>Still, Moving>Crash, Crash>(o)"},
        {"stateDiagram\n    [*] --> Still\n    Still --> [*]\n\n    Still --> Moving\n    Moving --> Still\n"
         "    Moving --> Crash\n    Crash --> [*]\n",
         "* Still o Moving Crash",
         "(*)>Still, Still>(o), Still>Moving, Moving>Still, Moving>Crash, Crash>(o)"},
        {"stateDiagram-v2\n    stateId\n", "stateId", ""},
        {"stateDiagram-v2\n    state \"This is a state description\" as s2\n", "s2", ""},
        {"stateDiagram-v2\n    s2 : This is a state description\n", "s2", ""},
        {"stateDiagram-v2\n    s1 --> s2\n", "s1 s2", "s1>s2"},
        {"stateDiagram-v2\n    s1 --> s2: A transition\n", "s1 s2", "s1>s2:A transition"},
        {"stateDiagram-v2\n    [*] --> s1\n    s1 --> [*]\n", "* s1 o", "(*)>s1, s1>(o)"},
        {"stateDiagram-v2\n    [*] --> First\n    state First {\n        [*] --> second\n"
         "        second --> [*]\n    }\n\n    [*] --> NamedComposite\n"
         "    NamedComposite: Another Composite\n    state NamedComposite {\n"
         "        [*] --> namedSimple\n        namedSimple --> [*]\n        namedSimple: Another simple\n    }\n",
         "* First{* second o} NamedComposite{* namedSimple o}",
         "(*)>First, First(*)>second, second>First(o), (*)>NamedComposite, NamedComposite(*)>namedSimple, "
         "namedSimple>NamedComposite(o)"},
        {"stateDiagram-v2\n    [*] --> First\n\n    state First {\n        [*] --> Second\n\n"
         "        state Second {\n            [*] --> second\n            second --> Third\n\n"
         "            state Third {\n                [*] --> third\n                third --> [*]\n"
         "            }\n        }\n    }\n",
         "* First{* Second{* second Third{* third o}}}",
         "(*)>First, First(*)>Second, Second(*)>second, second>Third, Third(*)>third, third>Third(o)"},
        {"stateDiagram-v2\n    [*] --> First\n    First --> Second\n    First --> Third\n\n"
         "    state First {\n        [*] --> fir\n        fir --> [*]\n    }\n"
         "    state Second {\n        [*] --> sec\n        sec --> [*]\n    }\n"
         "    state Third {\n        [*] --> thi\n        thi --> [*]\n    }\n",
         "* First{* fir o} Second{* sec o} Third{* thi o}",
         "(*)>First, First>Second, First>Third, First(*)>fir, fir>First(o), Second(*)>sec, sec>Second(o), "
         "Third(*)>thi, thi>Third(o)"},
        {"stateDiagram-v2\n    state if_state <<choice>>\n    [*] --> IsPositive\n"
         "    IsPositive --> if_state\n    if_state --> False: if n < 0\n    if_state --> True : if n >= 0\n",
         "if_state<choice> * IsPositive False True",
         "(*)>IsPositive, IsPositive>if_state, if_state>False:if n < 0, if_state>True:if n >= 0"},
        {"   stateDiagram-v2\n    state fork_state <<fork>>\n      [*] --> fork_state\n"
         "      fork_state --> State2\n      fork_state --> State3\n\n"
         "      state join_state <<join>>\n      State2 --> join_state\n      State3 --> join_state\n"
         "      join_state --> State4\n      State4 --> [*]\n",
         "fork_state<fork> * State2 State3 join_state<join> State4 o",
         "(*)>fork_state, fork_state>State2, fork_state>State3, State2>join_state, State3>join_state, "
         "join_state>State4, State4>(o)"},
        {"stateDiagram-v2\n        State1: The state with a note\n        note right of State1\n"
         "            Important information! You can write\n            notes.\n        end note\n"
         "        State1 --> State2\n        note left of State2 : This is the note to the left.\n",
         "State1 State2", "State1>State2"},
        {"stateDiagram-v2\n    [*] --> Active\n\n    state Active {\n        [*] --> NumLockOff\n"
         "        NumLockOff --> NumLockOn : EvNumLockPressed\n"
         "        NumLockOn --> NumLockOff : EvNumLockPressed\n        --\n        [*] --> CapsLockOff\n"
         "        CapsLockOff --> CapsLockOn : EvCapsLockPressed\n"
         "        CapsLockOn --> CapsLockOff : EvCapsLockPressed\n        --\n"
         "        [*] --> ScrollLockOff\n        ScrollLockOff --> ScrollLockOn : EvScrollLockPressed\n"
         "        ScrollLockOn --> ScrollLockOff : EvScrollLockPressed\n    }\n",
         "* Active{* NumLockOff NumLockOn | * CapsLockOff CapsLockOn | * ScrollLockOff ScrollLockOn}",
         "(*)>Active, Active(*)>NumLockOff, NumLockOff>NumLockOn:EvNumLockPressed, "
         "NumLockOn>NumLockOff:EvNumLockPressed, Active(*)>CapsLockOff, "
         "CapsLockOff>CapsLockOn:EvCapsLockPressed, CapsLockOn>CapsLockOff:EvCapsLockPressed, "
         "Active(*)>ScrollLockOff, ScrollLockOff>ScrollLockOn:EvScrollLockPressed, "
         "ScrollLockOn>ScrollLockOff:EvScrollLockPressed"},
        {"stateDiagram\n    direction LR\n    [*] --> A\n    A --> B\n    B --> C\n    state B {\n"
         "      direction LR\n      a --> b\n    }\n    B --> D\n",
         "* A B{a b} C D", "(*)>A, A>B, B>C, a>b, B>D"},
        {"stateDiagram-v2\n    [*] --> Still\n    Still --> [*]\n%% this is a comment\n"
         "    Still --> Moving\n    Moving --> Still %% another comment\n    Moving --> Crash\n"
         "    Crash --> [*]\n",
         "* Still o Moving Crash",
         "(*)>Still, Still>(o), Still>Moving, Moving>Still, Moving>Crash, Crash>(o)"},
        {"   stateDiagram\n   direction TB\n\n   accTitle: This is the accessible title\n"
         "   accDescr: This is an accessible description\n\n   classDef notMoving fill:white\n"
         "   classDef movement font-style:italic\n"
         "   classDef badBadEvent fill:#f00,color:white,font-weight:bold,stroke-width:2px,stroke:yellow\n\n"
         "   [*]--> Still\n   Still --> [*]\n   Still --> Moving\n   Moving --> Still\n   Moving --> Crash\n"
         "   Crash --> [*]\n\n   class Still notMoving\n   class Moving, Crash movement\n"
         "   class Crash badBadEvent\n",
         "* Still o Moving Crash",
         "(*)>Still, Still>(o), Still>Moving, Moving>Still, Moving>Crash, Crash>(o)"},
        {"stateDiagram\n   direction TB\n\n   accTitle: This is the accessible title\n"
         "   accDescr: This is an accessible description\n\n   classDef notMoving fill:white\n"
         "   classDef movement font-style:italic;\n"
         "   classDef badBadEvent fill:#f00,color:white,font-weight:bold,stroke-width:2px,stroke:yellow\n\n"
         "   [*] --> Still:::notMoving\n   Still --> [*]\n   Still --> Moving:::movement\n"
         "   Moving --> Still\n   Moving --> Crash:::movement\n   Crash:::badBadEvent --> [*]\n",
         "* Still o Moving Crash",
         "(*)>Still, Still>(o), Still>Moving, Moving>Still, Moving>Crash, Crash>(o)"},
        {"stateDiagram\n    classDef yourState font-style:italic,font-weight:bold,fill:white\n\n"
         "    yswsii: Your state with spaces in it\n    [*] --> yswsii:::yourState\n"
         "    [*] --> SomeOtherState\n    SomeOtherState --> YetAnotherState\n"
         "    yswsii --> YetAnotherState\n    YetAnotherState --> [*]\n",
         "yswsii * SomeOtherState YetAnotherState o",
         "(*)>yswsii, (*)>SomeOtherState, SomeOtherState>YetAnotherState, yswsii>YetAnotherState, "
         "YetAnotherState>(o)"},
    };
    return all;
}

} // namespace

// -- the source ---------------------------------------------------------------------

TEST_CASE("state: every example of the documentation is read for what it says, without a complaint") {
    for (const Example& example : documentation()) {
        const Read r = read(example.source);
        CHECK_EQ(r.tree(), std::string(example.tree));
        CHECK_EQ(r.transitions(), std::string(example.transitions));
        CHECK_EQ(r.report(), std::string());
    }
}

TEST_CASE("state: descriptions, one or several") {
    const Read r = read(diagram("state \"Long one\" as s3\ns1 : First\ns1: and more\ns1 --> s3\nstate s4 : Fourth\n"));
    CHECK_EQ(r.texts("s1"), std::string("First|and more"));
    CHECK_EQ(r.texts("s3"), std::string("\"Long one\""));
    CHECK_EQ(r.texts("s4"), std::string("Fourth"));
    CHECK_EQ(r.tree(), std::string("s3 s1 s4"));
    CHECK_EQ(r.report(), std::string());
}

TEST_CASE("state: a quoted description may run over lines, and holds any character") {
    const Read r = read(diagram("state \"one\ntwo } --> [*]\" as s\ns --> t\n"));
    CHECK_EQ(r.tree(), std::string("s t"));
    CHECK_EQ(r.texts("s"), std::string("\"one\ntwo } --> [*]\""));
    CHECK_EQ(r.transitions(), std::string("s>t"));
}

TEST_CASE("state: every region has a start and an end of its own") {
    const Read r = read(diagram("[*] --> A\nstate A {\n[*] --> b\nb --> [*]\n--\n[*] --> c\nc --> [*]\n}\nA --> [*]\n"));
    CHECK_EQ(r.tree(), std::string("* A{* b o | * c o} o"));
    CHECK_EQ(r.model.states.size(), 9u);
}

TEST_CASE("state: a block on one line") {
    const Read r = read(diagram("state X { a --> b : go }\nstate Y { state Z { c } }\nX --> Y\n"));
    CHECK_EQ(r.tree(), std::string("X{a b} Y{Z{c}}"));
    CHECK_EQ(r.transitions(), std::string("a>b:go, X>Y"));
    CHECK_EQ(r.report(), std::string());
}

TEST_CASE("state: braces belong to a text as far as they are its own") {
    const Read r = read(diagram("state X {\na --> b : set {1, 2}\nb : one }\nc --> d : a } b\n"));
    CHECK_EQ(r.tree(), std::string("X{a b} c d"));
    CHECK_EQ(r.transitions(), std::string("a>b:set {1, 2}, c>d:a } b"));
    CHECK_EQ(r.texts("b"), std::string("one"));
}

TEST_CASE("state: where a state named in several places stands") {
    // The diagram's own level speaks about states inside.
    CHECK_EQ(read(diagram("[*] --> a\nstate X {\na --> b\n}\na --> c\n")).tree(), std::string("* X{a b} c"));
    // A composite state that declares it goes before one that only uses it.
    const Read declared = read(diagram("state X {\na : here\n}\nstate Y {\nb --> a\n}\n"));
    CHECK_EQ(declared.tree(), std::string("X{a} Y{b}"));
    // Used by two: the last one, as in Mermaid, and the author is told.
    const Read used = read(diagram("state X {\na --> b\n}\nstate Y {\na --> c\n}\n"));
    CHECK_EQ(used.tree(), std::string("X{b} Y{a c}"));
    CHECK_EQ(used.diagnostics.size(), 2u);
    CHECK(used.reports("state (line 3): state 'a' is used in 'X' and in 'Y'; it is drawn in 'Y'\n"));
    // Which takes it away from the state it leads to.
    CHECK(used.reports("state (line 3): 'a' and 'b' stand in different composite states, 'Y' and 'X'"));
    // A block written on the top level belongs into the state that uses it.
    CHECK_EQ(read(diagram("state X {\na --> Y\n}\nstate Y {\nc\n}\n")).tree(), std::string("X{a Y{c}}"));
    // Unless that lies inside of it.
    CHECK_EQ(read(diagram("state Y {\nstate X {\nY --> a\n}\n}\n")).tree(), std::string("Y{X{a}}"));
}

TEST_CASE("state: forks, joins and choices in both notations") {
    const Read r = read(diagram("state a <<fork>>\nstate b [[join]]\nstate c <<choice>>\nstate d <<CHOICE>>\n"
                                "state e [[fork]]\nstate f <<history>>\n"));
    CHECK_EQ(r.tree(), std::string("a<fork> b<join> c<choice> d<choice> e<fork> f"));
    CHECK_EQ(r.diagnostics.size(), 1u);
    CHECK(r.reports("(line 7)"));
    CHECK(r.reports("history"));
}

TEST_CASE("state: notes stand at their state, whatever is written in them") {
    const Read r = read(diagram("a --> b\nnote right of a\n  state x { --> notes.\n  note this\n  title of it\nend note\n"
                                "note left of b : one line\nnote RIGHT of b\n two\n lines END NOTE\nb --> c\n"));
    CHECK_EQ(r.tree(), std::string("a b c"));
    CHECK_EQ(r.notes("a"), std::string("right:state x { --> notes.\nnote this\ntitle of it"));
    CHECK_EQ(r.notes("b"), std::string("left:one line|right:two\nlines"));
    CHECK_EQ(r.report(), std::string());
}

TEST_CASE("state: a note that is never closed takes nothing with it") {
    const Read r = read(diagram("a --> b\nnote right of a\n  some text\nb --> c\n"));
    CHECK_EQ(r.transitions(), std::string("a>b, b>c"));
    CHECK(r.reports("state (line 3): this note is never closed with 'end note'"));
    // Nor does one that would end with the next note.
    const Read two = read(diagram("a --> b\nnote right of a\nb --> c\nnote left of b\ntext\nend note\n"));
    CHECK_EQ(two.transitions(), std::string("a>b, b>c"));
    CHECK_EQ(two.notes("b"), std::string("left:text"));
    CHECK(two.reports("(line 3)"));
}

TEST_CASE("state: directions of the diagram, a composite state and a region") {
    using cdiagram::detail::FlowDir;
    const Read r = read(diagram("direction LR\nstate X {\ndirection BT\na --> b\n--\ndirection RL\nc --> d\n}\n"
                                "state Y {\ne\n}\n"));
    CHECK(r.model.dir == FlowDir::Right);
    REQUIRE(r.model.composites.size() == 2u);
    REQUIRE(r.model.composites[0].direction.has_value());
    CHECK(r.model.composites[0].direction->dir == FlowDir::Up);
    REQUIRE(r.model.composites[0].regions.size() == 2u);
    CHECK(!r.model.regions[r.model.composites[0].regions[0]].direction.has_value());
    REQUIRE(r.model.regions[r.model.composites[0].regions[1]].direction.has_value());
    CHECK(r.model.regions[r.model.composites[0].regions[1]].direction->dir == FlowDir::Left);
    CHECK(!r.model.composites[1].direction.has_value());
}

TEST_CASE("state: the words of the grammar are names where they stand as one") {
    const Read r = read(diagram("state --> note : to\nnote --> class\nclass --> direction\ndirection --> style\n"
                                "click : Click me\nstyle --> end\nEnd --> end-of-line\n"));
    CHECK_EQ(r.transitions(), std::string("state>note:to, note>class, class>direction, direction>style, style>end, "
                                          "End>end-of-line"));
    CHECK_EQ(r.texts("click"), std::string("Click me"));
    CHECK_EQ(r.report(), std::string());
}

TEST_CASE("state: what is not drawn as written is said, with its line") {
    const struct {
        const char* body;
        const char* line;
        const char* about;
    } cases[] = {
        {"a --> b\na -> b\n", "(line 3)", "A --> B"},
        {"a --> b\na ==> c\n", "(line 3)", "A --> B"},
        {"a --> b --> c\n", "(line 2)", "one transition per line"},
        {"a --> b\na -->\n", "(line 3)", "leads nowhere"},
        {"a --> b\n}\n", "(line 3)", "closes nothing"},
        {"a --> b\nstate X {\nc\n", "(line 3)", "never closed"},
        {"a --> b\nend note\n", "(line 3)", "end note"},
        {"a --> b\nnote over a : x\n", "(line 3)", "note right of"},
        {"a --> b\nnote right of [*] : x\n", "(line 3)", "note"},
        {"a --> b\nnote right of a :\n", "(line 3)", "note"},
        {"a --> b\ndirection XY\n", "(line 3)", "XY"},
        {"a --> b\nclass a nothere\n", "(line 3)", "nothere"},
        {"a:::nothere --> b\n", "(line 2)", "nothere"},
        {"a --> b\nclassDef k fill:red\nclass nobody k\n", "(line 4)", "nobody"},
        {"a --> b\nstyle nobody fill:red\n", "(line 3)", "nobody"},
        {"a --> b\nclick nobody \"https://example.org\"\n", "(line 3)", "nobody"},
        {"a --> b\nclick a call f()\n", "(line 3)", "callbacks"},
        {"a --> b\nclick a\n", "(line 3)", "no address"},
        {"a --> b\nclick\n", "(line 3)", "click"},
        {"a --> b\nhide empty description\n", "(line 3)", "hide empty description"},
        {"a --> b\nscale 350 width\n", "(line 3)", "scale"},
        {"a --> [H]\n", "(line 2)", "history"},
        {"a --> b\nmy state --> b\n", "(line 3)", "my state"},
        {"a --> b\nstate one two as c\n", "(line 3)", "quotes"},
        {"a --> b\nstate\n", "(line 3)", "without a name"},
        {"a --> b\n--\n", "(line 3)", "empty"},
        {"a --> b\n[*] : text\n", "(line 3)", "[*]"},
        {"a --> b\na :\n", "(line 3)", "empty"},
        {"state a <<fork>>\na : text\na --> b\n", "(line 3)", "no text"},
        {"state a <<fork>> {\nb\n}\n", "(line 2)", "composite"},
        {"a --> b\na[label]\n", "(line 3)", "a[label]"},
        {"a --> b\nsomething odd here\n", "(line 3)", "something odd here"},
        {"direction LR\na --> b\ndirection TB\n", "(line 4)", "'direction' stands in line 2 already"},
        {"state X {\ndirection LR\na\ndirection LR\n}\n", "(line 5)", "'direction' stands in line 3 already"},
        {"state a <<fork>>\nstate a <<join>>\na --> b\n", "(line 3)", "'a' is a fork in line 2; this kind counts"},
        {"state X {\na\n}\nstate X {\nb\n}\n", "(line 5)", "'X' has a block in line 2 already"},
        {"a --> b\nnote \"loose\" as N\n", "(line 3)", "a note without a state"},
        {"state X {\na\n}\nstate Y {\nb\n}\na --> b\n", "(line 8)", "Mermaid refuses such a transition"},
        {"classDef k fill:red\nstate X {\na\n}\nclass X k\nclass a k\n", "(line 6)", "'X' is a composite state"},
    };
    for (const auto& c : cases) {
        const Read r = read(diagram(c.body));
        CHECK_EQ(std::string(c.body) + std::to_string(r.diagnostics.size()), std::string(c.body) + "1");
        CHECK_EQ(std::string(c.body) + (r.reports(c.line) ? "" : r.report()), std::string(c.body));
        CHECK_EQ(std::string(c.body) + (r.reports(c.about) ? "" : r.report()), std::string(c.body));
        // And nothing around it is lost.
        CHECK(!r.model.states.empty());
    }
}

TEST_CASE("state: what may stand more than once is no reason for a message") {
    const char* const sources[] = {
        // A direction for the diagram, for each composite state and each region.
        "direction LR\nstate X {\ndirection TB\na\n--\ndirection BT\nb\n}\nstate Y {\ndirection TB\nc\n}\n",
        // A kind repeated as it was, or added to a state that was only named.
        "state a <<fork>>\nstate a <<fork>>\na --> b\n", "x --> a\nstate a <<fork>>\na --> b\n",
        // Into, out of and within one composite state.
        "state X {\na\nstate Z {\nb\n}\n}\nstate Y {\nc\n}\nX --> Y\na --> Y\nX --> c\na --> b\nb --> d\n",
    };
    for (const char* source : sources) CHECK_EQ(read(diagram(source)).report(), std::string());
}

TEST_CASE("state: nothing to draw is an error, not an empty picture") {
    CHECK_THROWS_AS(read("stateDiagram-v2\n"), cdiagram::Error);
    CHECK_THROWS_AS(read("stateDiagram-v2\n  direction LR\n"), cdiagram::Error);
}

// -- the picture ----------------------------------------------------------------------

TEST_CASE("state: nothing lies on anything else, in any example of the documentation") {
    for (const Example& example : documentation()) CHECK_NO_OVERLAPS(example.source);
}

TEST_CASE("state: a composite state is a frame around its states, with its title in it") {
    const Drawing d = drawn(diagram("[*] --> Still\nStill --> Moving : push\nstate \"On the move\" as Moving {\n"
                                    "[*] --> Slow\nSlow --> Fast\nstate Fast {\nTurbo\n}\n}\nMoving --> Crash\n"));
    const RectF moving = box(d, "Moving"), fast = box(d, "Fast");
    CHECK(inside(moving, box(d, "Slow")));
    CHECK(inside(moving, fast));
    CHECK(inside(fast, box(d, "Turbo")));
    CHECK(!inside(moving, box(d, "Still")));
    CHECK(!inside(moving, box(d, "Crash")));
    REQUIRE(d.word("On the move") != nullptr);
    CHECK(inside(moving, d.word("On the move")->box));
    CHECK(d.word("On the move")->box.y < box(d, "Slow").y);
    CHECK(!d.shows("Moving"));
    // Two starts: that of the diagram, and that of the composite state.
    std::size_t outside = 0, within = 0;
    for (const probe::Shape& shape : d.shapes)
        if (shape.kind == "circle") ++(inside(moving, shape.box) ? within : outside);
    CHECK_EQ(outside, 1u);
    CHECK_EQ(within, 1u);
}

TEST_CASE("state: transitions end at the frame or at the state, as written") {
    const std::string source = diagram("state X {\na --> b\n}\nstate Y {\nc --> d\n}\nX --> Y : frames\na --> e : out\n"
                                       "b --> c : across\ne --> X\n");
    const Drawing d = drawn(source);
    // Drawn, though Mermaid refuses one of them, which is said.
    CHECK_EQ(d.diagnostics.size(), 1u);
    CHECK(d.reports("state (line 10): 'b' and 'c' stand in different composite states, 'X' and 'Y'"));
    const struct {
        std::size_t k;
        const char* from;
        const char* to;
    } ends[] = {{0, "a", "b"}, {1, "c", "d"}, {2, "X", "Y"}, {3, "a", "e"}, {4, "b", "c"}, {5, "e", "X"}};
    for (const auto& end : ends) {
        const std::vector<Point> path = route(d, end.k);
        REQUIRE(path.size() >= 2u);
        CHECK(on_edge(box(d, end.from), path.front()));
        CHECK(on_edge(box(d, end.to), path.back()));
    }
    for (const char* label : {"frames", "out", "across"}) CHECK(d.shows(label));
    CHECK_NO_OVERLAPS(source);
}

TEST_CASE("state: a transition between a composite state and one inside it runs within the frame") {
    const std::string source =
        diagram("state Outer {\n[*] --> A\nA --> B\nB --> Outer : restart\nOuter --> A : reset\n}\nOuter --> X\n");
    const Drawing d = drawn(source);
    CHECK_EQ(d.report(), std::string());
    const RectF outer = box(d, "Outer");
    const std::vector<Point> restart = route(d, 2), reset = route(d, 3);
    REQUIRE(restart.size() >= 2u);
    REQUIRE(reset.size() >= 2u);
    CHECK(on_edge(box(d, "B"), restart.front()));
    CHECK(on_edge(outer, restart.back()));
    CHECK(on_edge(outer, reset.front()));
    CHECK(on_edge(box(d, "A"), reset.back()));
    for (const std::vector<Point>& path : {restart, reset})
        for (const Point& p : path) CHECK(p.x >= outer.x - 0.5 && p.x <= outer.x + outer.w + 0.5 &&
                                          p.y >= outer.y - 0.5 && p.y <= outer.y + outer.h + 0.5);
    CHECK(d.shows("restart"));
    CHECK(d.shows("reset"));
    CHECK_NO_OVERLAPS(source);
}

TEST_CASE("state: a transition from a state to itself is a loop beside it") {
    const struct {
        std::size_t k;
        const char* id;
    } loops[] = {{0, "A"}, {1, "A"}, {3, "C"}};
    for (const char* dir : {"TB", "BT", "LR", "RL"}) {
        const std::string source = diagram(std::string("direction ") + dir +
                                           "\nA --> A : again\nA --> A : and again\nA --> B\nstate C {\nd\n}\nC --> C : loop\n");
        const Drawing d = drawn(source);
        CHECK_EQ(d.report(), std::string());
        for (const auto& expected : loops) {
            const std::vector<Point> loop = route(d, expected.k);
            REQUIRE(loop.size() >= 3u);
            const RectF state = box(d, expected.id);
            CHECK(on_edge(state, loop.front()));
            CHECK(on_edge(state, loop.back()));
            // It leaves the state's box by more than the length of its arrow.
            const RectF bounds = probe::bounds_of(loop);
            CHECK(std::max(bounds.w, bounds.h) >= 12.0);
        }
        CHECK(d.shows("again"));
        CHECK(d.shows("and again"));
        CHECK(d.shows("loop"));
        CHECK_NO_OVERLAPS(source);
    }
}

TEST_CASE("state: the regions of a composite state lie apart, with a dashed line between them") {
    const std::string source = diagram("[*] --> Active\nstate Active {\n[*] --> NumOff\nNumOff --> NumOn : num\n--\n"
                                       "[*] --> CapsOff\nCapsOff --> CapsOn : caps\n--\nlone\n}\n");
    const Drawing d = drawn(source);
    const RectF active = box(d, "Active");
    for (const char* id : {"NumOff", "NumOn", "CapsOff", "CapsOn", "lone"}) CHECK(inside(active, box(d, id)));
    std::vector<probe::Shape> dividers;
    for (const probe::Shape& shape : d.shapes)
        if (shape.kind == "line" && !shape.style.dash.empty() && shape.box.h > 20.0) dividers.push_back(shape);
    REQUIRE(dividers.size() == 2u);
    std::sort(dividers.begin(), dividers.end(), [](const auto& a, const auto& b) { return a.box.x < b.box.x; });
    const auto left_of = [&](const char* id, std::size_t i) {
        const RectF r = box(d, id);
        return r.x + r.w < dividers[i].box.x;
    };
    CHECK(left_of("NumOff", 0) && left_of("NumOn", 0));
    CHECK(!left_of("CapsOff", 0) && !left_of("CapsOn", 0));
    CHECK(left_of("CapsOff", 1) && left_of("CapsOn", 1));
    CHECK(!left_of("lone", 1));
    // One start for each of the two regions that have one.
    std::size_t starts = 0;
    for (const probe::Shape& shape : d.shapes)
        if (shape.kind == "circle" && inside(active, shape.box)) ++starts;
    CHECK_EQ(starts, 2u);
    CHECK_NO_OVERLAPS(source);
}

TEST_CASE("state: notes stand beside their state, on their side, and clear of the rest") {
    const std::string source =
        diagram("[*] --> A\nA --> B : go\nA --> A : loop\nnote right of A : right one\nnote right of A : right two\n"
                "note left of A\nleft one\nend note\nB --> C\nstate C {\nx --> y\ny --> y : again\n"
                "note right of y : inside\n}\nnote left of C : beside the frame\n");
    const Drawing d = drawn(source);
    CHECK_EQ(d.report(), std::string());
    CHECK_EQ(note_boxes(d).size(), 5u);
    const RectF a = box(d, "A"), c = box(d, "C"), y = box(d, "y");
    const auto note_of = [&](std::string_view text) -> RectF {
        const probe::Word* word = d.word(text);
        for (const RectF& note : note_boxes(d))
            if (word != nullptr && inside(note, word->box)) return note;
        return {};
    };
    for (const char* text : {"right one", "right two"}) {
        const RectF note = note_of(text);
        CHECK(note.x > a.x + a.w);
        CHECK(note.y < a.y + a.h + 40.0 && note.y + note.h > a.y - 40.0);
    }
    CHECK(note_of("left one").w > 0.0 && note_of("left one").x + note_of("left one").w < a.x);
    CHECK(note_of("beside the frame").w > 0.0 && note_of("beside the frame").x + note_of("beside the frame").w < c.x);
    CHECK(note_of("inside").x > y.x + y.w);
    CHECK(inside(c, note_of("inside")));
    CHECK_NO_OVERLAPS(source);
}

TEST_CASE("state: a frame has room for the notes of the states inside it") {
    // The notes are wider than anything else in the frame, on both sides, and
    // taller than their state; lines enter and leave the frame beside them.
    const std::string source = diagram(
        "[*] --> X\nstate X {\n[*] --> a\na --> Y : on\nnote left of a : a note to the left that is long enough to wrap\n"
        "note right of a\none\ntwo\nthree\nfour\nfive\nend note\nstate Y {\nb --> c\nnote right of c : in the inner frame\n}\n}\n"
        "a --> out : leaves\nX --> Z\nstate Z {\nz\n}\n");
    const Drawing d = drawn(source);
    CHECK_EQ(d.report(), std::string());
    const std::vector<RectF> notes = note_boxes(d);
    REQUIRE(notes.size() == 3u);
    const RectF x = box(d, "X"), y = box(d, "Y"), z = box(d, "Z");
    for (const RectF& note : notes) CHECK(inside(x, note));
    std::size_t inner = 0;
    for (const RectF& note : notes) {
        if (inside(y, note)) ++inner;
        for (const char* id : {"a", "b", "c", "out", "Z"}) CHECK(!cdiagram_test::overlap_detail::meet(note, box(d, id), 0.0));
    }
    CHECK_EQ(inner, 1u);
    CHECK(!cdiagram_test::overlap_detail::meet(x, z, 0.0));
    // Beside the state, not above or below it.
    const Point a = middle(box(d, "a"));
    std::size_t beside = 0;
    for (const RectF& note : notes)
        if (a.y > note.y && a.y < note.y + note.h) ++beside;
    CHECK(beside >= 2u);
    CHECK_NO_OVERLAPS(source);
}

TEST_CASE("state: in a flow to the side a note is on its side as well") {
    for (const char* dir : {"LR", "RL"}) {
        const std::string source = diagram(std::string("direction ") + dir +
                                           "\nA --> B : go\nB --> B : again\nnote right of A : to the right\n"
                                           "note left of B : to the left\n");
        const Drawing d = drawn(source);
        const probe::Word* right = d.word("to the right");
        const probe::Word* left = d.word("to the left");
        REQUIRE(right != nullptr);
        REQUIRE(left != nullptr);
        CHECK(right->box.x > box(d, "A").x + box(d, "A").w);
        CHECK(left->box.x + left->box.w < box(d, "B").x);
        CHECK_NO_OVERLAPS(source);
    }
}

TEST_CASE("state: a fork and a join lie across the flow, wide enough for their lines") {
    for (const bool sideways : {false, true}) {
        const std::string source =
            diagram(std::string(sideways ? "direction LR\n" : "") +
                    "state f <<fork>>\nstate j <<join>>\n[*] --> f\nf --> a\nf --> b\nf --> c\nf --> d\na --> j\n"
                    "b --> j\nc --> j\nd --> j\nj --> [*]\n");
        const Drawing d = drawn(source);
        for (const char* id : {"f", "j"}) {
            const RectF bar = box(d, id);
            const double length = sideways ? bar.h : bar.w, thickness = sideways ? bar.w : bar.h;
            CHECK(length >= 100.0);
            CHECK(thickness <= 10.0);
        }
        // The lines meet it at places of their own.
        std::vector<double> at;
        for (std::size_t k = 1; k <= 4; ++k) {
            const Point p = route(d, k).front();
            CHECK(on_edge(box(d, "f"), p));
            at.push_back(sideways ? p.y : p.x);
        }
        std::sort(at.begin(), at.end());
        for (std::size_t i = 0; i + 1 < at.size(); ++i) CHECK(at[i + 1] - at[i] >= 8.0);
        CHECK(!d.shows("f"));
        CHECK_NO_OVERLAPS(source);
    }
}

TEST_CASE("state: a choice is a diamond without a text, and its lines end on it") {
    const Drawing d = drawn(diagram("state c <<choice>>\na --> c\nc --> b : n < 0\nc --> e : n >= 0\n"));
    CHECK(!d.shows("c"));
    CHECK(d.shows("n < 0"));
    CHECK(d.shows("n >= 0"));
    const Point m = middle(box(d, "c"));
    for (const Point& p : {route(d, 0).back(), route(d, 1).front(), route(d, 2).front()})
        CHECK(std::abs(std::abs(p.x - m.x) + std::abs(p.y - m.y) - box(d, "c").w / 2.0) < 0.7);
}

TEST_CASE("state: descriptions are wrapped, and further ones stand below a line") {
    const std::string source = diagram(
        "A : A description that is far too long for a single line of a state and therefore goes on\nB : Title\n"
        "B : first detail\nB : second detail\nA --> B\n");
    const Drawing d = drawn(source);
    CHECK(box(d, "A").w <= 230.0);
    REQUIRE(d.word("Title") != nullptr);
    REQUIRE(d.word("first detail") != nullptr);
    REQUIRE(d.word("second detail") != nullptr);
    const RectF b = box(d, "B");
    const double title = d.word("Title")->box.y, first = d.word("first detail")->box.y;
    CHECK(title < first && first < d.word("second detail")->box.y);
    bool ruled = false;
    for (const probe::Shape& shape : d.shapes)
        ruled = ruled || (shape.kind == "line" && shape.box.h == 0.0 && inside(b, shape.box) && shape.box.y > title &&
                          shape.box.y < first + 2.0);
    CHECK(ruled);
    CHECK(inside(b, d.word("second detail")->box));
    CHECK_NO_OVERLAPS(source);
}

TEST_CASE("state: the direction of the diagram and of a composite state") {
    const auto direction = [](const Drawing& d, const char* from, const char* to) -> std::string {
        const Point a = middle(box(d, from)), b = middle(box(d, to));
        if (std::abs(b.x - a.x) > std::abs(b.y - a.y)) return b.x > a.x ? "LR" : "RL";
        return b.y > a.y ? "TB" : "BT";
    };
    for (const char* dir : {"TB", "BT", "LR", "RL"}) {
        const Drawing d = drawn(diagram(std::string("direction ") + dir + "\na --> b\n"));
        CHECK_EQ(direction(d, "a", "b"), std::string(dir));
    }
    const Drawing d = drawn(diagram("a --> X\nstate X {\ndirection LR\nb --> c\n}\nstate Y {\nd --> e\n}\nX --> Y\n"));
    CHECK_EQ(d.report(), std::string());
    CHECK_EQ(direction(d, "a", "X"), std::string("TB"));
    CHECK_EQ(direction(d, "b", "c"), std::string("LR"));
    CHECK_EQ(direction(d, "d", "e"), std::string("TB"));
    // One that cannot be followed is named.
    const Drawing linked = drawn(diagram("a --> b\nstate X {\ndirection LR\nb --> c\n}\n"));
    CHECK_EQ(linked.diagnostics.size(), 1u);
    CHECK(linked.reports("state (line 4)"));
    CHECK(linked.reports("direction"));
}

TEST_CASE("state: classes and styles reach states, forks and composite states") {
    const Drawing d = drawn(
        diagram("classDef hot fill:#ff0000,color:#ffffff,stroke:#00ff00,stroke-width:3px,font-weight:bold\n"
                "classDef slanted font-style:italic\nclassDef default fill:#eeeeff\na --> b:::hot\n"
                "class c, X slanted\nstate X {\nc --> d\n}\nstate f <<fork>>\nb --> f\nf --> X\nstyle f fill:#0000ff\n"
                "style X fill:#ffff00\n"));
    // Mermaid's documentation excludes composite states; that is said once.
    CHECK_EQ(d.diagnostics.size(), 1u);
    CHECK(d.reports("state (line 6): 'c' stands in a composite state"));
    const probe::Shape* hot = d.box_of("b");
    REQUIRE(hot != nullptr);
    CHECK(hot->style.fill == cplot::Color(255, 0, 0));
    CHECK(hot->style.stroke == cplot::Color(0, 255, 0));
    CHECK(hot->style.stroke_width == 3.0);
    CHECK(d.word("b")->color == cplot::Color(255, 255, 255));
    CHECK(d.word("b")->font.weight == cplot::FontWeight::Bold);
    CHECK(d.word("c")->font.style == cplot::FontStyle::Italic);
    CHECK(d.word("X")->font.style == cplot::FontStyle::Italic);
    CHECK(d.word("a")->font.style == cplot::FontStyle::Normal);
    REQUIRE(d.box_of("a") != nullptr);
    CHECK(d.box_of("a")->style.fill == cplot::Color(0xee, 0xee, 0xff));
    bool bar = false, title = false;
    for (const probe::Shape& shape : d.shapes) {
        bar = bar || (shape.style.fill == cplot::Color(0, 0, 255) && std::min(shape.box.w, shape.box.h) <= 10.0);
        title = title || (shape.style.fill == cplot::Color(255, 255, 0) && inside(shape.box, d.word("X")->box));
    }
    CHECK(bar);
    CHECK(title);
}

TEST_CASE("state: every text can be read in every mode, on every colour") {
    const std::string source =
        diagram("classDef pale fill:#ffffe0\nclassDef deep fill:#101040\n[*] --> a:::pale\na --> b:::deep : labelled\n"
                "note right of a : a note\nstate X {\nc --> d : inner\nnote left of d : another\nstate Y {\ne --> f : deep label\n}\n}\n"
                "b --> X\nstate Z {\ng --> h : tinted\n}\nX --> Z\nstyle Z fill:#202020\nstyle Y fill:#fff0f0\n");
    for (const ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark, ThemeMode::Grayscale}) {
        RenderOptions options;
        options.mode = mode;
        const Drawing d = drawn(source, options);
        std::string unreadable;
        for (const probe::Word& word : d.words) {
            // What lies behind the middle of the text, painted in order. The
            // picture has no background; its mode says what the page is like.
            cplot::Color behind = cdiagram::detail::style_for(options).label_mask;
            const Point m = middle(word.box);
            for (const probe::Shape& shape : d.shapes)
                if (shape.style.fill && m.x > shape.box.x && m.x < shape.box.x + shape.box.w && m.y > shape.box.y &&
                    m.y < shape.box.y + shape.box.h)
                    behind = probe::over(*shape.style.fill, behind);
            if (probe::contrast(word.color, behind) < 4.5) unreadable += word.text + "\n";
        }
        CHECK_EQ(unreadable, std::string());
    }
}

TEST_CASE("state: configuration with an effect on the drawing") {
    const std::string body = "stateDiagram-v2\n[*] --> A\nA --> B : go\nstate C {\nx\n}\nnote right of A : n\n";
    const Drawing plain = drawn(body);
    const Drawing wide = drawn("%%{init: {'state': {'rankSpacing': 150, 'nodeSpacing': 90}}}%%\n" + body);
    CHECK(box(wide, "B").y - box(wide, "A").y > box(plain, "B").y - box(plain, "A").y + 60.0);
    CHECK_EQ(wide.report(), std::string());
    const Drawing colored = drawn("---\nconfig:\n  themeVariables:\n    stateBkg: '#102030'\n    lineColor: '#aa0000'\n"
                                  "    noteBkgColor: '#00aa00'\n    compositeTitleBackground: '#0000aa'\n---\n" + body);
    CHECK_EQ(colored.report(), std::string());
    CHECK(colored.box_of("A")->style.fill == cplot::Color(0x10, 0x20, 0x30));
    CHECK(colored.box_of("n")->style.fill == cplot::Color(0, 0xaa, 0));
    CHECK(probe::contrast(colored.word("A")->color, cplot::Color(0x10, 0x20, 0x30)) >= 4.5);
    CHECK(probe::contrast(colored.word("C")->color, cplot::Color(0, 0, 0xaa)) >= 4.5);
    bool line = false;
    for (const probe::Shape& shape : colored.shapes)
        line = line || (shape.kind == "polyline" && shape.style.stroke == cplot::Color(0xaa, 0, 0));
    CHECK(line);
    // Out of range: the value is not used, and said.
    const Drawing wild = drawn("%%{init: {'state': {'rankSpacing': 1e9}}}%%\n" + body);
    CHECK(wild.reports("rankSpacing"));
    CHECK_EQ(wild.scene.height, plain.scene.height);
}

TEST_CASE("state: links lie on states and composite states") {
    const cplot::Scene scene = cdiagram::render(
        diagram("a --> X\nstate X {\nb\n}\nclick a \"https://example.org/a\" \"Tip\"\nclick X href \"https://example.org/x\"\n"));
    const std::string svg = cplot::SvgRenderer().render(scene);
    CHECK(svg.find("https://example.org/a") != std::string::npos);
    CHECK(svg.find("https://example.org/x") != std::string::npos);
}

TEST_CASE("state: larger diagrams that mix everything keep it apart") {
    const std::string bodies[] = {
        "[*] --> Off\nOff --> On : switch\nstate \"The machine is on\" as On {\n[*] --> Idle\nIdle --> Busy : job\n"
        "Busy --> Idle : done\nBusy --> Busy : more\nnote right of Busy\nTakes a while.\nBe patient.\nend note\n}\n"
        "note left of On : A composite state with a note that is long enough to be wrapped to two lines\n"
        "note right of On : Another one\nOn --> Off : switch\nOn --> On : tick\nOff --> Off : hum\n"
        "note right of Off : loops here\nnote right of Off : and a second note\n",
        "direction LR\n[*] --> A\nA --> B : go\nB --> B : again\nnote right of A : right of A\n"
        "note left of B : left of B\nstate C {\ndirection TB\nx --> y\nnote right of x : beside x\n}\nB --> C\n"
        "note right of C : after C\n",
        "state P {\np1 --> p2 : a fairly long label here\n--\nq1 --> q2\n}\nstate Q {\nr1 --> r2\n}\n"
        "p2 --> r1 : across\nr2 --> q1 : and back\nP --> Q : outer\n",
        "state a <<fork>>\nstate b <<join>>\nstate W {\n[*] --> a\na --> u\na --> v\nstate v {\nk --> l : kl\n}\n"
        "u --> b\nv --> b\nb --> [*]\n}\nW --> W : again\nW --> z\nz --> v : into\n",
    };
    for (const std::string& body : bodies) CHECK_NO_OVERLAPS(diagram(body));
}

TEST_CASE("state: golden pictures") {
    const struct {
        const char* name;
        ThemeMode mode;
        std::string source;
    } cases[] = {
        // Nested frames with a start and an end each, a composite state joined
        // to one inside it and to itself, and transitions across a frame.
        {"state-composite", ThemeMode::Light,
         "[*] --> Still\nStill --> Moving : push\nMoving --> Still : stop\nMoving --> Moving : accelerate\n"
         "state \"On the move\" as Moving {\n[*] --> Slow\nSlow --> Fast\nFast --> Moving : reset\n"
         "state Fast {\n[*] --> Turbo\nTurbo --> [*]\n}\n}\nTurbo --> Crash : too fast\nCrash --> [*]\n"},
        // Concurrent regions, one of them with a direction of its own.
        {"state-regions", ThemeMode::Light,
         "[*] --> Active\nstate Active {\n[*] --> NumOff\nNumOff --> NumOn : num\nNumOn --> NumOff : num\n--\n"
         "direction LR\n[*] --> CapsOff\nCapsOff --> CapsOn : caps\n}\nActive --> [*]\n"},
        // Notes on both sides of states and frames, beside loops, in the dark.
        {"state-notes-dark", ThemeMode::Dark,
         "[*] --> Off\nOff --> Off : hum\nnote right of Off : beside its loop\nOff --> On : switch\nstate On {\n"
         "Idle --> Busy : job\nnote left of Busy\nTakes a while.\nBe patient.\nend note\n}\n"
         "note right of On : about the whole frame\n"},
        // Forks, joins, choices, further descriptions, classes, flowing right.
        {"state-fork-choice", ThemeMode::Light,
         "direction LR\nclassDef bad fill:#f00,color:white,font-weight:bold\nstate f <<fork>>\nstate j <<join>>\n"
         "state c <<choice>>\n[*] --> f\nf --> a\nf --> b\na : Work\na : in the first hall\na --> j\nb --> j\n"
         "j --> c\nc --> Good : n >= 0\nc --> Bad:::bad : n < 0\nnote left of c : decides\n"},
    };
    for (const auto& golden : cases) {
        RenderOptions options;
        options.mode = golden.mode;
        const std::string svg = cplot::SvgRenderer().render(cdiagram::render(diagram(golden.source), options));
        CHECK_EQ(svg, cplot::SvgRenderer().render(cdiagram::render(diagram(golden.source), options)));
        CHECK_NO_OVERLAPS(diagram(golden.source));
        CHECK_GOLDEN(golden.name, svg);
    }
}
