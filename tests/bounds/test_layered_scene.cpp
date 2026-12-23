// ckplots cdiagram — flowcharts and their relatives: how much picture they make
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Links between frames make every way in the picture longer, and a link of
// many nodes repeats its text on each of its edges. Each of the two has an end,
// but a picture with both held as much memory as they do together. So the bends
// and the repeated lines of text have one limit, and what the picture is made
// from is given back before the next part of it takes its memory.
#include <functional>
#include <string>

#include <cplot/svg.hpp>
#include <cworks/app_error.hpp>
#include <cworks/microtest.hpp>

#include "cdiagram/error.hpp"
#include "cdiagram/render.hpp"
#include "work_meter.hpp"

using ckplots_bounds::repeated;
using ckplots_bounds::Work;
using ckplots_bounds::work_of;

namespace {

constexpr double kSeconds = 8.0;  ///< it takes a tenth of this

/// Why `source` is refused; nothing if it is drawn.
std::string refusal(const std::string& source) {
    CHECK(source.size() <= 65536);
    std::string why;
    const Work work = work_of([&] {
        try {
            (void)cplot::SvgRenderer().render(cdiagram::render(source));
        } catch (const cdiagram::Error& e) {
            CHECK(e.structured() != nullptr && e.structured()->is(cworks::ErrorCode::ValidationFailed));
            if (e.structured() != nullptr) why = e.structured()->summary;
        }
    });
    CHECK(work.seconds < kSeconds);
    return why;
}

std::string number(int i) { return std::to_string(i); }

/// How a type writes frames, and what joins two names.
struct Notation {
    std::string head, frame, open, close, link, behind;
};
const Notation kFlowchart{"flowchart TB\n", "subgraph ", "\n", "end\n", " --> ", "\n"};
const Notation kStates{"stateDiagram-v2\n", "state ", " {\n", "}\n", " --> ", "\n"};
const Notation kEntities{"erDiagram\n", "subgraph ", "\n", "end\n", " ||--|| ", " : x\n"};

constexpr int kFrames = 16;
constexpr int kSide = 45;

/// The `i`-th of the names in the frames, one of each frame in turn.
std::string member(int i) { return "a" + number(i % kFrames) + "x" + number(i % 3); }

/// 16 frames of three each, and `links` links between the frames.
std::string frames(const Notation& type, int links) {
    return type.head +
           repeated(kFrames,
                    [&](int f) {
                        return type.frame + "g" + number(f) + type.open +
                               repeated(3, [&](int i) { return "a" + number(f) + "x" + number(i) + "\n"; }) + type.close;
                    }) +
           repeated(links, [&](int i) {
               return "g" + number(i % kFrames) + type.link + "g" + number((i * 7 + 1) % kFrames) + type.behind;
           });
}

/// One statement that joins 45 names with 45 others: 2025 edges, with a text
/// of `lines` lines on each.
using Name = std::function<std::string(int)>;
std::string joined(int lines, const Name& from, const Name& to) {
    const auto all = [](const Name& name) {
        return repeated(kSide, [&](int i) { return (i > 0 ? " & " : "") + name(i); });
    };
    const std::string text = repeated(lines, [](int i) { return std::string(i > 0 ? "<br>x" : "x"); });
    return all(from) + " -->|" + text + "| " + all(to) + "\n";
}
std::string next_member(int i) { return member(i + 1); }

/// The same edges, each with a statement of its own.
std::string one_by_one(const Notation& type) {
    return repeated(kSide * kSide, [&](int i) {
        return member(i / kSide) + type.link + member(i % kSide + 1) + type.behind;
    });
}

/// The picture and its SVG fit into a few times the size of the SVG.
void check_lean(const std::string& source) {
    CHECK(source.size() <= 65536);
    std::size_t size = 0;
    const Work work = work_of([&] { size = cplot::SvgRenderer().render(cdiagram::render(source)).size(); });
    CHECK(size > 10000000);
    CHECK(work.megabytes < 4.5 * static_cast<double>(size) / 1e6);
    CHECK(work.seconds < kSeconds);
}

} // namespace

TEST_CASE("bounds: long ways between frames do not add up in memory") {
    // The points of its lines are what such a picture has most of. They were
    // held up to six times, and the text of the SVG four times.
    check_lean(frames(kFlowchart, 400) + joined(1, member, next_member));
    check_lean(frames(kStates, 400) + one_by_one(kStates));
    check_lean(frames(kEntities, 400) + one_by_one(kEntities));
}

TEST_CASE("bounds: bends and repeated lines of text have one limit") {
    // Each of the two alone is drawn, the texts of 2025 edges and their ways.
    CHECK_EQ(refusal(frames(kFlowchart, 164) + joined(1, member, next_member)), std::string());
    const auto one = [](const std::string& name) { return [=](int) { return name; }; };
    CHECK_EQ(refusal("flowchart TB\n" + joined(14, one("a"), one("b"))), std::string());
    CHECK_EQ(refusal(frames(kFlowchart, 164) + joined(14, member, next_member)),
             std::string("flowchart (line 246): too many connections pass too many ranks: more than 65536 bends and "
                         "repeated lines of text cannot be drawn"));
}
