// ckplots tests — does every connection say what the source says?
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// In a drawing of boxes and right-angled lines, a line that touches a third
// box, runs along its border or on top of another line states a connection
// nobody wrote. line_problems() looks for all of these:
//
//   * a connection begins at its first end, ends at its second, and stays
//     clear of every other node;
//   * it does not run along the border of a node or a frame;
//   * no two connections share a stretch, or turn on one another;
//   * where two of them cross, one is interrupted (scenes only).
//
// It works on names and places only, so the same check serves the layout
// module and the finished pictures.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "scene_overlap.hpp"
#include "scene_probe.hpp"

namespace cdiagram_test {

struct Place {
    std::string name;
    cplot::RectF box;
};
struct Joined {
    std::string from, to;
    std::vector<cplot::Point> path;
};

struct LinePicture {
    std::vector<Place> nodes;
    std::vector<Place> frames;
    std::vector<Joined> lines;
};

namespace lines_detail {

constexpr double kClear = 3.0;  ///< closer than this looks like touching

inline double overlap(double a0, double a1, double b0, double b1) {
    return std::min(std::max(a0, a1), std::max(b0, b1)) - std::max(std::min(a0, a1), std::min(b0, b1));
}

/// Is the segment within `by` of the box (negative: inside it)?
inline bool near(cplot::Point p, cplot::Point q, const cplot::RectF& r, double by) {
    return overlap_detail::runs_through(p, q, overlap_detail::grown(r, by));
}

inline bool on_border(cplot::Point p, const cplot::RectF& r) {
    return overlap_detail::holds(overlap_detail::grown(r, 0.6), p);
}

inline std::string where(cplot::Point p) {
    char text[64];
    std::snprintf(text, sizeof text, " at (%.0f, %.0f)", p.x, p.y);
    return text;
}

/// The part of two parallel segments that lies side by side closer than
/// kClear, or a negative number.
inline double shared(cplot::Point a, cplot::Point b, cplot::Point c, cplot::Point d) {
    if (a.x == b.x && c.x == d.x && std::abs(a.x - c.x) < kClear) return overlap(a.y, b.y, c.y, d.y);
    if (a.y == b.y && c.y == d.y && std::abs(a.y - c.y) < kClear) return overlap(a.x, b.x, c.x, d.x);
    return -1.0;
}

inline double distance(cplot::Point p, cplot::Point a, cplot::Point b) {
    const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
    const double t = length <= 0.0 ? 0.0 : std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0.0, 1.0);
    return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
}

} // namespace lines_detail

inline std::vector<std::string> line_problems(const LinePicture& picture) {
    using namespace lines_detail;
    std::vector<std::string> problems;
    const auto box_named = [&](const std::string& name) -> const cplot::RectF* {
        for (const Place& node : picture.nodes)
            if (node.name == name) return &node.box;
        for (const Place& frame : picture.frames)
            if (frame.name == name) return &frame.box;
        return nullptr;
    };
    const auto title = [](const Joined& line) { return "'" + line.from + "' to '" + line.to + "'"; };
    for (const Joined& line : picture.lines) {
        if (line.path.size() < 2) {
            problems.push_back(title(line) + " is not drawn");
            continue;
        }
        const cplot::RectF* const from = box_named(line.from);
        const cplot::RectF* const to = box_named(line.to);
        if (from == nullptr || to == nullptr) {
            problems.push_back(title(line) + " joins something that is not drawn");
            continue;
        }
        if (!on_border(line.path.front(), *from)) problems.push_back(title(line) + " does not begin at its first end" + where(line.path.front()));
        if (!on_border(line.path.back(), *to)) problems.push_back(title(line) + " does not end at its second end" + where(line.path.back()));
        for (std::size_t i = 0; i + 1 < line.path.size(); ++i) {
            const cplot::Point p = line.path[i], q = line.path[i + 1];
            for (const Place& node : picture.nodes) {
                const bool own = node.name == line.from || node.name == line.to;
                if (!own && near(p, q, node.box, kClear))
                    problems.push_back(title(line) + " touches '" + node.name + "'" + where(p));
                if (own && i > 0 && i + 2 < line.path.size() && near(p, q, node.box, -1.0))
                    problems.push_back(title(line) + " runs through its own end '" + node.name + "'");
            }
            for (const std::vector<Place>* list : {&picture.nodes, &picture.frames})
                for (const Place& place : *list) {
                    const cplot::RectF& r = place.box;
                    const cplot::Point corners[] = {{r.x, r.y}, {r.x + r.w, r.y}, {r.x + r.w, r.y + r.h}, {r.x, r.y + r.h}};
                    for (int side = 0; side < 4; ++side)
                        if (shared(p, q, corners[side], corners[(side + 1) % 4]) > kClear)
                            problems.push_back(title(line) + " runs along the border of '" + place.name + "'" + where(p));
                }
        }
    }
    for (std::size_t a = 0; a < picture.lines.size(); ++a)
        for (std::size_t b = a + 1; b < picture.lines.size(); ++b) {
            const std::vector<cplot::Point>& u = picture.lines[a].path;
            const std::vector<cplot::Point>& v = picture.lines[b].path;
            const std::string both = title(picture.lines[a]) + " and " + title(picture.lines[b]);
            for (std::size_t i = 0; i + 1 < u.size(); ++i)
                for (std::size_t j = 0; j + 1 < v.size(); ++j)
                    if (shared(u[i], u[i + 1], v[j], v[j + 1]) > 0.5)
                        problems.push_back(both + " share a stretch" + where(u[i]));
            // A corner on another line reads as a branch.
            for (const auto& [from, onto] : {std::pair{&u, &v}, std::pair{&v, &u}})
                for (std::size_t i = 1; i + 1 < from->size(); ++i)
                    for (std::size_t j = 0; j + 1 < onto->size(); ++j)
                        if (distance((*from)[i], (*onto)[j], (*onto)[j + 1]) < kClear)
                            problems.push_back(both + " touch at a corner" + where((*from)[i]));
        }
    return problems;
}

/// The same for a finished picture. `ends` are the connections the source
/// states, in its order: the ids of what each one joins.
inline std::vector<std::string> line_problems(const probe::Drawing& drawing,
                                              const std::vector<std::pair<std::string, std::string>>& ends) {
    using namespace lines_detail;
    LinePicture picture;
    std::map<std::string, std::vector<cplot::Point>> paths;
    std::size_t reported = 0;
    for (const cdiagram::DrawnRegion& region : drawing.regions) {
        if (region.role == 0) picture.nodes.push_back({region.key, region.bounds});
        if (region.role == 2) picture.frames.push_back({region.key, region.bounds});
        if (region.role == 1) paths[region.key] = region.path;
        if (region.role == 1) ++reported;
    }
    for (std::size_t k = 0; k < ends.size(); ++k)
        picture.lines.push_back({ends[k].first, ends[k].second, paths["#" + std::to_string(k)]});
    std::vector<std::string> problems = line_problems(picture);
    if (reported != ends.size())
        problems.push_back("the picture has " + std::to_string(reported) + " connections, the source " +
                           std::to_string(ends.size()));
    // What is painted: no stroke may cross another one.
    std::vector<const probe::Shape*> strokes;
    for (const probe::Shape& shape : drawing.shapes)
        if (shape.kind == "polyline") strokes.push_back(&shape);
    for (std::size_t a = 0; a < strokes.size(); ++a)
        for (std::size_t b = 0; b < strokes.size(); ++b)
            for (std::size_t i = 0; i + 1 < strokes[a]->points.size(); ++i)
                for (std::size_t j = 0; j + 1 < strokes[b]->points.size(); ++j) {
                    const cplot::Point p = strokes[a]->points[i], q = strokes[a]->points[i + 1];
                    const cplot::Point r = strokes[b]->points[j], s = strokes[b]->points[j + 1];
                    if (a == b || p.y != q.y || r.x != s.x) continue;
                    if (overlap(p.x, q.x, r.x, r.x) >= 0.0 && overlap(r.y, s.y, p.y, p.y) >= 0.0)
                        problems.push_back("two lines cross without a gap" + where({r.x, p.y}));
                }
    return problems;
}

inline std::string joined(const std::vector<std::string>& problems) {
    std::string out;
    for (const std::string& problem : problems) out += "  " + problem + "\n";
    return out;
}

/// `said` has to be empty; when it is not, it is the failure message, with the
/// source it is about.
inline void check_nothing(const std::string& said, const std::string& about, const char* file, int line) {
    if (said.empty()) microtest::check(true, file, line, "nothing to report");
    else microtest::report_failure(file, line, "there is something to report", said + "\n" + about);
}

} // namespace cdiagram_test

#define CHECK_NOTHING(said, about) ::cdiagram_test::check_nothing((said), (about), __FILE__, __LINE__)

/// The connections of `drawing` are the given pairs and nothing else.
#define CHECK_LINES(drawing, ...)                                                                \
    CHECK_NOTHING(cdiagram_test::joined(cdiagram_test::line_problems(                            \
                      drawing, std::vector<std::pair<std::string, std::string>> __VA_ARGS__)),   \
                  std::string())
