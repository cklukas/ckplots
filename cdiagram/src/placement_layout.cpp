// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "placement_layout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ckplots/math.hpp>

#include "canvas.hpp"

namespace cdiagram::detail {

namespace {

void report(cworks::Diagnostics* diagnostics, std::string message) {
    if (diagnostics == nullptr) return;
    diagnostics->push_back(
        {cworks::Diagnostic::Severity::Warning, "placement: " + std::move(message)});
}

/// The size of a rectangle put around another point.
RectF centered(Point c, const RectF& size) {
    return {c.x - size.w / 2.0, c.y - size.h / 2.0, size.w, size.h};
}

double distance(Point a, Point b) { return ckplots::math::hypot(b.x - a.x, b.y - a.y); }

/// `points` with a curve at every corner that keeps half of the pieces beside
/// it, and of the first and the last piece this much from the end.
std::vector<Point> rounded(const std::vector<Point>& points, double first, double last) {
    constexpr double kRadius = 16.0;
    constexpr int kSteps = 8;
    std::vector<Point> out{points.front()};
    for (std::size_t i = 1; i + 1 < points.size(); ++i) {
        const Point corner = points[i];
        const auto towards = [&](Point other, double keep) {
            const double length = distance(corner, other);
            const double part =
                length > 0.0 ? std::clamp((length - keep) / length, 0.0, std::min(kRadius / length, 0.5)) : 0.0;
            return Point{corner.x + (other.x - corner.x) * part, corner.y + (other.y - corner.y) * part};
        };
        const Point a = towards(points[i - 1], i == 1 ? first : 0.0);
        const Point b = towards(points[i + 1], i + 2 == points.size() ? last : 0.0);
        for (int step = 0; step <= kSteps; ++step) {
            const double t = static_cast<double>(step) / kSteps, u = 1.0 - t;
            out.push_back({u * u * a.x + 2.0 * u * t * corner.x + t * t * b.x,
                           u * u * a.y + 2.0 * u * t * corner.y + t * t * b.y});
        }
    }
    out.push_back(points.back());
    return out;
}

/// Move edge `k` with its labels.
void shift(DagResult& result, std::size_t k, double dx, double dy) {
    for (Point& point : result.routes[k]) {
        point.x += dx;
        point.y += dy;
    }
    for (RectF* rect : {&result.label_rects[k], &result.from_label_rects[k], &result.to_label_rects[k]})
        if (rect->w > 0.0) {
            rect->x += dx;
            rect->y += dy;
        }
}

} // namespace

void apply_placement(const Placement& placement, const std::vector<std::string>& keys,
                     const DagGraph& graph, DagResult& result,
                     cworks::Diagnostics* diagnostics) {
    if (placement.empty() || result.centers.empty()) return;

    std::map<std::string, std::size_t> index_of;
    for (std::size_t i = 0; i < keys.size() && i < result.centers.size(); ++i)
        index_of.emplace(keys[i], i);

    const std::vector<Point> original = result.centers;
    std::vector<char> moved(result.centers.size(), 0);

    // --- 1. Pins: an exact centre, applied first so alignments can read it.
    for (const auto& [key, entry] : placement.entries()) {
        if (!entry.pin) continue;
        const auto it = index_of.find(key);
        if (it == index_of.end()) {
            report(diagnostics, "'" + key + "' is not in this diagram, ignored");
            continue;
        }
        result.centers[it->second] = Point{entry.pin->x, entry.pin->y};
        moved[it->second] = 1;
    }

    // --- 2. Alignments, in dependency order: what is aligned to something
    // that is itself aligned waits for it. Every object has one alignment at
    // most, so those that wait for one another form a chain, which is followed
    // to its end once; a chain that comes back to itself has none.
    struct Waiting {
        const std::string* key = nullptr;
        std::size_t self = 0, target = 0;
        PlacementAxis axis = PlacementAxis::X;
        enum class State { New, OnChain, Done, Circular } state = State::New;
    };
    std::vector<Waiting> waiting;
    std::map<std::size_t, std::size_t> waiting_of;  ///< by object
    for (const auto& [key, entry] : placement.entries()) {
        if (!entry.align) continue;
        const auto self = index_of.find(key);
        if (self == index_of.end()) {
            report(diagnostics, "'" + key + "' is not in this diagram, ignored");
            continue;
        }
        const auto target = index_of.find(entry.align->to);
        if (target == index_of.end()) {
            report(diagnostics, "'" + key + "' is aligned to '" + entry.align->to +
                                    "', which is not in this diagram, ignored");
            continue;
        }
        waiting_of.emplace(self->second, waiting.size());
        waiting.push_back({&key, self->second, target->second, entry.align->axis, Waiting::State::New});
    }
    for (std::size_t first = 0; first < waiting.size(); ++first) {
        std::vector<std::size_t> chain;
        std::optional<std::size_t> next = first;
        while (next && waiting[*next].state == Waiting::State::New) {
            waiting[*next].state = Waiting::State::OnChain;
            chain.push_back(*next);
            const auto after = waiting_of.find(waiting[*next].target);
            next = after == waiting_of.end() ? std::nullopt : std::optional(after->second);
        }
        const bool ends = !next || waiting[*next].state == Waiting::State::Done;
        for (std::size_t i = chain.size(); i-- > 0;) {
            Waiting& one = waiting[chain[i]];
            one.state = ends ? Waiting::State::Done : Waiting::State::Circular;
            if (!ends) continue;
            const Point& to = result.centers[one.target];
            Point& at = result.centers[one.self];
            (one.axis == PlacementAxis::X ? at.x : at.y) = one.axis == PlacementAxis::X ? to.x : to.y;
            moved[one.self] = 1;
        }
    }
    for (const Waiting& one : waiting)
        if (one.state == Waiting::State::Circular)
            report(diagnostics, "'" + *one.key + "' is part of a circular alignment, ignored");

    const std::vector<RectF> frames = result.cluster_rects;
    // --- 3. Cluster frames grow to keep their moved members inside. A frame
    // that no longer encloses its contents would be a drawing that contradicts
    // itself, so the frame yields rather than the author's position.
    for (std::size_t i = 0; i < graph.node_cluster.size() && i < moved.size(); ++i) {
        if (!moved[i]) continue;
        int cluster = graph.node_cluster[i];
        const double half_w = graph.nodes[i].w / 2.0;
        const double half_h = graph.nodes[i].h / 2.0;
        while (cluster >= 0 && static_cast<std::size_t>(cluster) < result.cluster_rects.size()) {
            RectF& rect = result.cluster_rects[static_cast<std::size_t>(cluster)];
            if (rect.w > 0.0 && rect.h > 0.0) {
                const double left = std::min(rect.x, result.centers[i].x - half_w);
                const double top = std::min(rect.y, result.centers[i].y - half_h);
                const double right = std::max(rect.x + rect.w, result.centers[i].x + half_w);
                const double bottom = std::max(rect.y + rect.h, result.centers[i].y + half_h);
                rect = RectF{left, top, right - left, bottom - top};
            }
            cluster = graph.clusters[static_cast<std::size_t>(cluster)].parent;
        }
    }

    // A title stays where it is in its frame.
    for (std::size_t c = 0; c < frames.size(); ++c)
        if (RectF& title = result.title_rects[c]; title.w > 0.0) {
            title.x += result.cluster_rects[c].x - frames[c].x;
            title.y += result.cluster_rects[c].y - frames[c].y;
        }

    // --- 4. Edges follow their endpoints. The route the layout found led past
    // what was in its way between two places that are no longer these, so an
    // edge whose end moved is drawn straight, the way its author sees the two
    // nodes, with its label in the middle. A self-loop moves with its node.
    const auto grew = [&](int cluster) {
        const RectF& now = result.cluster_rects[static_cast<std::size_t>(cluster)];
        const RectF& then = frames[static_cast<std::size_t>(cluster)];
        return now.x != then.x || now.y != then.y || now.w != then.w || now.h != then.h;
    };
    const auto displaced = [&](DagEnd end) {
        return end.is_cluster ? grew(end.index) : moved[static_cast<std::size_t>(end.index)] != 0;
    };
    const auto middle_of = [&](DagEnd end) {
        if (!end.is_cluster) return result.centers[static_cast<std::size_t>(end.index)];
        const RectF& r = result.cluster_rects[static_cast<std::size_t>(end.index)];
        return Point{r.x + r.w / 2.0, r.y + r.h / 2.0};
    };
    const auto outline_of = [&](DagEnd end) {
        if (end.is_cluster) {
            const RectF& r = result.cluster_rects[static_cast<std::size_t>(end.index)];
            return box_outline(middle_of(end), r.w, r.h);
        }
        const DagNodeSize& size = graph.nodes[static_cast<std::size_t>(end.index)];
        return box_outline(middle_of(end), size.w, size.h);
    };
    // Edges between the same two ends lie side by side, as they did before.
    using Pair = std::array<int, 4>;
    const auto pair_of = [](const DagEdge& e) {
        Pair a{e.from.is_cluster, e.from.index, e.to.is_cluster, e.to.index};
        const Pair b{e.to.is_cluster, e.to.index, e.from.is_cluster, e.from.index};
        return std::min(a, b);
    };
    struct Bundle {
        int count = 0;  ///< the edges between the same two ends
        int drawn = 0;
        DagNodeSize label{};  ///< the largest of them
    };
    std::map<Pair, Bundle> bundles;
    for (std::size_t k = 0; k < result.routes.size() && k < graph.edges.size(); ++k) {
        if (result.routes[k].size() < 2) continue;
        Bundle& bundle = bundles[pair_of(graph.edges[k])];
        ++bundle.count;
        bundle.label = {std::max(bundle.label.w, graph.edges[k].label.w),
                        std::max(bundle.label.h, graph.edges[k].label.h)};
    }
    for (std::size_t k = 0; k < result.routes.size() && k < graph.edges.size(); ++k) {
        std::vector<Point>& route = result.routes[k];
        const DagEdge& edge = graph.edges[k];
        if (route.size() < 2 || (!displaced(edge.from) && !displaced(edge.to))) continue;
        if (edge.from == edge.to) {
            if (edge.from.is_cluster) {
                const RectF& now = result.cluster_rects[static_cast<std::size_t>(edge.from.index)];
                const RectF& then = frames[static_cast<std::size_t>(edge.from.index)];
                shift(result, k, now.x + now.w - then.x - then.w,
                      now.y + now.h / 2.0 - then.y - then.h / 2.0);
            } else {
                const std::size_t i = static_cast<std::size_t>(edge.from.index);
                shift(result, k, result.centers[i].x - original[i].x, result.centers[i].y - original[i].y);
            }
            continue;
        }
        const Point p = middle_of(edge.from), q = middle_of(edge.to);
        const double length = distance(p, q);
        if (length < 1e-9) {
            route.clear();  // one on top of the other: there is no line between them
            continue;
        }
        const Point along{(q.x - p.x) / length, (q.y - p.y) / length};
        // Between the two outlines, which is what a reader sees of it.
        std::vector<Point> seen = clip_route({p, q}, outline_of(edge.from), outline_of(edge.to));
        Point middle{(seen.front().x + seen.back().x) / 2.0, (seen.front().y + seen.back().y) / 2.0};
        std::vector<Point> way{p, q};
        if (Bundle& bundle = bundles[pair_of(edge)]; bundle.count > 1) {
            // Several edges between the same two ends run side by side, as far
            // apart as their labels are wide. Counted as seen from the smaller
            // end, so that an edge back does not land on the edge there.
            const Pair self{edge.from.is_cluster, edge.from.index, edge.to.is_cluster, edge.to.index};
            const double side = self == pair_of(edge) ? 1.0 : -1.0;
            const double apart = std::max(14.0, std::abs(along.y) * bundle.label.w +
                                                    std::abs(along.x) * bundle.label.h + 8.0);
            const double off = (bundle.drawn++ - (bundle.count - 1) / 2.0) * apart * side;
            // Straight for as long as the label interrupts it and a bit more, so
            // that the two pieces of it lie in one line.
            constexpr double kBeside = 9.0, kOutward = 0.3;
            const double half = (std::abs(along.x) * edge.label.w + std::abs(along.y) * edge.label.h) / 2.0 + kBeside;
            const double at = (middle.x - p.x) * along.x + (middle.y - p.y) * along.y;
            const double begins = std::max(0.0, std::min(kOutward * length, at - half));
            const double ends = std::min(length, std::max((1.0 - kOutward) * length, at + half));
            const auto aside = [&](double t) {
                return Point{p.x + along.x * t - along.y * off, p.y + along.y * t + along.x * off};
            };
            middle = aside(at);
            way = {p, aside(begins), aside(ends), q};
            seen = clip_route(way, outline_of(edge.from), outline_of(edge.to));
            // An arrowhead stands on a straight piece.
            constexpr double kHead = 12.0;
            way = rounded(way, distance(p, seen.front()) + kHead, distance(q, seen.back()) + kHead);
        }
        if (edge.from.is_cluster || edge.to.is_cluster)
            way = clip_route(std::move(way), edge.from.is_cluster ? outline_of(edge.from) : std::vector<Point>{},
                             edge.to.is_cluster ? outline_of(edge.to) : std::vector<Point>{});
        route = std::move(way);
        if (RectF& label = result.label_rects[k]; label.w > 0.0) label = centered(middle, label);
        // The small labels stand beside the line, as far along it as they
        // reach and just next to it.
        const auto beside = [&](RectF& rect, Point end, double way) {
            if (rect.w <= 0.0) return;
            const double reach = (std::abs(along.x) * rect.w + std::abs(along.y) * rect.h) / 2.0 + 6.0;
            const double aside = (std::abs(along.y) * rect.w + std::abs(along.x) * rect.h) / 2.0 + 6.0;
            rect = centered({end.x + along.x * way * reach + along.y * aside,
                             end.y + along.y * way * reach - along.x * aside},
                            rect);
        };
        beside(result.from_label_rects[k], seen.front(), 1.0);
        beside(result.to_label_rects[k], seen.back(), -1.0);
    }

    // --- 5. Normalise: a pin may sit at a negative coordinate, which is a
    // legal thing for an author to ask for and an illegal thing to draw. Shift
    // everything so the drawing starts at the origin again, then grow the
    // canvas to hold it.
    double min_x = 0.0;
    double min_y = 0.0;
    double max_x = result.width;
    double max_y = result.height;
    for (std::size_t i = 0; i < result.centers.size(); ++i) {
        const double half_w = i < graph.nodes.size() ? graph.nodes[i].w / 2.0 : 0.0;
        const double half_h = i < graph.nodes.size() ? graph.nodes[i].h / 2.0 : 0.0;
        min_x = std::min(min_x, result.centers[i].x - half_w);
        min_y = std::min(min_y, result.centers[i].y - half_h);
        max_x = std::max(max_x, result.centers[i].x + half_w);
        max_y = std::max(max_y, result.centers[i].y + half_h);
    }
    for (const std::vector<RectF>* rects : {&result.cluster_rects, &result.label_rects,
                                            &result.from_label_rects, &result.to_label_rects})
        for (const RectF& rect : *rects) {
            if (rect.w <= 0.0 || rect.h <= 0.0) continue;
            min_x = std::min(min_x, rect.x);
            min_y = std::min(min_y, rect.y);
            max_x = std::max(max_x, rect.x + rect.w);
            max_y = std::max(max_y, rect.y + rect.h);
        }
    for (const std::vector<Point>& route : result.routes)
        for (const Point& point : route) {
            min_x = std::min(min_x, point.x);
            min_y = std::min(min_y, point.y);
            max_x = std::max(max_x, point.x);
            max_y = std::max(max_y, point.y);
        }

    if (min_x < 0.0 || min_y < 0.0) {
        const double dx = -std::min(0.0, min_x);
        const double dy = -std::min(0.0, min_y);
        for (Point& centre : result.centers) {
            centre.x += dx;
            centre.y += dy;
        }
        for (std::size_t k = 0; k < result.routes.size(); ++k) shift(result, k, dx, dy);
        for (RectF& rect : result.title_rects) {
            rect.x += dx;
            rect.y += dy;
        }
        for (RectF& rect : result.cluster_rects) {
            rect.x += dx;
            rect.y += dy;
        }
        max_x += dx;
        max_y += dy;
    }
    result.width = std::max(result.width, max_x);
    result.height = std::max(result.height, max_y);
}

} // namespace cdiagram::detail
