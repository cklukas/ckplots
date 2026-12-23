// ckplots cdiagram — architecture, block and C4 diagrams: bounded work
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Looking for the best way of every line costs more the larger the grid and
// the more lines there are. Past a fixed amount of work the router takes the
// first way it finds, so a dense diagram is still drawn, and soon.
#include <chrono>
#include <cstdint>
#include <string>

#include <cworks/microtest.hpp>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"

namespace {

/// Generous, for a loaded machine: it takes a quarter of this at most.
constexpr double kDenseSeconds = 30.0;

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

void check_drawn(const std::string& source) {
    const auto started = std::chrono::steady_clock::now();
    CHECK(cdiagram::render(source).height > 0.0);
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
    CHECK(elapsed.count() < kDenseSeconds);
}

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
