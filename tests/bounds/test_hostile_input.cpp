// ckplots cdiagram — hostile and very large sources: work in proportion
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Text that opens something at every step, whose end is looked for far ahead
// and is not there. Each of these would take minutes, or the stack, if a step
// looked at the whole statement again or called itself.
#include <string>
#include <vector>

#include <cworks/microtest.hpp>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"
#include "dag_layout.hpp"
#include "source.hpp"
#include "work_meter.hpp"

using cdiagram::DiagramType;
using cdiagram::detail::DagEdge;
using cdiagram::detail::DagGraph;
using cdiagram::detail::DagNodeSize;
using ckplots_bounds::work_of;

namespace {

constexpr double kLayout = 200.0; ///< million steps to lay out a graph

/// What `read` does with a source grows no faster than the source: `make(2)`
/// is twice as long as `make(1)`, and takes about twice as many steps. Four
/// times as many mean that every step looks at all of it.
template <class Make, class Read>
void check_in_proportion(const std::string& name, Make make, Read read) {
    const std::string half = make(1), whole = make(2);
    const double few = work_of([&] { read(half); }).megasteps;
    const double twice = work_of([&] { read(whole); }).megasteps;
    microtest::check(twice <= 2.6 * few + 0.1, __FILE__, __LINE__,
                     (name + ": " + std::to_string(few) + " million steps, and " + std::to_string(twice) +
                      " for twice the text")
                         .c_str());
}

/// `piece` again and again, 150 KB for each `part`.
std::string filled(const std::string& start, const std::string& piece, std::size_t parts) {
    std::string out = start;
    while (out.size() < 150000 * parts) out += piece;
    return out;
}

double layout(const DagGraph& graph) {
    return work_of([&] { CHECK(cdiagram::detail::layout_dag(graph, {}).width > 0.0); }).megasteps;
}

} // namespace

#ifdef CKPLOTS_COUNTS_STEPS
TEST_CASE("the steps of the library are counted, and are the same each time") {
    const auto steps = [] {
        return work_of([] { (void)cdiagram::render("flowchart TD\nA --> B\nB --> C\n"); }).megasteps;
    };
    (void)steps();  // what is made once, on first use
    const double first = steps();
    CHECK(first > 0.001);
    CHECK_EQ(steps(), first);
}
#endif

TEST_CASE("quotes and brackets nobody closes do not make reading slow") {
    for (const DiagramType type : {DiagramType::Flowchart, DiagramType::Class, DiagramType::Sequence})
        for (const char* piece : {"[\n", "[[)", "A[\"x\n", "A[(\n", "|a", "A|\"", "\"a", "\"`a\n", "\"`x\" ",
                                  "a\"[x\"\n", "[\n(\n[\n)\n", "((((()\n", "title a\n"}) {
            check_in_proportion(
                piece, [&](std::size_t parts) { return filled("header\n", piece, parts); },
                [&](const std::string& source) {
                    CHECK(!cdiagram::detail::Document(source, type, {}).statements().empty());
                });
        }
}

TEST_CASE("hostile flowcharts take work in proportion") {
    for (const char* piece : {"A[a( b [ ] & ", "A <-- B ", "A-->", "A[(x] & ", "A[\"`x\"] & ", "@", "a@",
                              "A -- ==== ", "A@{ a: \"x", "A & ", "[", "A((", "-", "=", ".", "A[/x] & "}) {
        check_in_proportion(
            piece, [&](std::size_t parts) { return filled("flowchart TD\n ", piece, parts); },
            [](const std::string& source) {
                try {
                    (void)cdiagram::render(source);
                } catch (const cdiagram::Error&) {
                    // Refusing it is as good as drawing it.
                }
            });
    }
}

namespace {

/// `begin`, `piece` thousands of times, and `end`.
struct Body {
    std::string begin, piece;
    int thousands;
    std::string end = {};
};

void check_bodies(const std::string& head, const std::vector<Body>& bodies) {
    for (const Body& body : bodies)
        check_in_proportion(
            head + ": " + body.begin + body.piece + "...",
            [&](int parts) {
                return head + "\n" + body.begin +
                       ckplots_bounds::repeated(500 * body.thousands * parts, [&](int) { return body.piece; }) +
                       body.end + "\n";
            },
            [](const std::string& source) { (void)cdiagram::check(source); });
}

} // namespace

TEST_CASE("hostile class and ER diagrams take work in proportion") {
    check_bodies("classDiagram", {{"", "}", 50},
                                  {"", "class A{}", 20},
                                  {"class A~", "x~", 50},
                                  {"", "namespace a{", 20, "class A"},
                                  {"class A{", "{", 50},
                                  {"A : ", "(", 50},
                                  {"A : ", "~a", 50},
                                  {"", "A.", 50, "A"},
                                  {"namespace ", "a.", 20, "a { class A }"},
                                  {"", "`", 50},
                                  {"", "A\"", 50}});
    check_bodies("erDiagram", {{"", "}", 50},
                               {"", "A{}", 20},
                               {"A{", "(", 50},
                               {"A{", "( ", 25},
                               {"A{", "~a", 50},
                               {"A{", "a~b ", 20},
                               {"A{", "a b ", 20, "}"},
                               {"", "subgraph a\n", 20, "A"},
                               {"\"", "\"", 50},
                               {"", "A.", 50, "A"},
                               {"", "A[", 50},
                               {"A", ":::a", 30},
                               {"A ||--|| ", "one or ", 30},
                               {"A{", "x\"", 40}});
}

TEST_CASE("the largest graphs the layout accepts are laid out with bounded work") {
    const DagNodeSize box{60.0, 30.0};
    const auto labelled = [](int from, int to) {
        DagEdge edge{from, to};
        edge.label = DagNodeSize{80.0, 16.0};
        return edge;
    };
    DagGraph chain;  // a thousand nodes in a row, each with a label
    chain.nodes = std::vector<DagNodeSize>(1024, box);
    for (int i = 0; i + 1 < 1024; ++i) chain.edges.push_back(labelled(i, i + 1));
    CHECK(layout(chain) < kLayout);

    DagGraph star;  // everything from one node
    star.nodes = std::vector<DagNodeSize>(1024, box);
    for (int i = 1; i < 1024; ++i) star.edges.push_back(labelled(0, i));
    CHECK(layout(star) < kLayout);

    DagGraph dense;  // 4,096 lines, most of them many ranks long
    dense.nodes = std::vector<DagNodeSize>(200, box);
    for (int k = 0; k < 4096; ++k) dense.edges.push_back({k % 199, k % 199 + 1 + k % 7 % (199 - k % 199)});
    CHECK(layout(dense) < kLayout);
}
