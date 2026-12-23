// ckplots cdiagram — flowcharts and their relatives: bounded work
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A few hundred bytes can ask a layered layout for a lot: `a & b --> c & d` is
// four edges, a link across many ranks bends in each of them, and every bend
// lies in as many frames as there are around it. The time must follow the
// bends alone, not the bends times the frames.
#include <chrono>
#include <cstdint>
#include <string>

#include <cworks/microtest.hpp>

#include "cdiagram/render.hpp"

namespace {

/// Generous, for a loaded machine: each of these takes a tenth of it at most,
/// and took more than all of it when the work was not bounded.
constexpr double kSoonSeconds = 5.0;

void check_soon(const std::string& source) {
    const auto started = std::chrono::steady_clock::now();
    CHECK(cdiagram::render(source).height > 0.0);
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
    CHECK(elapsed.count() < kSoonSeconds);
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

TEST_CASE("bounds: 600 transitions inside of 100 nested states") {
    std::string source = "stateDiagram-v2\n";
    for (int i = 0; i < 100; ++i) source += "state c" + std::to_string(i) + " {\n";
    std::uint32_t state = 2024;
    const auto any = [&] {
        state = state * 1664525U + 1013904223U;
        return "n" + std::to_string((state >> 16U) % 80U);
    };
    for (int i = 0; i < 600; ++i) {
        const std::string from = any();
        source += from + " --> " + any() + "\n";
    }
    source += repeated("}\n", 100);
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
