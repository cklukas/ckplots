// ckplots cdiagram — input bounds: oversized numbers fail fast, never hang
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Packet bit ranges, block columns, Gantt dates and spans and the layered
// graph layout each turn a number from the source into a loop count or an
// allocation. Unbounded, `packet-beta` with `0-2147483647` or a Gantt task
// of `100000000000d` ran for minutes; bounded, they are a ValidationFailed
// refusal before any geometry is built. Each limit is checked just past
// its edge, and at its edge where the edge itself is cheap to render.
//
// These cases run in their own CTest entry with a short TIMEOUT, so a lost
// bound shows up as a timeout instead of a stalled suite.
#include <chrono>
#include <string>

#include <cworks/app_error.hpp>
#include <cworks/microtest.hpp>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"

using cdiagram::render;

namespace {

/// Seconds any single refusal below may take. The refusals happen before
/// layout, so they take milliseconds; the margin is for a loaded CI runner.
constexpr double kFastSeconds = 5.0;

/// Render `source` and return the structured refusal, checking that it was a
/// cdiagram::Error and that it arrived quickly. An accepted source returns
/// an AppError whose code is not ValidationFailed, which fails the caller.
cworks::AppError refusal(const std::string& source) {
    const auto started = std::chrono::steady_clock::now();
    cworks::AppError out;
    bool thrown = false;
    try {
        (void)render(source);
    } catch (const cdiagram::Error& e) {
        thrown = true;
        if (e.structured() != nullptr) out = *e.structured();
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
    CHECK(thrown);
    CHECK(elapsed.count() < kFastSeconds);
    return out;
}

/// `source` is refused as invalid input with a summary containing `needle`.
void check_refused(const std::string& source, const std::string& needle) {
    const cworks::AppError error = refusal(source);
    CHECK(error.is(cworks::ErrorCode::ValidationFailed));
    CHECK(error.summary.find(needle) != std::string::npos);
}

/// A flowchart of `count` lines produced by `line(i)`.
template <class Line>
std::string flowchart(int count, Line line) {
    std::string source = "flowchart TD\n";
    for (int i = 0; i < count; ++i) source += line(i);
    return source;
}

} // namespace

TEST_CASE("bounds: the reported packet and Gantt hangs fail fast") {
    check_refused("packet-beta\n0-2147483647: \"A\"\n", "bit positions must not exceed 65535");
    check_refused("gantt\nBig :2026-01-01, 100000000000d\n", "ends after the year 9999");
}

TEST_CASE("bounds: packet bit positions stop at 65535") {
    check_refused("packet-beta\n0-70000: \"A\"\n", "bit positions must not exceed 65535");
    check_refused("packet-beta\n65536: \"A\"\n", "bit positions must not exceed 65535");
    // 65535 is legal; 64 rows of 1024 bits is within the row bound.
    const std::string edge = "---\nconfig:\n  packet:\n    bitsPerRow: 1024\n---\n"
                             "packet-beta\n0-65535: \"All\"\n";
    CHECK(render(edge).width > 0.0);
}

TEST_CASE("bounds: packet bitsPerRow lies between 1 and 1024") {
    const std::string fields = "packet-beta\n0-31: \"A\"\n";
    for (const char* bits : {"0", "0.5", "-8", "1025", "1e9"}) {
        check_refused("---\nconfig:\n  packet:\n    bitsPerRow: " + std::string(bits) + "\n---\n" +
                          fields,
                      "bitsPerRow must be between 1 and 1024");
    }
    for (const char* bits : {"1", "1024"}) {
        CHECK(render("---\nconfig:\n  packet:\n    bitsPerRow: " + std::string(bits) + "\n---\n" +
                     fields)
                  .width > 0.0);
    }
}

TEST_CASE("bounds: a packet has at most 1024 rows") {
    // Bit 40000 at the default 32 bits per row is row 1251.
    check_refused("packet-beta\n0-40000: \"A\"\n", "exceeds 1024 rows");
    // 1024 rows of one bit: bits 0-1023. One more bit is row 1025.
    const std::string one_bit = "---\nconfig:\n  packet:\n    bitsPerRow: 1\n---\npacket-beta\n";
    check_refused(one_bit + "0-1024: \"A\"\n", "exceeds 1024 rows");
    CHECK(render(one_bit + "0-1023: \"A\"\n").height > 0.0);
}

TEST_CASE("bounds: block columns and spans stop at 1024") {
    check_refused("block-beta\ncolumns 2147483648\nA\n", "block: exceeds 1024 columns");
    check_refused("block-beta\ncolumns 1025\nA\n", "block: exceeds 1024 columns");
    check_refused("block-beta\ncolumns 4\nA:2000\n", "block: span exceeds 1024 columns");
    check_refused("block-beta\ncolumns 4\nA:1025\n", "block: span exceeds 1024 columns");
    CHECK(render("block-beta\ncolumns 1024\nA:1024\n").width > 0.0);
}

TEST_CASE("bounds: Gantt dates lie in the years 1 to 9999") {
    check_refused("gantt\ndateFormat YYYY-MM-DD\nOld :0000-01-01, 1d\n",
                  "year 0 is not between 1 and 9999");
    check_refused("gantt\ndateFormat YYYY-MM-DD\nLate :10000-01-01, 1d\n",
                  "neither 'after <id>' nor a date in the format 'YYYY-MM-DD'");
    check_refused("gantt\ndateFormat YYYY-MM-DD\nOdd :2026-13-01, 1d\n",
                  "month 13 is not between 1 and 12");
    check_refused("gantt\ndateFormat YYYY-MM-DD\nOdd :2026-01-32, 1d\n",
                  "day 32 is not between 1 and 31");
    CHECK(render("gantt\ndateFormat YYYY-MM-DD\nFirst :0001-01-01, 1d\n").width > 0.0);
    CHECK(render("gantt\ndateFormat YYYY-MM-DD\nLast :9999-12-30, 1d\n").width > 0.0);
}

TEST_CASE("bounds: a Gantt chart may span the whole calendar") {
    // The work of a chart follows its tasks and its width, never the time
    // between two dates: not for the ticks, and not for excluded days.
    CHECK(render("gantt\ndateFormat YYYY-MM-DD\nexcludes weekends 2026-01-01\n"
                 "A :0001-01-01, 1d\nB :1000-01-01, 6000y\nC :9999-01-01, 1d\n")
              .width > 0.0);
    check_refused("gantt\ndateFormat YYYY-MM-DD\nexcludes sunday monday tuesday wednesday thursday "
                  "friday saturday\nNever :2026-01-01, 1d\n",
                  "too few days are not excluded");
}

TEST_CASE("bounds: ten thousand Gantt tasks, packed into rows or drawn as markers") {
    std::string packed = "---\ndisplayMode: compact\n---\ngantt\ndateFormat YYYY-MM-DD\n";
    std::string markers = "gantt\ndateFormat YYYY-MM-DD\n";
    for (int i = 0; i < 10'000; ++i) {
        const std::string start = std::to_string(1000 + i % 8000) + "-01-01, ";
        packed += "Task :" + start + std::to_string(1 + i % 50) + "y\n";
        markers += "Mark :vert, " + start + "0d\n";
    }
    for (const std::string& source : {packed, markers}) {
        const auto started = std::chrono::steady_clock::now();
        CHECK(render(source).height > 0.0);
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
        CHECK(elapsed.count() < kFastSeconds);
    }
}

TEST_CASE("bounds: a Gantt chart whose tasks all wait for all others") {
    std::string source = "gantt\ndateFormat YYYY-MM-DD\nT0 :t0, 2026-01-01, 1d\n";
    std::string ids = " t0";
    for (int i = 1; i < 1000; ++i) {
        const std::string id = "t" + std::to_string(i);
        source += "T :" + id + ", after" + ids + ", 1d\n";
        ids += " " + id;
    }
    const auto started = std::chrono::steady_clock::now();
    CHECK(render(source).height > 0.0);
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
    CHECK(elapsed.count() < kFastSeconds);
}

TEST_CASE("bounds: a layered graph has at most 1024 nodes") {
    check_refused(flowchart(1025, [](int i) { return "  n" + std::to_string(i) + "\n"; }),
                  "graph exceeds 1024 nodes, 4096 edges, or 128 clusters");
}

TEST_CASE("bounds: a layered graph has at most 4096 edges") {
    check_refused(flowchart(4097, [](int) { return std::string("  a --> b\n"); }),
                  "graph exceeds 1024 nodes, 4096 edges, or 128 clusters");
}

TEST_CASE("bounds: a layered graph has at most 128 clusters") {
    check_refused(flowchart(129,
                            [](int i) {
                                const std::string id = std::to_string(i);
                                return "  subgraph s" + id + "\n    n" + id + "\n  end\n";
                            }),
                  "graph exceeds 1024 nodes, 4096 edges, or 128 clusters");
}

TEST_CASE("bounds: a layered graph has at most 65536 routing points") {
    // A chain of 200 ranks and 400 links from its first node to its last:
    // each link needs one routing point per rank it crosses, 198 of them.
    std::string source = flowchart(199, [](int i) {
        return "  c" + std::to_string(i) + " --> c" + std::to_string(i + 1) + "\n";
    });
    for (int i = 0; i < 400; ++i) source += "  c0 --> c199\n";
    check_refused(source, "graph exceeds 65536 routing points");
}

namespace {

/// `count` pieces made by `piece(i)`, one after the other.
template <class Piece>
std::string repeated(int count, Piece piece) {
    std::string out;
    for (int i = 0; i < count; ++i) out += piece(i);
    return out;
}

/// Rendering `source` ends in time, whether with a picture or a refusal.
void check_quick(const std::string& source) {
    const auto started = std::chrono::steady_clock::now();
    try {
        (void)render(source);
    } catch (const cdiagram::Error&) {
        // Refused; what counts here is that it did not take long.
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
    CHECK(elapsed.count() < kFastSeconds);
}

} // namespace

TEST_CASE("bounds: a state diagram has at most 1024 states, 128 composite states and 4096 transitions") {
    const std::string head = "stateDiagram-v2\n";
    check_refused(head + repeated(1025, [](int i) { return "s" + std::to_string(i) + "\n"; }),
                  "state (line 1026): more than 1024 states");
    check_refused(head + repeated(129, [](int i) { return "state s" + std::to_string(i) + " {\na\n}\n"; }),
                  "more than 128 composite states");
    check_refused(head + repeated(4097, [](int) { return std::string("a --> b\n"); }), "more than 4096 transitions");
    check_refused(head + repeated(1025, [](int) { return std::string("note right of a : x\n"); }), "more than 1024 notes");
    // A state with notes beside it takes a place among the composite states.
    check_refused(head + repeated(129, [](int i) { return "note right of s" + std::to_string(i) + " : x\n"; }),
                  "states with notes beside them");
}

TEST_CASE("bounds: state diagrams built to be slow are not") {
    const std::string head = "stateDiagram-v2\n";
    // Nested, never closed, and closed too often.
    check_quick(head + repeated(120, [](int i) { return "state s" + std::to_string(i) + " {\n"; }) + "a --> b\n");
    check_quick(head + repeated(200000, [](int) { return std::string("state a {\n"); }));
    check_quick(head + "a\n" + std::string(200000, '}'));
    // Notes that end nowhere, or all at the same place.
    check_quick(head + repeated(1000, [](int) { return std::string("note right of a\n"); }) + "end note\n");
    check_quick(head + repeated(200000, [](int) { return std::string("end note\n"); }) + "a\n");
    check_quick(head + "note right of a\n" + repeated(100000, [](int) { return std::string("title x\n"); }) + "a\n");
    // Long statements.
    check_quick(head + "a : " + std::string(200000, ';') + "\n");
    check_quick(head + "a : " + std::string(200000, '}') + "\n");
    check_quick(head + "state x {\na : " + repeated(50000, [](int) { return std::string("};"); }) + "\n");
    check_quick(head + "a" + repeated(4000, [](int) { return std::string(" --> a"); }) + "\n");
    check_quick(head + "a" + repeated(50000, [](int) { return std::string(":::b"); }) + "\n");
    check_quick(head + "class " + repeated(50000, [](int) { return std::string("a,"); }) + "a b\n");
    // Notes, loops and transitions back to the frame in the hundreds.
    check_quick(head + repeated(500, [](int) { return std::string("note right of a : x\na --> a : y\n"); }));
    check_quick(head + "state x {\n" +
                repeated(400, [](int i) { return "x --> s" + std::to_string(i % 40) + " : y\n"; }) + "}\n");
    check_quick(head + repeated(100, [](int i) { return "a" + std::to_string(i) + " --> b\n--\n"; }));
}
