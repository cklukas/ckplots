// ckplots cdiagram — flowcharts and their relatives: how much picture they make
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Links between frames make every way in the picture longer. How many bends
// there may be has an end, but all that they are made from was kept until the
// picture was finished. It is given back before the next part of the picture
// takes its memory.
#include <functional>
#include <string>

#include <cplot/svg.hpp>
#include <cworks/microtest.hpp>

#include "cdiagram/render.hpp"
#include "work_meter.hpp"

using ckplots_bounds::repeated;
using ckplots_bounds::Work;
using ckplots_bounds::work_of;

namespace {

constexpr double kSeconds = 8.0;  ///< it takes a tenth of this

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
