// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "architecture_place.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <map>
#include <numeric>
#include <tuple>
#include <utility>

namespace cdiagram::detail {

namespace {

constexpr long long kNoWay = std::numeric_limits<long long>::max() / 4;

template <class T>
T& at(std::vector<T>& v, int i) { return v[static_cast<std::size_t>(i)]; }
template <class T>
const T& at(const std::vector<T>& v, int i) { return v[static_cast<std::size_t>(i)]; }
template <class T>
int count_of(const std::vector<T>& v) { return static_cast<int>(v.size()); }

/// "`v` lies at least `gap` behind `u`."
struct Rule {
    int u = 0;
    int v = 0;
    int gap = 0;
    int statement = -1;  ///< which statement of the source says so, -1 for none
    bool active = true;
};

/// What the distance between two places costs, per cell.
struct Pull {
    int u = 0;
    int v = 0;
    int weight = 1;
};

/// The places along one direction: columns, or rows. Every rule holds at all
/// times.
class Line {
public:
    explicit Line(int places) : at_(static_cast<std::size_t>(places), 0),
                                out_(static_cast<std::size_t>(places)) {}

    int operator[](int i) const { return at(at_, i); }
    const std::vector<int>& places() const { return at_; }
    void restore(std::vector<int> places) { at_ = std::move(places); }

    /// Add a rule and move what it moves. False, and nothing is changed, when
    /// it contradicts the rules there are.
    bool add(int u, int v, int gap, int statement) {
        if (u == v) return gap <= 0;
        const std::vector<int> saved = at_;
        if (!push(u, v, gap)) {
            at_ = saved;
            return false;
        }
        at(out_, u).push_back(count_of(rules_));
        rules_.push_back({u, v, gap, statement, true});
        return true;
    }

    /// The same, but only to see what it would move; restore() undoes it.
    bool try_out(int u, int v, int gap) { return u != v && push(u, v, gap); }

    /// The rules that put `v` behind `u`, as a chain from u to v.
    std::vector<int> chain(int u, int v) const {
        std::vector<int> by(at_.size(), -1);
        std::vector<char> seen(at_.size(), 0);
        std::vector<int> queue{u};
        at(seen, u) = 1;
        for (std::size_t head = 0; head < queue.size() && !at(seen, v); ++head)
            for (const int r : at(out_, queue[head])) {
                const Rule& rule = at(rules_, r);
                if (!rule.active || at(seen, rule.v)) continue;
                at(seen, rule.v) = 1;
                at(by, rule.v) = r;
                queue.push_back(rule.v);
            }
        std::vector<int> found;
        if (!at(seen, v)) return found;
        for (int i = v; i != u; i = at(rules_, at(by, i)).u) found.push_back(at(by, i));
        return found;
    }

    const Rule& rule(int r) const { return at(rules_, r); }
    void drop(int r) { at(rules_, r).active = false; }

    /// Move everything to where the pulls are shortest, all rules kept.
    ///
    /// The total is a convex function of the places, and one with a property
    /// that makes it simple: where it is not smallest, there is a set of
    /// places that can all move one step the same way and make it smaller. The
    /// best such set is a smallest cut in a network, so the loop finds it,
    /// moves it as far as that pays, and stops when there is none.
    /// `work` is how many steps it may take at most, and what is left of them.
    void shorten(const std::vector<Pull>& pulls, long long& work);

private:
    bool push(int u, int v, int gap) {
        const int origin = at(at_, u);
        if (at(at_, v) >= origin + gap) return true;
        at(at_, v) = origin + gap;
        std::vector<int> queue{v};
        for (std::size_t head = 0; head < queue.size(); ++head) {
            const int i = queue[head];
            for (const int r : at(out_, i)) {
                const Rule& rule = at(rules_, r);
                if (!rule.active || at(at_, rule.v) >= at(at_, i) + rule.gap) continue;
                if (rule.v == u) return false;  // it would have to be behind itself
                at(at_, rule.v) = at(at_, i) + rule.gap;
                queue.push_back(rule.v);
            }
        }
        return true;
    }

    std::vector<int> at_;
    std::vector<Rule> rules_;
    std::vector<std::vector<int>> out_;
};

/// A network for one smallest cut (Dinic's algorithm).
class Network {
public:
    /// Begin a new one, in the memory of the last.
    void clear(int nodes) {
        first_.assign(static_cast<std::size_t>(nodes), -1);
        links_.clear();
    }

    void link(int u, int v, long long there, long long back) {
        links_.push_back({v, at(first_, u), there});
        at(first_, u) = count_of(links_) - 1;
        links_.push_back({u, at(first_, v), back});
        at(first_, v) = count_of(links_) - 1;
    }

    /// The nodes on the side of `source` in the smallest cut that has the
    /// fewest of them. There is one such cut only, however the links are
    /// ordered or split. Every link looked at is taken from `work`; when that
    /// is used up, the answer is empty.
    std::vector<char> cut(int source, int sink, long long& work) {
        work -= count_of(links_);
        while (levels(source, sink, work)) {
            next_ = first_;
            while (send(source, sink, work))
                if (work <= 0) return {};
        }
        std::vector<char> side(first_.size(), 0);
        for (std::size_t i = 0; i < side.size(); ++i) side[i] = level_[i] >= 0;
        return side;
    }

private:
    struct Link {
        int to;
        int next;
        long long room;
    };

    bool levels(int source, int sink, long long& work) {
        level_.assign(first_.size(), -1);
        at(level_, source) = 0;
        reached_.assign(1, source);
        for (std::size_t head = 0; head < reached_.size(); ++head)
            for (int l = at(first_, reached_[head]); l >= 0; l = at(links_, l).next, --work)
                if (at(links_, l).room > 0 && at(level_, at(links_, l).to) < 0) {
                    at(level_, at(links_, l).to) = at(level_, reached_[head]) + 1;
                    reached_.push_back(at(links_, l).to);
                }
        return at(level_, sink) >= 0;
    }

    /// Send as much as one path takes; the path is kept in a list, not on the
    /// stack, because it can be as long as the diagram is large.
    bool send(int source, int sink, long long& work) {
        path_.clear();
        int node = source;
        while (node != sink) {
            int& l = at(next_, node);
            for (; l >= 0 && !(at(links_, l).room > 0 &&
                               at(level_, at(links_, l).to) == at(level_, node) + 1); --work)
                l = at(links_, l).next;
            if (l >= 0) {
                path_.push_back(l);
                node = at(links_, l).to;
                continue;
            }
            if (path_.empty()) return false;
            node = at(links_, path_.back() ^ 1).to;
            at(next_, node) = at(links_, at(next_, node)).next;
            path_.pop_back();
        }
        work -= count_of(path_);
        long long amount = kNoWay;
        for (const int l : path_) amount = std::min(amount, at(links_, l).room);
        for (const int l : path_) {
            at(links_, l).room -= amount;
            at(links_, l ^ 1).room += amount;
        }
        return true;
    }

    std::vector<int> first_, next_, level_, reached_, path_;
    std::vector<Link> links_;
};

void Line::shorten(const std::vector<Pull>& pulls, long long& work) {
    const int n = count_of(at_);
    // Of the rules about the same two places the widest one holds the others.
    std::vector<Rule> rules;
    for (const Rule& rule : rules_)
        if (rule.active) rules.push_back(rule);
    std::sort(rules.begin(), rules.end(), [](const Rule& p, const Rule& q) {
        return std::tie(p.u, p.v, q.gap) < std::tie(q.u, q.v, p.gap);
    });
    rules.erase(std::unique(rules.begin(), rules.end(),
                            [](const Rule& p, const Rule& q) { return p.u == q.u && p.v == q.v; }),
                rules.end());
    Network network;
    std::vector<long long> change;
    while (work > 0) {
        // What moving a place alone by one step would change, and what two
        // places that are level would lose by parting.
        change.assign(at_.size(), 0);
        network.clear(n + 2);
        work -= n + count_of(pulls) + count_of(rules);
        const int source = n, sink = n + 1;
        for (const Pull& pull : pulls) {
            const int distance = at(at_, pull.u) - at(at_, pull.v);
            if (distance == 0) {
                network.link(pull.u, pull.v, pull.weight, pull.weight);
                continue;
            }
            at(change, pull.u) += distance > 0 ? pull.weight : -pull.weight;
            at(change, pull.v) += distance > 0 ? -pull.weight : pull.weight;
        }
        for (const Rule& rule : rules)
            if (at(at_, rule.v) == at(at_, rule.u) + rule.gap) network.link(rule.u, rule.v, kNoWay, 0);
        for (int i = 0; i < n; ++i) {
            if (at(change, i) < 0) network.link(source, i, -at(change, i), 0);
            if (at(change, i) > 0) network.link(i, sink, at(change, i), 0);
        }
        const std::vector<char> carried = network.cut(source, sink, work);
        if (carried.empty()) break;
        // As far as every pull goes on getting shorter and every rule holds.
        int step = std::numeric_limits<int>::max();
        bool any = false;
        for (int i = 0; i < n; ++i) any = any || at(carried, i);
        if (!any) break;
        for (const Pull& pull : pulls) {
            if (at(carried, pull.u) == at(carried, pull.v)) continue;
            const int distance = at(at_, pull.u) - at(at_, pull.v);
            if (at(carried, pull.u) ? distance < 0 : distance > 0) step = std::min(step, std::abs(distance));
        }
        for (const Rule& rule : rules)
            if (at(carried, rule.u) && !at(carried, rule.v))
                step = std::min(step, at(at_, rule.v) - at(at_, rule.u) - rule.gap);
        if (step == std::numeric_limits<int>::max() || step <= 0) break;
        for (int i = 0; i < n; ++i)
            if (at(carried, i)) at(at_, i) += step;
    }
    const int lowest = at_.empty() ? 0 : *std::min_element(at_.begin(), at_.end());
    for (int& place : at_) place -= lowest;
}

constexpr bool level(Side side) { return side == Side::Left || side == Side::Right; }

/// The services row by row, or column by column: what stands between two
/// places of the same one.
class Shelf {
public:
    /// `lines` is where each service stands across the shelves, `places` where
    /// it stands along them.
    void fill(const Line& lines, const Line& places, int services) {
        // Sorted by counting: by place, and those then by line.
        count(places, services);
        order_.resize(static_cast<std::size_t>(services));
        for (int s = services - 1; s >= 0; --s) at(order_, --at(ends_, places[s])) = s;
        count(lines, services);
        begins_ = ends_;
        cells_.resize(static_cast<std::size_t>(services));
        for (int i = services - 1; i >= 0; --i) {
            const int s = at(order_, i);
            at(cells_, --at(begins_, lines[s])) = places[s];
        }
    }

    bool between(int line, int from, int to) const {
        const auto end = cells_.begin() + at(ends_, line);
        const auto it = std::upper_bound(cells_.begin() + at(begins_, line), end, std::min(from, to));
        return it != end && *it < std::max(from, to);
    }

private:
    /// Per value, how many services have that one or a smaller one.
    void count(const Line& values, int services) {
        int most = 0;
        for (int s = 0; s < services; ++s) most = std::max(most, values[s]);
        ends_.assign(static_cast<std::size_t>(most) + 1, 0);
        for (int s = 0; s < services; ++s) ++at(ends_, values[s]);
        for (int v = 1; v <= most; ++v) at(ends_, v) += at(ends_, v - 1);
    }

    std::vector<int> order_, begins_, ends_, cells_;
};

/// A rectangle of the grid that keeps to itself: a group, or services that
/// have to do with each other and with nothing else beside them.
struct Area {
    int parent = -1;
    int group = -1;              ///< the group it is, if it is one
    std::vector<int> services;   ///< directly in it
    std::vector<int> areas;      ///< directly in it
    std::vector<int> members;    ///< all services in it, at any depth
};

/// A child of an area.
struct Unit {
    bool is_area = false;
    int index = 0;
    friend bool operator==(const Unit&, const Unit&) = default;
};

class Placer {
public:
    explicit Placer(const PlaceInput& input)
        : in_(input), services_(count_of(input.service_group)) {}

    PlaceResult run();

private:
    int low(const Unit& u) const { return u.is_area ? services_ + 2 * u.index : u.index; }
    int high(const Unit& u) const { return u.is_area ? services_ + 2 * u.index + 1 : u.index; }
    int edges() const { return count_of(in_.edges); }

    void build_areas();
    void split_area(int a);
    void arrange_loose(const std::vector<int>& loose);
    void state_rules();
    void state_edge(int e);
    void state_align(int i);
    Unit unit_of(const PlaceEnd& end) const;
    GridArea hull(const Unit& u) const;
    bool overlapping(Unit& a, Unit& b) const;
    Unit last_of_stack(const Unit& a, const Unit& b, int axis, bool forward) const;
    void separate(const Unit& a, const Unit& b);
    long long cost() const;
    void shorten();
    void place_in_rows();
    bool holds(int e, bool arriving) const;
    bool holds_align(int i) const;

    const PlaceInput& in_;
    int services_;
    std::vector<Area> areas_;          ///< the whole diagram first, parents before children
    std::vector<int> group_area_;      ///< per group its area
    std::vector<int> home_;            ///< per service the area directly around it
    std::vector<int> deepest_first_;   ///< the areas
    std::vector<std::vector<int>> loose_;  ///< services without any line, by area
    std::vector<Line> line_;           ///< columns and rows
    std::vector<Pull> pulls_[2];
    long long work_ = 40000000;        ///< how many steps shorten() may still take
    mutable Shelf rows_, cols_;        ///< for cost()
    mutable std::vector<int> taken_;   ///< for overlapping()
};

/// The areas: groups, and within each what belongs together.
void Placer::build_areas() {
    areas_.push_back({});
    for (std::size_t g = 0; g < in_.group_parent.size(); ++g) {
        Area area;
        area.group = static_cast<int>(g);
        area.parent = in_.group_parent[g] < 0 ? 0 : at(group_area_, in_.group_parent[g]);
        group_area_.push_back(count_of(areas_));
        at(areas_, area.parent).areas.push_back(count_of(areas_));
        areas_.push_back(std::move(area));
    }
    for (int s = 0; s < services_; ++s) {
        const int group = at(in_.service_group, s);
        const int home = group < 0 ? 0 : at(group_area_, group);
        at(areas_, home).services.push_back(s);
        for (int a = home; a >= 0; a = at(areas_, a).parent) at(areas_, a).members.push_back(s);
    }
    const int groups = count_of(areas_);
    for (int a = 0; a < groups; ++a) split_area(a);
    home_.assign(static_cast<std::size_t>(services_), 0);
    for (int a = 0; a < count_of(areas_); ++a)
        for (const int s : at(areas_, a).services) at(home_, s) = a;
    std::vector<int> depth(areas_.size(), 0);
    // A part of an area is listed after it, though not always before the
    // groups in it, whose parent it has become.
    const auto depth_of = [&](int a) {
        int d = 0;
        for (int p = at(areas_, a).parent; p >= 0; p = at(areas_, p).parent) ++d;
        return d;
    };
    for (int a = 0; a < count_of(areas_); ++a) {
        at(depth, a) = depth_of(a);
        deepest_first_.push_back(a);
    }
    std::stable_sort(deepest_first_.begin(), deepest_first_.end(),
                     [&](int a, int b) { return at(depth, a) > at(depth, b); });
}

/// Divide what is directly in area `a` into parts that no line joins, neither
/// here nor anywhere else in the diagram, and make each an area of its own.
void Placer::split_area(int a) {
    std::vector<int> root(static_cast<std::size_t>(services_));
    std::iota(root.begin(), root.end(), 0);
    const auto find = [&](int s) {
        while (at(root, s) != s) s = at(root, s) = at(root, at(root, s));
        return s;
    };
    const auto join = [&](int s, int t) {
        s = find(s);
        t = find(t);
        at(root, std::max(s, t)) = std::min(s, t);
    };
    std::vector<char> linked(static_cast<std::size_t>(services_), 0);
    for (const PlaceEdge& edge : in_.edges) {
        join(edge.from.service, edge.to.service);
        if (edge.from.service != edge.to.service)
            at(linked, edge.from.service) = at(linked, edge.to.service) = 1;
    }
    for (const PlaceAlign& align : in_.aligns)
        for (const int s : align.services) {
            join(align.services.front(), s);
            at(linked, s) = 1;
        }
    for (const int child : at(areas_, a).areas)
        for (const int s : at(areas_, child).members) join(at(areas_, child).members.front(), s);

    std::map<int, Area> parts;  // by their first service, so in the order of the source
    std::vector<int> loose, unused;
    for (const int s : at(areas_, a).services) {
        if (at(linked, s)) parts[find(s)].services.push_back(s);
        else loose.push_back(s);
    }
    for (const int child : at(areas_, a).areas) {
        if (at(areas_, child).members.empty()) unused.push_back(child);
        else parts[find(at(areas_, child).members.front())].areas.push_back(child);
    }
    if (parts.size() + (loose.empty() ? 0U : 1U) <= 1) {
        if (loose.size() > 1) loose_.push_back(loose);
        return;
    }
    std::vector<int> services, areas = unused;
    /// Whether it needed an area of its own.
    const auto adopt = [&](Area part) {
        if (part.services.size() + part.areas.size() == 1) {
            services.insert(services.end(), part.services.begin(), part.services.end());
            areas.insert(areas.end(), part.areas.begin(), part.areas.end());
            return false;
        }
        const int index = count_of(areas_);
        part.parent = a;
        part.members = part.services;
        for (const int child : part.areas) {
            at(areas_, child).parent = index;
            const std::vector<int>& more = at(areas_, child).members;
            part.members.insert(part.members.end(), more.begin(), more.end());
        }
        areas.push_back(index);
        areas_.push_back(std::move(part));
        return true;
    };
    for (auto& entry : parts) (void)adopt(std::move(entry.second));
    if (!loose.empty()) {
        Area part;
        part.services = loose;
        if (adopt(std::move(part))) loose_.push_back(loose);
    }
    at(areas_, a).services = std::move(services);
    at(areas_, a).areas = std::move(areas);
}

/// Services nothing is said about stand in rows, in the order of the source.
void Placer::arrange_loose(const std::vector<int>& loose) {
    int per_row = count_of(loose);
    if (per_row > 3) {
        per_row = 2;
        while (per_row * per_row < count_of(loose)) ++per_row;
    }
    for (int i = 0; i < count_of(loose); ++i) {
        if (i % per_row > 0) {
            line_[0].add(at(loose, i - 1), at(loose, i), 1, -1);
            line_[1].add(at(loose, i - 1), at(loose, i), 0, -1);
            line_[1].add(at(loose, i), at(loose, i - 1), 0, -1);
        }
        if (i >= per_row) {
            line_[1].add(at(loose, i - per_row), at(loose, i), 1, -1);
            line_[0].add(at(loose, i - per_row), at(loose, i), 0, -1);
            line_[0].add(at(loose, i), at(loose, i - per_row), 0, -1);
        }
    }
}

Unit Placer::unit_of(const PlaceEnd& end) const {
    if (end.group) return {true, at(group_area_, at(in_.service_group, end.service))};
    return {false, end.service};
}

/// The sides an edge names say where its ends are: behind the side it leaves,
/// before the one it arrives at. Two equal sides (`a:R -- R:b`) say nothing:
/// the line goes out and comes back.
void Placer::state_edge(int e) {
    const PlaceEdge& edge = at(in_.edges, e);
    if (edge.from.service == edge.to.service || edge.from.side == edge.to.side) return;
    const Unit from = unit_of(edge.from), to = unit_of(edge.to);
    const auto put = [&](const Unit& first, const Unit& second, int axis) {
        line_[static_cast<std::size_t>(axis)].add(high(first), low(second), 1, e);
    };
    const auto say = [&](const Unit& near, const Unit& far, Side side) {
        if (side == Side::Right) put(near, far, 0);
        else if (side == Side::Left) put(far, near, 0);
        else if (side == Side::Bottom) put(near, far, 1);
        else put(far, near, 1);
    };
    say(from, to, edge.from.side);
    // `a:R -- L:b` says the same thing twice.
    if (level(edge.from.side) != level(edge.to.side)) say(to, from, edge.to.side);
}

void Placer::state_align(int i) {
    const PlaceAlign& align = at(in_.aligns, i);
    Line& across = line_[align.row ? 1 : 0];
    Line& lengthwise = line_[align.row ? 0 : 1];
    const int statement = edges() + i;
    for (std::size_t k = 1; k < align.services.size(); ++k) {
        const int a = align.services[k - 1], b = align.services[k];
        if (across.add(a, b, 0, statement)) across.add(b, a, 0, statement);
        lengthwise.add(a, b, 1, statement);
    }
}

void Placer::state_rules() {
    const int places = services_ + 2 * count_of(areas_);
    line_.assign(2, Line(places));
    // An area reaches from its first to its last member.
    for (int a = 0; a < count_of(areas_); ++a) {
        const Unit self{true, a};
        const auto hold = [&](const Unit& child) {
            for (Line& line : line_) {
                line.add(low(self), low(child), 0, -1);
                line.add(high(child), high(self), 0, -1);
            }
        };
        for (const int s : at(areas_, a).services) hold({false, s});
        for (const int child : at(areas_, a).areas)
            if (!at(areas_, child).members.empty()) hold({true, child});
    }
    // An alignment is the more explicit statement of the two.
    for (int i = 0; i < count_of(in_.aligns); ++i) state_align(i);
    for (int e = 0; e < edges(); ++e) state_edge(e);
    for (const std::vector<int>& loose : loose_) arrange_loose(loose);

    for (const PlaceEdge& edge : in_.edges) {
        const int a = edge.from.service, b = edge.to.service;
        if (a == b) continue;
        const bool lies = level(edge.from.side), arrives_level = level(edge.to.side);
        if (lies == arrives_level && edge.from.side != edge.to.side) {
            // A straight line, if both are in the same row (or column).
            pulls_[lies ? 1 : 0].push_back({a, b, 8});
            pulls_[lies ? 0 : 1].push_back({a, b, 1});
        } else {
            pulls_[0].push_back({a, b, 2});
            pulls_[1].push_back({a, b, 2});
        }
    }
    for (int a = 0; a < count_of(areas_); ++a) {
        if (at(areas_, a).members.empty()) continue;
        const Unit self{true, a};
        for (std::vector<Pull>& pulls : pulls_) pulls.push_back({low(self), high(self), 1});
    }
    // A thousand lines between the same two pull like one that is as strong.
    for (std::vector<Pull>& pulls : pulls_) {
        for (Pull& pull : pulls)
            if (pull.u > pull.v) std::swap(pull.u, pull.v);
        std::sort(pulls.begin(), pulls.end(), [](const Pull& p, const Pull& q) {
            return std::tie(p.u, p.v) < std::tie(q.u, q.v);
        });
        std::size_t kept = 0;
        for (const Pull& pull : pulls) {
            if (kept > 0 && pulls[kept - 1].u == pull.u && pulls[kept - 1].v == pull.v)
                pulls[kept - 1].weight += pull.weight;
            else
                pulls[kept++] = pull;
        }
        pulls.resize(kept);
    }
}

GridArea Placer::hull(const Unit& u) const {
    if (!u.is_area) return {line_[0][u.index], line_[0][u.index], line_[1][u.index], line_[1][u.index]};
    GridArea r{std::numeric_limits<int>::max(), std::numeric_limits<int>::min(),
               std::numeric_limits<int>::max(), std::numeric_limits<int>::min()};
    for (const int s : at(areas_, u.index).members) {
        r.col_lo = std::min(r.col_lo, line_[0][s]);
        r.col_hi = std::max(r.col_hi, line_[0][s]);
        r.row_lo = std::min(r.row_lo, line_[1][s]);
        r.row_hi = std::max(r.row_hi, line_[1][s]);
    }
    return r;
}

/// The first two children of the same area that share a cell, looking into the
/// innermost areas first.
bool Placer::overlapping(Unit& a, Unit& b) const {
    std::vector<GridArea> hulls;
    for (int i = 0; i < count_of(areas_); ++i) hulls.push_back(hull({true, i}));
    const auto meet = [](const GridArea& p, const GridArea& q) {
        return p.col_lo <= q.col_hi && q.col_lo <= p.col_hi && p.row_lo <= q.row_hi && q.row_lo <= p.row_hi;
    };
    for (const int i : deepest_first_) {
        const Area& area = at(areas_, i);
        // Who stands in which cell, in a table with room for twice as many.
        std::size_t slots = 16;
        while (slots < 2 * area.services.size()) slots *= 2;
        taken_.assign(slots, -1);
        for (const int s : area.services) {
            const int x = line_[0][s], y = line_[1][s];
            std::size_t slot = static_cast<std::size_t>(x) * 40503U + static_cast<std::size_t>(y);
            for (slot %= slots; taken_[slot] >= 0; slot = (slot + 1) % slots)
                if (line_[0][taken_[slot]] == x && line_[1][taken_[slot]] == y) {
                    a = {false, taken_[slot]};
                    b = {false, s};
                    return true;
                }
            taken_[slot] = s;
        }
        for (std::size_t k = 0; k < area.areas.size(); ++k) {
            const GridArea& own = at(hulls, area.areas[k]);
            if (own.col_hi < own.col_lo) continue;
            b = {true, area.areas[k]};
            for (std::size_t j = 0; j < k; ++j)
                if (meet(own, at(hulls, area.areas[j]))) {
                    a = {true, area.areas[j]};
                    return true;
                }
            for (const int s : area.services)
                if (meet(own, hull({false, s}))) {
                    a = {false, s};
                    return true;
                }
        }
    }
    return false;
}

/// How good the grid is: bends and detours of the lines, then its size.
long long Placer::cost() const {
    const Line& x = line_[0];
    const Line& y = line_[1];
    rows_.fill(y, x, services_);
    cols_.fill(x, y, services_);
    long long total = 0;
    for (const PlaceEdge& edge : in_.edges) {
        const int a = edge.from.service, b = edge.to.service;
        if (a == b) continue;
        const int dx = std::abs(x[a] - x[b]), dy = std::abs(y[a] - y[b]);
        const bool leaves_level = level(edge.from.side), arrives_level = level(edge.to.side);
        if (edge.from.side == edge.to.side) {
            total += 12 + 3 * (dx + dy);
        } else if (leaves_level == arrives_level) {
            const int off = leaves_level ? dy : dx, length = leaves_level ? dx : dy;
            total += 2 * length;
            if (off > 0) total += 12 + 4 * off;
            else if (leaves_level ? rows_.between(y[a], x[a], x[b]) : cols_.between(x[a], y[a], y[b]))
                total += 28;
        } else {
            total += 2 * (dx + dy);
            const int corner_x = leaves_level ? x[b] : x[a], corner_y = leaves_level ? y[a] : y[b];
            if (rows_.between(corner_y, corner_x, leaves_level ? x[a] : x[b])) total += 16;
            if (cols_.between(corner_x, corner_y, leaves_level ? y[b] : y[a])) total += 16;
        }
    }
    const GridArea whole = hull({true, 0});
    return total + std::max(2 * (whole.col_hi - whole.col_lo + 1), 3 * (whole.row_hi - whole.row_lo + 1));
}

/// Next to `a` something may stand already, and next to that. The last of this
/// stack, on the side of `a` that `axis` and `forward` name, as far as `b`
/// would run into it: many services that are all said to be on the right of
/// one go below each other one by one, not each through all the others.
Unit Placer::last_of_stack(const Unit& a, const Unit& b, int axis, bool forward) const {
    const auto lo = [&](const GridArea& r, int along) { return along == 0 ? r.col_lo : r.row_lo; };
    const auto hi = [&](const GridArea& r, int along) { return along == 0 ? r.col_hi : r.row_hi; };
    const GridArea own = hull(b), from = hull(a);
    const int size = hi(own, axis) - lo(own, axis) + 1;
    const int area = a.is_area ? at(areas_, a.index).parent : home_[static_cast<std::size_t>(a.index)];
    struct Near {
        int lo, hi;
        Unit unit;
    };
    std::vector<Near> near;
    const auto look = [&](const Unit& unit) {
        if (unit == a || unit == b) return;
        const GridArea r = hull(unit);
        if (r.col_hi < r.col_lo || lo(r, 1 - axis) > hi(own, 1 - axis) || lo(own, 1 - axis) > hi(r, 1 - axis)) return;
        // Seen in the direction of the search, so that it always goes up.
        near.push_back(forward ? Near{lo(r, axis), hi(r, axis), unit} : Near{-hi(r, axis), -lo(r, axis), unit});
    };
    for (const int s : at(areas_, area).services) look({false, s});
    for (const int child : at(areas_, area).areas) look({true, child});
    std::stable_sort(near.begin(), near.end(), [](const Near& p, const Near& q) { return p.lo < q.lo; });
    int edge = forward ? hi(from, axis) : -lo(from, axis);
    Unit last = a;
    for (const Near& next : near) {
        if (next.hi <= edge) continue;
        if (next.lo > edge + size) break;
        edge = next.hi;
        last = next.unit;
    }
    return last;
}

/// Put two children of an area beside or below each other, whichever suits
/// the lines best. When everything stated so far leaves no way to do it, the
/// latest of the statements in the way is given up.
void Placer::separate(const Unit& a, const Unit& b) {
    struct Choice {
        int axis;
        int u, v;
    };
    const Choice choices[] = {{0, high(last_of_stack(a, b, 0, true)), low(b)},
                              {1, high(last_of_stack(a, b, 1, true)), low(b)},
                              {1, high(b), low(last_of_stack(a, b, 1, false))},
                              {0, high(b), low(last_of_stack(a, b, 0, false))},
                              // Between `a` and what stands next to it.
                              {0, high(a), low(b)}, {1, high(a), low(b)},
                              {1, high(b), low(a)}, {0, high(b), low(a)}};
    const Choice* best = nullptr;
    long long best_cost = 0;
    int tried = 0;
    for (const Choice& choice : choices) {
        if (tried++ == 4 && best != nullptr) break;
        Line& line = line_[static_cast<std::size_t>(choice.axis)];
        const std::vector<int> saved = line.places();
        if (line.try_out(choice.u, choice.v, 1)) {
            const long long now = cost();
            if (best == nullptr || now < best_cost) {
                best = &choice;
                best_cost = now;
            }
        }
        line.restore(saved);
    }
    if (best != nullptr) {
        line_[static_cast<std::size_t>(best->axis)].add(best->u, best->v, 1, -1);
        return;
    }
    int latest = -1, latest_statement = -1;
    const Choice* freed = nullptr;
    for (const Choice& choice : choices) {
        const Line& line = line_[static_cast<std::size_t>(choice.axis)];
        for (const int r : line.chain(choice.v, choice.u))
            if (freed == nullptr || line.rule(r).statement > latest_statement) {
                freed = &choice;
                latest = r;
                latest_statement = line.rule(r).statement;
            }
    }
    if (freed != nullptr) line_[static_cast<std::size_t>(freed->axis)].drop(latest);
}

void Placer::shorten() {
    for (int axis = 0; axis < 2; ++axis) line_[static_cast<std::size_t>(axis)].shorten(pulls_[axis], work_);
}

/// Whether the side at which edge `e` leaves (or arrives) agrees with the places.
bool Placer::holds(int e, bool arriving) const {
    const PlaceEdge& edge = at(in_.edges, e);
    if (edge.from.service == edge.to.service || edge.from.side == edge.to.side) return true;
    const GridArea from = hull(unit_of(edge.from)), to = hull(unit_of(edge.to));
    const auto beyond = [](const GridArea& near, const GridArea& far, Side side) {
        switch (side) {
        case Side::Right: return far.col_lo > near.col_hi;
        case Side::Left: return far.col_hi < near.col_lo;
        case Side::Bottom: return far.row_lo > near.row_hi;
        default: return far.row_hi < near.row_lo;
        }
    };
    return arriving ? beyond(to, from, edge.to.side) : beyond(from, to, edge.from.side);
}

bool Placer::holds_align(int i) const {
    const PlaceAlign& align = at(in_.aligns, i);
    const Line& across = line_[align.row ? 1 : 0];
    const Line& lengthwise = line_[align.row ? 0 : 1];
    for (std::size_t k = 1; k < align.services.size(); ++k) {
        const int a = align.services[k - 1], b = align.services[k];
        if (across[a] != across[b] || lengthwise[a] >= lengthwise[b]) return false;
    }
    return true;
}

/// The arrangement that needs no statement: every area in rows of its
/// children. For a source whose statements lead nowhere.
void Placer::place_in_rows() {
    std::vector<int> x(static_cast<std::size_t>(services_), 0), y = x;
    std::vector<int> width(areas_.size(), 0), height(areas_.size(), 0);
    for (const int i : deepest_first_) {
        const Area& area = at(areas_, i);
        const int children = count_of(area.services) + count_of(area.areas);
        int per_row = 1;
        while (per_row * per_row < children) ++per_row;
        int col = 0, row = 0, tallest = 0, in_row = 0;
        const auto place = [&](const std::vector<int>& members, int w, int h) {
            if (in_row == per_row) {
                row += tallest;
                col = tallest = in_row = 0;
            }
            for (const int s : members) {
                at(x, s) += col;
                at(y, s) += row;
            }
            col += w;
            tallest = std::max(tallest, h);
            ++in_row;
            at(width, i) = std::max(at(width, i), col);
            at(height, i) = std::max(at(height, i), row + tallest);
        };
        for (const int s : area.services) place({s}, 1, 1);
        for (const int child : area.areas)
            if (!at(areas_, child).members.empty())
                place(at(areas_, child).members, at(width, child), at(height, child));
    }
    x.resize(static_cast<std::size_t>(services_) + 2 * areas_.size(), 0);
    y.resize(x.size(), 0);
    line_[0].restore(std::move(x));
    line_[1].restore(std::move(y));
}

PlaceResult Placer::run() {
    build_areas();
    state_rules();
    shorten();
    // Separating two things moves others, which may then need separating; each
    // time one more rule holds for good. The bound is for sources that keep
    // giving statements up.
    const int limit = 8 * (services_ + count_of(areas_)) + 256;
    int separated = 0;
    constexpr int kShortenings = 24;
    bool settled = false;
    for (int round = 0; !settled && separated <= limit; ++round) {
        Unit a, b;
        settled = true;
        while (separated <= limit && overlapping(a, b)) {
            separate(a, b);
            ++separated;
            settled = false;
        }
        if (!settled && round < kShortenings) shorten();
        else if (!settled) settled = !overlapping(a, b);
    }
    if (Unit a, b; overlapping(a, b)) place_in_rows();

    PlaceResult out;
    // Columns and rows nobody stands in are left out.
    std::vector<int> used[2];
    for (int axis = 0; axis < 2; ++axis) {
        for (int s = 0; s < services_; ++s) used[axis].push_back(line_[static_cast<std::size_t>(axis)][s]);
        std::sort(used[axis].begin(), used[axis].end());
        used[axis].erase(std::unique(used[axis].begin(), used[axis].end()), used[axis].end());
    }
    const auto rank = [&](int axis, int place) {
        return static_cast<int>(std::lower_bound(used[axis].begin(), used[axis].end(), place) -
                                used[axis].begin());
    };
    for (int s = 0; s < services_; ++s) out.services.push_back({rank(0, line_[0][s]), rank(1, line_[1][s])});
    out.cols = count_of(used[0]);
    out.rows = count_of(used[1]);
    for (std::size_t g = 0; g < in_.group_parent.size(); ++g) {
        GridArea area;
        const Unit unit{true, at(group_area_, static_cast<int>(g))};
        if (!at(areas_, unit.index).members.empty()) {
            const GridArea r = hull(unit);
            area = {rank(0, r.col_lo), rank(0, r.col_hi), rank(1, r.row_lo), rank(1, r.row_hi)};
        }
        out.groups.push_back(area);
    }
    for (int e = 0; e < edges(); ++e)
        for (const bool arriving : {false, true})
            if (!holds(e, arriving)) {
                out.broken_edges.push_back({e, arriving});
                break;
            }
    for (int i = 0; i < count_of(in_.aligns); ++i)
        if (!holds_align(i)) out.broken_aligns.push_back(i);
    return out;
}

} // namespace

PlaceResult place_services(const PlaceInput& input) {
    if (input.service_group.empty()) return {};
    return Placer(input).run();
}

} // namespace cdiagram::detail
