// ckplots cdiagram — architecture, block and C4 diagrams: bounded work
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Looking for the best way of every line costs more the larger the grid and
// the more lines there are. Past a fixed amount of work the router takes the
// first way it finds, so a dense diagram is still drawn, and soon.
#include <algorithm>
#include <cstdint>
#include <string>

#include <cplot/svg.hpp>
#include <cworks/microtest.hpp>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"
#include "work_meter.hpp"

using ckplots_bounds::repeated;
using ckplots_bounds::Work;
using ckplots_bounds::work_of;

namespace {

/// Of the processor. It takes less than a second; the rest is for slower
/// machines, and for a build with sanitizers.
constexpr double kDenseSeconds = 8.0;
constexpr double kDenseMegabytes = 150.0;

/// `count` pairs of numbers below `among`, always the same ones.
template <class Line>
std::string pairs(int count, int among, Line line) {
    std::uint32_t state = 2024;
    const auto roll = [&](int sides) {
        state = state * 1664525U + 1013904223U;
        return static_cast<int>((state >> 16U) % static_cast<std::uint32_t>(sides));
    };
    std::string out;
    for (int i = 0; i < count; ++i) {
        const int a = roll(among), b = roll(among);
        out += line(std::to_string(a), std::to_string(b), roll(16));
    }
    return out;
}

/// `source` is drawn, in time; its notes, and what refuses it.
std::string check_soon(const std::string& source) {
    cworks::Diagnostics said;
    cdiagram::RenderOptions options;
    options.diagnostics = &said;
    std::string notes;
    const Work work = work_of([&] {
        try {
            notes = cplot::SvgRenderer().render(cdiagram::render(source, options)).empty() ? "nothing" : "";
        } catch (const cdiagram::Error& error) {
            notes = std::string("refused: ") + error.what() + "\n";
        }
    });
    CHECK(work.seconds < kDenseSeconds);
    CHECK(work.megabytes < kDenseMegabytes);
    for (const cworks::Diagnostic& one : said) notes += one.message + "\n";
    return notes;
}

void check_drawn(const std::string& source) {
    CHECK_EQ(check_soon(source).find("refused"), std::string::npos);
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

} // namespace

TEST_CASE("bounds: 2000 connections between 150 services are drawn") {
    std::string source = "architecture-beta\n";
    for (int i = 0; i < 150; ++i) source += "  service s" + std::to_string(i) + "(server)\n";
    check_drawn(source + pairs(2000, 150, [](const std::string& a, const std::string& b, int sides) {
        return "  s" + a + ":" + "LRTB"[sides % 4] + " --> " + "LRTB"[sides / 4] + ":s" + b + "\n";
    }));
}

TEST_CASE("bounds: 1000 blocks with 1000 connections are drawn") {
    std::string source = "block\n  columns 30\n";
    for (int i = 0; i < 1000; ++i) source += "  b" + std::to_string(i) + "\n";
    check_drawn(source + pairs(1000, 1000, [](const std::string& a, const std::string& b, int) {
        return "  b" + a + " --> b" + b + "\n";
    }));
}

TEST_CASE("bounds: 60 blocks in one another are drawn") {
    std::string source = "block\n";
    for (int i = 0; i < 60; ++i) source += "  block:n" + std::to_string(i) + "\n";
    source += "  a\n";
    for (int i = 0; i < 60; ++i) source += "  end\n";
    check_drawn(source);
}

TEST_CASE("bounds: blocks that grow with every level are refused, not drawn a billion wide") {
    // Every column is as wide as the widest, so each level is three times as
    // wide as the one inside it.
    for (const int depth : {20, 60}) {
        std::string source = "block\n";
        for (int i = 0; i < depth; ++i) source += "  block\n  a" + std::to_string(i) + " b" + std::to_string(i) + "\n";
        for (int i = 0; i < depth; ++i) source += "  end\n";
        bool refused = false;
        try {
            (void)cdiagram::render(source);
        } catch (const cdiagram::Error& error) {
            refused = std::string(error.what()).find("too large to be drawn") != std::string::npos;
        }
        CHECK(refused);
    }
}

TEST_CASE("bounds: lines that cross a million times are drawn without gaps, which is said") {
    const std::string said = "the connections cross each other more than 10000 times";
    const auto line = [](const std::string& text) { return [text](int) { return text; }; };
    // Loops around one block: each crosses all the others.
    CHECK(has(check_soon("block\na" + repeated(4096, line("-->a"))), "block: " + said));
    CHECK(has(check_soon("C4Context\nSystem(a, \"A\")\n" + repeated(4096, line("Rel(a,a,\"x\")\n"))), "c4: " + said));
    CHECK(has(check_soon("architecture-beta\nservice a(server)\n" + repeated(4096, line("a:R--L:a\n"))),
              "architecture: " + said));
    std::string source = "architecture-beta\n";
    for (int i = 0; i < 30; ++i) source += "  service s" + std::to_string(i) + "(server)\n";
    CHECK(has(check_soon(source + pairs(1200, 30, [](const std::string& a, const std::string& b, int sides) {
                  return "s" + a + ":" + "LRTB"[sides % 4] + "--" + "LRTB"[sides / 4] + ":s" + b + "\n";
              })),
              "architecture: " + said));
    // A few hundred lines still show which of them passes over another.
    CHECK(!has(check_soon("block\na" + repeated(100, line("-->a"))), said));
}

TEST_CASE("bounds: a thousand services that four thousand lines want side by side") {
    std::string source = "architecture-beta\n";
    for (int i = 0; i < 1000; ++i) source += "service s" + std::to_string(i) + "(server)\n";
    // Around one of them, all behind each other, and every way at once.
    check_drawn(source + repeated(2600, [](int i) {
                    return std::string("s0:") + "LRTB"[i % 4] + "--" + "RLBT"[i % 4] + ":s" + std::to_string(i % 999 + 1) + "\n";
                }));
    check_drawn(source + pairs(2400, 1000, [](const std::string& a, const std::string& b, int sides) {
                    const auto [first, second] = std::minmax({std::stoi(a), std::stoi(b)});
                    return "s" + std::to_string(first) + ":" + "RB"[sides % 2] + "--" + "LT"[sides % 2] + ":s" +
                           std::to_string(second) + "\n";
                }));
    check_drawn(source + pairs(2400, 1000, [](const std::string& a, const std::string& b, int sides) {
                    return "s" + a + ":" + "LRTB"[sides % 4] + "--" + "LRTB"[sides / 4] + ":s" + b + "\n";
                }));
}

TEST_CASE("bounds: four thousand lines side by side, with labels") {
    check_drawn("block\na b\n" + repeated(4096, [](int) { return std::string("a--\"x\"-->b\n"); }));
    // Every one of the labels is moved, and each looks for a place among the
    // others and all lines. Beside straight lines they find one; around loops
    // they would look for it much longer.
    const std::string left = "more labels are moved than can be placed";
    const auto moved = [](const std::string& ends, const std::string& by) {
        return "C4Context\nSystem(a, \"A\")\nSystem(b, \"B\")\n" +
               repeated(4090, [&](int) { return "Rel(" + ends + ",\"x\")\n"; }) + "UpdateRelStyle(" + ends + "," + by +
               ")\n";
    };
    CHECK_EQ(check_soon(moved("a,b", "$offsetX=\"4\",$offsetY=\"4\"")), std::string());
    CHECK(has(check_soon(moved("a,a", "$offsetX=\"0\",$offsetY=\"30\"")), left));
}

TEST_CASE("bounds: thousands of lines through frames inside frames") {
    std::string nested = "block\nx y\n", groups = "architecture-beta\n";
    for (int i = 0; i < 60; ++i) nested += "block:g" + std::to_string(i) + "[\"Title\"]\n";
    nested += "a b\n" + repeated(60, [](int) { return std::string("end\n"); }) + "z\n";
    for (int i = 0; i < 120; ++i) {
        const std::string id = std::to_string(i);
        groups += "group g" + id + "(cloud)[G]" + (i > 0 ? " in g" + std::to_string(i - 1) : "") + "\n";
        groups += "service s" + id + "(server) in g" + id + "\n";
    }
    const auto check_named = [](const std::string& outcome, const std::string& type) {
        // Drawn or refused, that depends on the limit; but a refusal says why.
        if (has(outcome, "refused")) CHECK(has(outcome, "refused: " + type + " (line ") && has(outcome, " steps"));
    };
    check_named(check_soon(nested + pairs(4000, 5, [](const std::string& a, const std::string& b, int) {
                    return std::string(1, "xyzab"[a[0] - '0']) + "-->" + "xyzab"[b[0] - '0'] + "\n";
                })),
                "block");
    check_named(check_soon(groups + pairs(3000, 120, [](const std::string& a, const std::string& b, int) {
                    return "s" + a + ":R-->L:s" + b + "\n";
                })),
                "architecture");
}
