// ckplots cdiagram — sequence diagrams: what is drawn, and where
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cworks/microtest.hpp>

#include <string>
#include <vector>

#include <cplot/svg.hpp>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"
#include "scene_probe.hpp"
#include "sequence_model.hpp"

using cdiagram::detail::Document;
using cdiagram::detail::sequence::Head;
using cdiagram::detail::sequence::Model;
using cdiagram::detail::sequence::Step;
using cdiagram::detail::sequence::StepKind;
using probe::drawn;
using probe::Drawing;

namespace {

Model model_of(const std::string& body) {
    const cdiagram::RenderOptions options;
    const Document document("sequenceDiagram\n" + body, cdiagram::DiagramType::Sequence, options);
    return cdiagram::detail::sequence::parse(document, options, false);
}

double middle_x(const probe::Word& word) { return word.box.x + word.box.w / 2.0; }
double middle_y(const probe::Word& word) { return word.box.y + word.box.h / 2.0; }

/// The arrow regions an editor would select, in message order.
std::vector<cdiagram::DrawnRegion> messages(const Drawing& d) {
    std::vector<cdiagram::DrawnRegion> out;
    for (const auto& region : d.regions)
        if (region.object_kind == "sequence.message") out.push_back(region);
    return out;
}

const cdiagram::DrawnRegion* participant(const Drawing& d, const std::string& id) {
    for (const auto& region : d.regions)
        if (region.object_kind == "sequence.participant" && region.key == id) return &region;
    return nullptr;
}

/// Nothing overlaps, leaves the picture or is reported.
void check_clean(const Drawing& d) {
    CHECK_EQ(d.report(), std::string());
    CHECK_EQ(d.overlapping_words(), std::string());
    CHECK_EQ(d.words_outside(), std::string());
}

} // namespace

TEST_CASE("every arrow of a sequence diagram has its line and its heads") {
    struct Case {
        const char* arrow;
        Head start;
        Head end;
        bool dashed;
    };
    const Case cases[] = {
        {"->", Head::None, Head::None, false},
        {"-->", Head::None, Head::None, true},
        {"->>", Head::None, Head::Filled, false},
        {"-->>", Head::None, Head::Filled, true},
        {"<<->>", Head::Filled, Head::Filled, false},
        {"<<-->>", Head::Filled, Head::Filled, true},
        {"-x", Head::None, Head::Cross, false},
        {"--x", Head::None, Head::Cross, true},
        {"-)", Head::None, Head::Open, false},
        {"--)", Head::None, Head::Open, true},
        {"-|\\", Head::None, Head::TopHalf, false},
        {"--|\\", Head::None, Head::TopHalf, true},
        {"-|/", Head::None, Head::BottomHalf, false},
        {"--|/", Head::None, Head::BottomHalf, true},
        {"/|-", Head::TopHalf, Head::None, false},
        {"/|--", Head::TopHalf, Head::None, true},
        {"\\|-", Head::BottomHalf, Head::None, false},
        {"\\|--", Head::BottomHalf, Head::None, true},
        {"-\\\\", Head::None, Head::TopStick, false},
        {"--\\\\", Head::None, Head::TopStick, true},
        {"-//", Head::None, Head::BottomStick, false},
        {"--//", Head::None, Head::BottomStick, true},
        {"//-", Head::TopStick, Head::None, false},
        {"//--", Head::TopStick, Head::None, true},
        {"\\\\-", Head::BottomStick, Head::None, false},
        {"\\\\--", Head::BottomStick, Head::None, true},
    };
    for (const Case& c : cases) {
        const std::string body = std::string("  Ann") + c.arrow + "Bob: hello\n";
        const Model model = model_of(body);
        const std::string name = c.arrow;
        REQUIRE(model.steps.size() == 1u);
        const Step& step = model.steps[0];
        CHECK_EQ(name + model.participants[step.from].id, name + "Ann");
        CHECK_EQ(name + model.participants[step.to].id, name + "Bob");
        CHECK_EQ(name + step.text.source, name + "hello");
        CHECK(step.arrow.start == c.start);
        CHECK(step.arrow.end == c.end);
        CHECK_EQ(step.arrow.dashed, c.dashed);
        const Drawing d = drawn("sequenceDiagram\n" + body);
        CHECK_EQ(name + d.report(), name);
        CHECK(d.shows("hello"));
    }
}

TEST_CASE("names may hold what looks like an arrow") {
    const Model model = model_of("  participant web-x1\n  participant db-)main\n"
                                 "  web-x1->>db-)main: query\n  Ann Lee ->> my-service: hi\n");
    REQUIRE(model.steps.size() == 2u);
    CHECK_EQ(model.participants[model.steps[0].from].id, std::string("web-x1"));
    CHECK_EQ(model.participants[model.steps[0].to].id, std::string("db-)main"));
    CHECK_EQ(model.participants[model.steps[1].from].id, std::string("Ann Lee"));
    CHECK_EQ(model.participants[model.steps[1].to].id, std::string("my-service"));
}

TEST_CASE("participants take their alias, line breaks and entities included") {
    const Drawing d = drawn("sequenceDiagram\n  participant A as Alice<br/>Johnson\n"
                            "  actor B as Bob &amp; Co\n  participant \"end\"\n"
                            "  A->>B: a #9829; b\n  B->>\"end\": stop\n");
    CHECK(d.shows("Alice"));
    CHECK(d.shows("Johnson"));
    CHECK(d.shows("Bob & Co"));
    CHECK(d.shows("a ♥ b"));
    CHECK(d.shows("end"));
    check_clean(d);
    // The two lines of a name share their box.
    CHECK_EQ(d.box_of("Alice"), d.box_of("Johnson"));
}

TEST_CASE("each kind of participant is drawn as its figure") {
    const char* const kinds[] = {"boundary", "control",     "entity",
                                 "database", "collections", "queue"};
    for (const char* kind : kinds) {
        const Drawing d = drawn(std::string("sequenceDiagram\n  participant P@{ \"type\": \"") +
                                kind + "\" } as Part\n  participant Q\n  P->>Q: go\n");
        const Drawing plain =
            drawn("sequenceDiagram\n  participant P as Part\n  participant Q\n  P->>Q: go\n");
        CHECK(d.shows("Part"));
        CHECK_EQ(std::string(kind) + d.report(), std::string(kind));
        CHECK(d.shapes.size() > plain.shapes.size());
    }
    const Drawing alias =
        drawn("sequenceDiagram\n  participant P@{ \"type\": \"queue\", \"alias\": \"Inner\" }\n"
              "  participant R@{ \"type\": \"queue\", \"alias\": \"Inner\" } as Outer\n  P->>R: x\n");
    CHECK(alias.shows("Inner"));
    CHECK(alias.shows("Outer"));
    CHECK_EQ(alias.all("Inner").size(), 1u);
    const Drawing wrong = drawn("sequenceDiagram\n  participant P@{ \"type\": \"databse\" }\n");
    CHECK(wrong.reports("did you mean 'database'"));
}

TEST_CASE("a long message widens the columns it spans and hits no other text") {
    const std::string text = "a message with a good many words that need their room";
    const Drawing d = drawn("sequenceDiagram\n  A->>B: short\n  B->>C: short too\n  A->>C: " + text +
                            "\n  C->>B: " + text + "\n");
    check_clean(d);
    const auto all = messages(d);
    REQUIRE(all.size() == 4u);
    const std::vector<const probe::Word*> words = d.all(text);
    REQUIRE(words.size() == 2u);
    // The text fits between the two lifelines of its arrow.
    CHECK(words[1]->box.x > all[3].bounds.x);
    CHECK(words[1]->box.x + words[1]->box.w < all[3].bounds.x + all[3].bounds.w);
}

TEST_CASE("a message of several lines pushes the next one down") {
    const Drawing d = drawn("sequenceDiagram\n  A->>B: one<br/>two<br/>three<br/>four\n"
                            "  B->>A: after\n");
    check_clean(d);
    REQUIRE(d.word("four") != nullptr);
    REQUIRE(d.word("after") != nullptr);
    const auto all = messages(d);
    CHECK(d.word("one")->box.y < d.word("four")->box.y);
    CHECK(d.word("four")->box.y < all[0].path[0].y);
    CHECK(d.word("after")->box.y > all[0].path[0].y);
}

TEST_CASE("wrapped texts take several lines and unwrapped ones a single one") {
    const std::string text = "a rather long sentence that would make a very wide column";
    const Drawing wide = drawn("sequenceDiagram\n  A->>B: " + text + "\n");
    CHECK(wide.shows(text));
    for (const char* source :
         {"sequenceDiagram\n  A->>B: wrap: %\n", "%%{wrap}%%\nsequenceDiagram\n  A->>B: %\n",
          "---\nconfig:\n  wrap: true\n---\nsequenceDiagram\n  A->>B: %\n",
          "---\nconfig:\n  sequence:\n    wrap: true\n---\nsequenceDiagram\n  A->>B: %\n"}) {
        std::string full = source;
        const std::size_t slot = full.rfind('%');
        full.replace(slot, 1, text);
        const Drawing d = drawn(full);
        CHECK(!d.shows(text));
        CHECK(!d.mentions("wrap"));
        CHECK(d.scene.width < wide.scene.width);
        check_clean(d);
    }
    const Drawing off = drawn("%%{wrap}%%\nsequenceDiagram\n  A->>B: nowrap: " + text + "\n");
    CHECK(off.shows(text));
}

TEST_CASE("a created participant begins at its message and a destroyed one ends at its last") {
    const Drawing d = drawn("sequenceDiagram\n  A->>B: hello\n  create participant C as Carl\n"
                            "  B->>C: welcome\n  C->>B: thanks\n  destroy C\n  B-xC: goodbye\n"
                            "  A->>B: still here\n");
    check_clean(d);
    const auto* a = participant(d, "A");
    const auto* c = participant(d, "C");
    REQUIRE(a != nullptr && c != nullptr);
    const auto all = messages(d);
    REQUIRE(all.size() == 5u);
    // Its box stands lower, at the height of the message that makes it, and
    // the arrow ends at the side of the box.
    const double line = all[1].path[0].y;
    CHECK(c->bounds.y > a->bounds.y + a->bounds.h);
    CHECK(c->bounds.y < line && line < c->bounds.y + c->bounds.h);
    CHECK_EQ(all[1].path.back().x, c->bounds.x);
    CHECK_EQ(d.box_of("Carl")->box.y, c->bounds.y);
    // Its lifeline ends where it is destroyed; the others go on.
    const double x = c->bounds.x + c->bounds.w / 2.0;
    double end = 0.0;
    double longest = 0.0;
    for (const probe::Shape& shape : d.shapes) {
        if (shape.kind != "line" || shape.box.w > 0.01) continue;
        longest = std::max(longest, shape.box.y + shape.box.h);
        if (std::abs(shape.box.x - x) < 0.01) end = shape.box.y + shape.box.h;
    }
    CHECK(std::abs(end - all[3].path[0].y) < 0.01);
    CHECK(longest > end + 20.0);
}

TEST_CASE("an activation of a created participant begins below its head") {
    const Drawing d = drawn("sequenceDiagram\n  A->>B: hello\n  create participant C as Carl\n"
                            "  B->>+C: make\n  C-->>-B: made\n");
    CHECK_EQ(d.report(), "");
    REQUIRE(d.shows("Carl"));
    const probe::Shape* const head = d.box_of("Carl");
    REQUIRE(head != nullptr);
    CHECK(head->box.w > d.word("Carl")->box.w); // the head itself, not a bar on top of it
    std::size_t bars = 0;
    for (const probe::Shape& shape : d.shapes) {
        if (shape.kind != "rect" || shape.box.w > 12.0 || shape.box.h < 4.0) continue;
        ++bars;
        CHECK(shape.box.y >= head->box.y + head->box.h - 0.5);
    }
    CHECK_EQ(bars, 1u);
}

TEST_CASE("create and destroy without their message are reported") {
    const Drawing d = drawn("sequenceDiagram\n  A->>B: x\n  create participant C\n  A->>B: y\n"
                            "  destroy B\n  A->>C: z\n");
    CHECK(d.reports("line 3"));
    CHECK(d.reports("does not go to 'C'"));
    CHECK(d.reports("does not involve 'B'"));
    CHECK(d.shows("C"));
    CHECK_EQ(d.overlapping_words(), std::string());
}

TEST_CASE("activations stack, and arrows end at their side") {
    const Drawing d = drawn("sequenceDiagram\n  A->>+B: one\n  A->>+B: two\n  B-->>-A: three\n"
                            "  B-->>-A: four\n");
    check_clean(d);
    std::vector<cplot::RectF> bars;
    for (const probe::Shape& shape : d.shapes)
        if (shape.kind == "rect" && shape.style.stroke && shape.box.w < 9.0) bars.push_back(shape.box);
    REQUIRE(bars.size() == 2u);
    // The second lies on the first, a little to the right, inside its span.
    CHECK(bars[1].x > bars[0].x);
    CHECK(bars[1].y > bars[0].y);
    CHECK(bars[1].y + bars[1].h < bars[0].y + bars[0].h);
    const auto all = messages(d);
    CHECK_EQ(all[0].path.back().x, bars[0].x);
    CHECK_EQ(all[0].path.back().y, bars[0].y);
    CHECK_EQ(all[3].path.front().y, bars[0].y + bars[0].h);
    // The statements do what the signs do.
    const Drawing spelled =
        drawn("sequenceDiagram\n  A->>B: one\n  activate B\n  A->>B: two\n  activate B\n"
              "  B-->>A: three\n  deactivate B\n  B-->>A: four\n  deactivate B\n");
    CHECK_EQ(cplot::SvgRenderer().render(spelled.scene), cplot::SvgRenderer().render(d.scene));
    CHECK(drawn("sequenceDiagram\n  A->>B: x\n  deactivate B\n").reports("not active"));
}

TEST_CASE("notes stand beside, over and across lifelines") {
    const Drawing d = drawn("sequenceDiagram\n  participant A\n  participant B\n  participant C\n"
                            "  Note left of A: far left<br/>two lines\n  Note right of A: between\n"
                            "  note over B: on it\n  Note over A,C: across all\n"
                            "  Note over C,B: backwards\n");
    check_clean(d);
    const double a = middle_x(*d.word("A"));
    const double b = middle_x(*d.word("B"));
    const double c = middle_x(*d.word("C"));
    CHECK(d.word("far left")->box.x + d.word("far left")->box.w < a);
    CHECK(d.word("between")->box.x > a);
    CHECK(d.box_of("between")->box.x + d.box_of("between")->box.w < b);
    CHECK(std::abs(middle_x(*d.word("on it")) - b) < 0.01);
    CHECK(std::abs(middle_x(*d.word("across all")) - (a + c) / 2.0) < 0.01);
    CHECK(d.box_of("across all")->box.w > c - a);
    CHECK(d.box_of("backwards")->box.w > c - b);
}

TEST_CASE("blocks frame what they hold, notes and loops included, and nest") {
    const Drawing d =
        drawn("sequenceDiagram\n  participant A\n  participant B\n  loop every minute\n"
              "    alt is well\n      A->>B: fine\n      Note left of A: a note far to the left\n"
              "    else is ill\n      B->>B: takes a long rest at home\n    end\n  end\n"
              "  par to B\n    A->>B: one\n  and to A\n    B->>A: two\n  end\n"
              "  critical connect\n    A->>B: three\n  option refused\n    A->>A: four\n  end\n"
              "  break wrong\n    A->>B: five\n  end\n  opt maybe\n    A->>B: six\n  end\n");
    check_clean(d);
    for (const char* text : {"loop", "alt", "par", "critical", "break", "opt", "[every minute]",
                             "[is well]", "[is ill]", "[to B]", "[to A]", "[connect]", "[refused]"})
        CHECK(d.shows(text));
    std::vector<cplot::RectF> frames;
    for (const probe::Shape& shape : d.shapes)
        if (shape.kind == "rect" && !shape.style.fill) frames.push_back(shape.box);
    REQUIRE(frames.size() == 6u);
    const auto holds = [](const cplot::RectF& outer, const cplot::RectF& inner) {
        return outer.x < inner.x && outer.y < inner.y && outer.x + outer.w > inner.x + inner.w &&
               outer.y + outer.h > inner.y + inner.h;
    };
    // frames[0] is the loop, frames[1] or later the alt inside it.
    std::size_t inside = 0;
    for (std::size_t i = 1; i < frames.size(); ++i)
        if (holds(frames[0], frames[i])) ++inside;
    CHECK_EQ(inside, 1u);
    CHECK(holds(frames[0], d.box_of("a note far to the left")->box));
    CHECK(holds(frames[0], d.word("takes a long rest at home")->box));
}

TEST_CASE("a block's label longer than its frame wraps and widens it") {
    const Drawing d = drawn(
        "sequenceDiagram\n  alt the answer has not arrived within the time that was agreed upon\n"
        "    A->>B: x\n  else in every other case that nobody thought of when this was written\n"
        "    A->>B: y\n  end\n");
    check_clean(d);
    CHECK(!d.mentions("agreed upon]") || d.words.size() > 8u);
}

TEST_CASE("a rect band keeps the text on it readable in both modes") {
    for (const auto mode : {cdiagram::ThemeMode::Light, cdiagram::ThemeMode::Dark}) {
        for (const char* color : {"rgb(191, 223, 255)", "#ffffcc", "hsl(200, 80%, 20%)", "navy",
                                  "rgba(0, 0, 255, .1)"}) {
            cdiagram::RenderOptions options;
            options.mode = mode;
            const Drawing d = drawn(std::string("sequenceDiagram\n  rect ") + color +
                                        "\n  A->>B: inside\n  end\n",
                                    options);
            CHECK_EQ(d.report(), std::string());
            const cplot::Color page = mode == cdiagram::ThemeMode::Light
                                          ? cplot::Color(255, 255, 255)
                                          : cplot::Color(0x1E, 0x1E, 0x28);
            const probe::Word* const word = d.word("inside");
            REQUIRE(word != nullptr);
            const probe::Shape* band = nullptr;
            for (const probe::Shape& shape : d.shapes)
                if (shape.kind == "rect" && !shape.style.stroke && shape.box.h > 40.0) band = &shape;
            REQUIRE(band != nullptr);
            CHECK(probe::contrast(word->color, probe::over(*band->style.fill, page)) >= 4.5);
        }
    }
}

TEST_CASE("boxes group participants in their colour, over the whole height") {
    const Drawing d =
        drawn("sequenceDiagram\n  box Aqua Front office\n    participant A\n    participant B\n"
              "  end\n  box Another Group with a rather long name\n    participant C\n  end\n"
              "  box transparent Quiet\n    participant D\n  end\n  A->>C: x\n  C->>D: y\n");
    check_clean(d);
    CHECK(d.shows("Front office"));
    CHECK(d.shows("Quiet"));
    CHECK(!d.mentions("Aqua"));
    CHECK(!d.mentions("transparent"));
    const probe::Shape* const front = d.box_of("Front office");
    REQUIRE(front != nullptr);
    CHECK_EQ(front->style.stroke->hex(), std::string("#00FFFF"));
    const cplot::RectF& box = front->box;
    CHECK(box.x < participant(d, "A")->bounds.x);
    CHECK(box.x + box.w > participant(d, "B")->bounds.x + participant(d, "B")->bounds.w);
    CHECK(box.x + box.w < participant(d, "C")->bounds.x);
    CHECK(box.y + box.h > messages(d).back().path[0].y);
}

TEST_CASE("messages are numbered from a start by a step") {
    const Drawing d = drawn("sequenceDiagram\n  autonumber 10 5\n  A->>B: x\n  B->>B: y\n"
                            "  autonumber off\n  A->>B: silent\n  autonumber\n  B-->>A: z\n");
    check_clean(d);
    CHECK(d.shows("10"));
    CHECK(d.shows("15"));
    CHECK(!d.shows("20")); // counted, not shown
    CHECK(d.shows("25"));
    CHECK(d.shows("x"));
    // The number stands where the line begins.
    CHECK(std::abs(middle_x(*d.word("10")) - messages(d)[0].path[0].x) < 0.01);
    CHECK(std::abs(middle_y(*d.word("10")) - messages(d)[0].path[0].y) < 0.6);
    const Drawing decimals = drawn("sequenceDiagram\n  autonumber 1.1 0.05\n  A->>B: x\n  A->>B: y\n"
                                   "  A->>B: z\n");
    for (const char* number : {"1.1", "1.15", "1.2"}) CHECK(decimals.shows(number));
    const Drawing configured = drawn("---\nconfig:\n  sequence:\n    showSequenceNumbers: true\n---\n"
                                     "sequenceDiagram\n  A->>B: x\n");
    CHECK(configured.shows("1"));
}

TEST_CASE("the actors at the bottom are drawn when asked for") {
    const std::string body = "sequenceDiagram\n  participant A\n  actor B\n  A->>B: x\n";
    CHECK_EQ(drawn(body).all("A").size(), 1u);
    const Drawing d =
        drawn("---\nconfig:\n  sequence:\n    mirrorActors: true\n---\n" + body);
    check_clean(d);
    REQUIRE(d.all("A").size() == 2u);
    CHECK(d.all("A")[1]->box.y > messages(d)[0].path[0].y);
    // One participant is one object to select.
    CHECK_EQ(d.regions.size(), 3u);
}

TEST_CASE("a participant keeps its first link and the rest is reported") {
    const Drawing d = drawn("sequenceDiagram\n  participant A\n  A->>B: x\n"
                            "  link A: Board @ https://example.com/a\n"
                            "  link A: Wiki @ https://example.com/b\n"
                            "  links B: {\"One\": \"https://example.com/1\", \"Two\": "
                            "\"https://example.com/2\"}\n  properties A: {\"x\": \"y\"}\n");
    const std::string svg = cplot::SvgRenderer().render(d.scene);
    CHECK(svg.find("https://example.com/a") != std::string::npos);
    CHECK(svg.find("https://example.com/1") != std::string::npos);
    CHECK(d.reports("'Wiki' is left out"));
    CHECK(d.reports("'Two' is left out"));
    CHECK(d.reports("properties"));
}

TEST_CASE("keywords are read in any case and a wrong line costs only itself") {
    const Drawing d = drawn("sequenceDiagram\n  Participant A as Ann\n  LOOP daily\n  A->>B: x\n"
                            "  END\n  this is nothing\n  B->>A: y\n");
    CHECK(d.shows("Ann"));
    CHECK(d.shows("loop"));
    CHECK(d.shows("y"));
    CHECK_EQ(d.diagnostics.size(), 1u);
    CHECK(d.reports("line 6"));
    // Nothing to draw at all is an error.
    CHECK_THROWS_AS(cdiagram::render("sequenceDiagram\n  loop x\n  end\n"), cdiagram::Error);
}

TEST_CASE("a semicolon ends a statement, and in a text it is reported and kept") {
    const Drawing d = drawn("sequenceDiagram; A->>B: one; B->>A: two\n");
    CHECK(d.shows("one"));
    CHECK(d.shows("two"));
    CHECK_EQ(d.report(), std::string());
    const Drawing text = drawn("sequenceDiagram\n  A->>B: stop; then go\n  B->>A: say #59;\n");
    CHECK(text.shows("stop; then go"));
    CHECK(text.shows("say ;"));
    CHECK(text.reports("line 2"));
}

TEST_CASE("everything at once keeps its texts apart") {
    const Drawing d = drawn(
        "sequenceDiagram\n  autonumber\n  box LightYellow Clients\n    actor U as User\n"
        "    participant W as Web<br/>browser\n  end\n"
        "  box rgb(220,235,255) Servers\n    participant S@{ \"type\": \"control\" } as Service\n"
        "    participant D@{ \"type\": \"database\" } as Store\n  end\n"
        "  U->>+W: opens the page\n  W->>+S: GET /items?page=1&size=20\n"
        "  Note over W,S: over TLS\n  loop until complete\n    S->>+D: SELECT …\n"
        "    D-->>-S: rows\n    alt none\n      S--)W: 404\n    else some\n"
        "      S->>S: render the list of items\n      S-->>W: 200\n    end\n  end\n"
        "  deactivate S\n  create participant L as Log\n  W-)L: visit\n  destroy L\n  L-xW: full\n"
        "  W-->>-U: shows it\n  Note right of D: done\n");
    check_clean(d);
}
