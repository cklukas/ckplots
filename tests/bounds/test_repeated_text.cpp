// ckplots cdiagram — what is written once and drawn often: bounded work
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A statement can name a thousand elements and, behind them, a style, an
// address or a thousand classes for each. The source grows with the sum of the
// two, a copy for every element with their product: 10 KB took gigabytes. So
// what is written once is held once, and what the picture has to repeat has a
// limit.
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

constexpr double kSeconds = 5.0;      ///< it takes a tenth of this
constexpr double kShort = 0.5;        ///< for what takes some milliseconds, and a second or two when it looks twice
constexpr double kMegabytes = 150.0;  ///< for the picture and its SVG

/// `source` is drawn and written as SVG within the limits; its notes.
std::string check_drawn(const std::string& source, double seconds = kSeconds) {
    CHECK(source.size() <= 65536);
    cworks::Diagnostics said;
    cdiagram::RenderOptions options;
    options.diagnostics = &said;
    std::size_t size = 0;
    const Work work = work_of([&] { size = cplot::SvgRenderer().render(cdiagram::render(source, options)).size(); });
    CHECK(size > 0);
    CHECK(work.seconds < seconds);
    CHECK(work.megabytes < kMegabytes);
    std::string notes;
    for (const cworks::Diagnostic& one : said) notes += one.message + "\n";
    return notes;
}

/// a, b, … z, ab, bb, …: `count` short names, each different.
std::string name(int i) {
    std::string out;
    do {
        out += static_cast<char>('a' + i % 26);
        i /= 26;
    } while (i > 0);
    return out + "0";
}

std::string names(int count, const std::string& between) {
    return repeated(count, [&](int i) { return (i > 0 ? between : "") + name(i); });
}

} // namespace

TEST_CASE("bounds: a statement that gives a thousand classes to a thousand elements") {
    const std::string elements = names(6000, ","), classes = names(6000, ",");
    const std::string note = "no classDef defines the class 'a0'";
    CHECK(check_drawn("classDiagram\nclass a0\nclassDef b0 fill:#f00\ncssClass \"" + elements + "\" " + classes)
              .find(note) != std::string::npos);
    CHECK(check_drawn("erDiagram\na0\nclassDef b0 fill:#f00\nclass " + elements + " " + classes).find(note) !=
          std::string::npos);
    CHECK(check_drawn("flowchart LR\na0\nclassDef b0 fill:#f00\nclass " + elements + " " + classes).find(note) !=
          std::string::npos);
    CHECK(check_drawn("stateDiagram-v2\na0\nclassDef b0 fill:#f00\nclass " + elements + " " + classes).find(note) !=
          std::string::npos);
    CHECK(check_drawn("requirementDiagram\nelement a0 {\n}\nclass " + elements + " " + classes).find(note) !=
          std::string::npos);
    CHECK(check_drawn("block\na0\nclassDef b0 fill:#f00\nclass " + elements + " " + classes).find(note) !=
          std::string::npos);
    // The same names over and over.
    const std::string again = repeated(16000, [](int) { return std::string("a,"); });
    (void)check_drawn("classDiagram\nclass a\nclassDef x fill:#f00\ncssClass \"" + again + "a\" " + again + "x");
    (void)check_drawn("flowchart LR\na\nclassDef x fill:#f00\nclass " + again + "a " + again + "x");
}

TEST_CASE("bounds: an element with thousands of class statements and as many links") {
    // Every link asks for its style.
    (void)check_drawn("flowchart LR\n" + repeated(1500, [](int) { return std::string("a e1@--> b\n"); }) +
                      repeated(4000, [](int) { return std::string("class e1 x\n"); }) + "classDef x stroke:#f00\n");
}

TEST_CASE("bounds: a dash pattern has at most 16 numbers") {
    const std::string nodes = "flowchart LR\n" + names(1000, ";") + "\nclassDef default stroke-dasharray:";
    CHECK(check_drawn(nodes + repeated(29000, [](int) { return std::string("1 "); }))
              .find("a stroke-dasharray of 29000 numbers, where 16 are the most") != std::string::npos);
    CHECK_EQ(check_drawn(nodes + repeated(16, [](int) { return std::string("1 "); })), std::string());
}

TEST_CASE("bounds: the addresses of all links take at most a megabyte") {
    const std::string left_out = "the addresses and tooltips of all links together take more than 1 MB";
    const std::string address = "\"https://example.org/" + std::string(50000, 'a') + "\"";
    const std::string all = names(1000, ",");
    CHECK(check_drawn("flowchart LR\n" + names(1000, "\n") + "\nclick " + all + " " + address).find(left_out) !=
          std::string::npos);
    CHECK(check_drawn("flowchart LR\n" + names(1000, "\n") + "\nclick " + all + " \"https://example.org\" " + address)
              .find(left_out) != std::string::npos);
    CHECK(check_drawn("gantt\ndateFormat YYYY-MM-DD\n" +
                      repeated(400, [](int i) { return "t :" + name(i) + ", 2026-01-01, 1d\n"; }) + "click " +
                      names(400, ",") + " href " + address)
              .find(left_out) != std::string::npos);
    CHECK(check_drawn("journey\n" + repeated(1000, [](int) { return std::string("a: 1: Me\n"); }) + "click a " + address)
              .find(left_out) != std::string::npos);
    // An address that every node has, and a long one that one node has, are drawn.
    CHECK_EQ(check_drawn("flowchart LR\n" + all + "\nclick " + all + " \"https://example.org/page\"").find(left_out),
             std::string::npos);
    CHECK_EQ(check_drawn("flowchart LR\na\nclick a " + address), std::string());
}

TEST_CASE("bounds: the text of a packet field that covers a thousand rows") {
    const std::string head = "---\nconfig:\n  packet:\n    bitsPerRow: 64\n---\npacket-beta\n0-65535: \"";
    (void)check_drawn(head + repeated(9000, [](int) { return std::string("x y "); }) + "\"");
    (void)check_drawn(head + std::string(60000, 'x') + "\"");
}

TEST_CASE("bounds: a comment in a label that never ends") {
    (void)check_drawn("flowchart LR\na[\"" + repeated(15000, [](int) { return std::string("<!--"); }) + "\"]", kShort);
}

TEST_CASE("bounds: a thousand nodes aligned one to the next") {
    for (const bool closed : {false, true}) {
        const std::string source =
            "---\nplacement:\n  objects:\n" + repeated(1000, [&](int i) {
                const std::string to = i + 1 < 1000 ? name(i + 1) : closed ? name(0) : "";
                return to.empty() ? std::string() : "    " + name(i) + ": {align: {to: " + to + ", axis: x}}\n";
            }) + "---\nflowchart LR\n" + names(1000, "\n");
        CHECK_EQ(check_drawn(source, kShort).find("circular alignment") != std::string::npos, closed);
    }
}
