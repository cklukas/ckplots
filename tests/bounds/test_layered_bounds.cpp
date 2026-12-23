// ckplots cdiagram — flowcharts and their relatives: bounded work
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A few hundred bytes can ask a layered layout for a lot: `a & b --> c & d` is
// four edges, a link across many ranks bends in each of them, and every bend
// lies in as many frames as there are around it. The time must follow the
// bends alone, not the bends times the frames, and a text that a link writes
// once must not be laid out and kept for each of its edges.
#include <chrono>
#include <cstdint>
#include <string>

#include <cworks/app_error.hpp>
#include <cworks/microtest.hpp>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"

namespace {

/// Generous, for a slow or a loaded machine: a desktop computer needs half a
/// second at most, and needed more than all of this when the time followed the
/// nesting.
constexpr double kSoonSeconds = 8.0;

void check_soon(const std::string& source) {
    const auto started = std::chrono::steady_clock::now();
    CHECK(cdiagram::render(source).height > 0.0);
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
    CHECK(elapsed.count() < kSoonSeconds);
}

/// Why `source` is refused; nothing if it is drawn.
std::string refusal(const std::string& source) {
    const auto started = std::chrono::steady_clock::now();
    std::string why;
    try {
        (void)cdiagram::render(source);
    } catch (const cdiagram::Error& e) {
        CHECK(e.structured() != nullptr && e.structured()->is(cworks::ErrorCode::ValidationFailed));
        if (e.structured() != nullptr) why = e.structured()->summary;
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
    CHECK(elapsed.count() < kSoonSeconds);
    return why;
}

/// `name & name & …`: `count` links for every other end there is.
std::string joined(const std::string& name, int count) {
    std::string out = name;
    for (int i = 1; i < count; ++i) out += " & " + name;
    return out;
}

/// `a0 --> a1 --> …`, `count` nodes.
std::string chain(int count, const std::string& link = " --> ") {
    std::string out = "a0";
    for (int i = 1; i < count; ++i) out += link + "a" + std::to_string(i);
    return out + "\n";
}

std::string repeated(const std::string& line, int count) {
    std::string out;
    for (int i = 0; i < count; ++i) out += line;
    return out;
}

} // namespace

TEST_CASE("bounds: long links inside of 127 nested subgraphs") {
    std::string source = "flowchart TB\n";
    for (int i = 0; i < 127; ++i) source += "subgraph s" + std::to_string(i) + "\n";
    source += chain(14, " ----------> ") + joined("a0", 20) + " --> " + joined("a13", 20) + "\n";
    check_soon(source + repeated("end\n", 127));
}

TEST_CASE("bounds: long links in every one of the nested subgraphs") {
    for (const bool others : {false, true}) {  // …with others beside them
        const int depth = others ? 64 : 115;
        std::string source = "flowchart TB\n";
        for (int i = 0; i < depth; ++i) {
            const std::string n = std::to_string(i);
            source += "subgraph s" + n + "\nt" + n + " ----------> b" + n + "\n";
            if (others) source += "subgraph q" + n + "\nv" + n + " --> w" + n + "\nend\n";
        }
        source += chain(16) + joined("a0", 60) + " --> " + joined("a15", 64) + "\n";
        check_soon(source + repeated("end\n", depth));
    }
}

TEST_CASE("bounds: 1200 transitions inside of 120 nested states") {
    std::string source = "stateDiagram-v2\n";
    for (int i = 0; i < 120; ++i) source += "state c" + std::to_string(i) + " {\n";
    std::uint32_t state = 2024;
    const auto any = [&] {
        state = state * 1664525U + 1013904223U;
        return "n" + std::to_string((state >> 16U) % 80U);
    };
    for (int i = 0; i < 1200; ++i) {
        const std::string from = any();
        source += from + " --> " + any() + "\n";
    }
    source += repeated("}\n", 120);
    check_soon(source);
}

TEST_CASE("bounds: 110 nested frames that are longer than what they hold") {
    std::string source = "flowchart LR\n";
    for (int i = 0; i < 110; ++i) {
        const std::string word(static_cast<std::size_t>(113 - i), 'i');
        source += "subgraph s" + std::to_string(i) + " [\"" + word + " " + word + " " + word + "\"]\n";
    }
    source += chain(18) + joined("a0", 60) + " --> " + joined("a17", 58) + "\n";
    check_soon(source + repeated("end\n", 110));
}

TEST_CASE("bounds: a link's text is not copied without end") {
    const std::string all = joined("a", 64), others = joined("b", 64);
    const std::string text(1200, 'x');
    CHECK_EQ(refusal("flowchart TD\n" + all + " -->|" + text + "| " + others + "\n"),
             std::string("flowchart (line 2): the text of this link would be drawn 4096 times, once on each of its "
                         "edges, and all such texts together have more than 40000 lines: shorten the text, or join "
                         "fewer nodes with one link"));
    // The same for the name of a link, which is not drawn.
    CHECK_EQ(refusal("flowchart TD\n" + all + " " + std::string(20000, 'e') + "@--> " + others + "\n"),
             std::string());
    CHECK_EQ(refusal("flowchart TD\n" + all + " -->|a short text| " + others + "\n"), std::string());
    // A text for a single edge is as long as its author made it.
    std::string lines = "flowchart TD\n";
    for (int i = 0; i < 12; ++i) lines += "a -->|" + repeated("1<br>", 1000) + "1| b\n";
    CHECK_EQ(refusal(lines), std::string());
}

TEST_CASE("bounds: what is too large says of which type it is, and in which line") {
    const std::string bends = "): too many connections pass too many ranks: more than 65536 bends cannot be drawn";
    const auto graph = [](const std::string& head, int nodes, int links, const auto& link) {
        std::string source = head;
        for (int i = 0; i + 1 < nodes; ++i) source += link(i, i + 1);
        for (int i = 0; i < links; ++i) source += link(0, nodes - 1);
        return source;
    };
    const auto join = [](const std::string& between, const std::string& behind) {
        return [=](int a, int b) {
            return "n" + std::to_string(a) + between + "n" + std::to_string(b) + behind + "\n";
        };
    };
    // 199 links from each node to the next, and then 198 bends for each link
    // from the first node to the last: the 331st is one too many.
    CHECK_EQ(refusal(graph("flowchart TD\n", 200, 340, join(" --> ", ""))), "flowchart (line 531" + bends);
    CHECK_EQ(refusal(graph("classDiagram\n", 200, 340, join(" --> ", ""))), "class (line 531" + bends);
    CHECK_EQ(refusal(graph("stateDiagram-v2\n", 200, 340, join(" --> ", ""))), "state (line 531" + bends);
    // Relations with a label have two bends in the rank it stands in.
    const std::string er = refusal(graph("erDiagram\n", 200, 340, join(" ||--|| ", " : x")));
    CHECK(er.rfind("er (line ", 0) == 0 && er.find(bends) != std::string::npos);
    std::string elements = "requirementDiagram\n";
    for (int i = 0; i < 200; ++i) elements += "element n" + std::to_string(i) + " {\n}\n";
    const std::string req = refusal(graph(elements, 200, 340, join(" - traces -> ", "")));
    CHECK(req.rfind("requirementDiagram (line ", 0) == 0 && req.find(bends) != std::string::npos);

    // All parts of a picture share the bends.
    std::string parts = "flowchart TD\n";
    for (const char* p : {"p", "q", "r"}) {
        parts += std::string(p) + "0";
        for (int i = 1; i < 200; ++i) parts += " --> " + (p + std::to_string(i));
        parts += "\n" + repeated(p + std::string("0 --> ") + p + "199\n", 120);
    }
    // Two parts take 240 of the 331 links.
    CHECK_EQ(refusal(parts), "flowchart (line 335" + bends);

    CHECK_EQ(refusal("erDiagram\n" + repeated("a ||--|| b : x\n", 4097)),
             std::string("er (line 4098): more than 4096 connections cannot be drawn"));
    CHECK_EQ(refusal("classDiagram\n" + repeated("a --> b\n", 4097)),
             std::string("class (line 4098): more than 4096 connections cannot be drawn"));
    std::string classes = "classDiagram\n", entities = "erDiagram\n", requirements = "requirementDiagram\n";
    for (int i = 0; i < 1025; ++i) {
        classes += "class n" + std::to_string(i) + "\n";
        entities += "n" + std::to_string(i) + "\n";
        requirements += "element n" + std::to_string(i) + " {\n}\n";
    }
    CHECK_EQ(refusal(classes), std::string("class (line 1026): more than 1024 boxes cannot be drawn"));
    CHECK_EQ(refusal(entities), std::string("er (line 1026): more than 1024 boxes cannot be drawn"));
    CHECK_EQ(refusal(requirements), std::string("requirementDiagram (line 2050): more than 1024 boxes cannot be drawn"));
}
