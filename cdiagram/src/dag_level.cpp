// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "dag_level.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <utility>

#include <ckplots/math.hpp>
#include <cworks/app_error.hpp>

#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "title_place.hpp"

namespace cdiagram::detail::level {

void Box::add(double blo, double bhi, double dlo, double dhi) {
    if (!any) {
        b_lo = blo; b_hi = bhi; d_lo = dlo; d_hi = dhi;
        any = true;
        return;
    }
    b_lo = std::min(b_lo, blo); b_hi = std::max(b_hi, bhi);
    d_lo = std::min(d_lo, dlo); d_hi = std::max(d_hi, dhi);
}

void Box::unite(const Box& other) {
    if (other.any) add(other.b_lo, other.b_hi, other.d_lo, other.d_hi);
}

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

/// Above this many items the ordering does without its most expensive step.
constexpr std::size_t kMaxTransposed = 6000;
/// A round of the ordering sorts every item once at each level it is nested in.
/// So many of these steps are made from each start; 6000 items in 12 frames
/// around each other are no reason yet to make fewer rounds.
constexpr std::size_t kMaxSorted = 2000000;

constexpr double kLoopReach = 24.0;    ///< how far a self-loop leaves its node
constexpr double kLoopStep = 14.0;     ///< from what is there to the next loop
constexpr double kLoopLabelGap = 6.0;  ///< between a loop and its label
constexpr double kLoopHalf = 8.0;      ///< half the opening of the first loop
constexpr double kEndLabelGap = 8.0;   ///< between a line and a label beside it
constexpr double kFrameCorner = 12.0;  ///< a line keeps this far from a frame's corner
constexpr double kClearance = 5.0;     ///< a straight line passes a box at this distance
constexpr double kSteepest = 1.7;      ///< breadth per depth a straight line may cover
constexpr double kStub = 0.4;          ///< how much of a gap a line runs along the flow
constexpr double kPortStep = 15.0;     ///< between two lines at the same side of a node
constexpr double kPortLeast = 8.0;     ///< the same at a crowded side: as wide as an arrowhead
constexpr double kNodeCorner = 8.0;    ///< and from a node's corner
constexpr double kBendRoom = 12.0;     ///< along the flow, for a line that goes across it
constexpr double kLoopCorner = 10.0;   ///< the radius of a loop's corners
constexpr double kTrack = 7.0;         ///< between two lines that go across side by side
constexpr double kWideTrack = 12.0;    ///< and where there is room to spare
constexpr double kTurnRoom = 6.5;      ///< from where a line may turn to the first track
constexpr double kTrackCorner = 12.0;  ///< the radius of the corners there
constexpr double kShortWay = 24.0;     ///< what goes less far across is no piece to follow
constexpr double kLongWay = 150.0;     ///< what goes farther is level
constexpr double kHead = 10.0;         ///< the length of a plain arrowhead: a line bends behind it
constexpr double kUpright = 6.0;       ///< and before its label, which it leaves in the same line
constexpr double kCorner = 4.0;        ///< along the flow, for the bend itself
constexpr double kPast = 4.0;          ///< and past the label of its end, which stands beside it
constexpr double kLabelRoom = kUpright + 2.0 * kCorner;  ///< between a mark and a label
/// How much of a line shows between a title that interrupts it and what comes
/// next: 12 px to see, and 3 that the line keeps from the title.
constexpr double kSeen = 15.0;

/// The layers of one rank: its nodes, then what lies between them and the
/// next rank's — labels at the start of a line, in its middle, at its end.
enum Sub : int { kNodes = 0, kStartLabels = 1, kMidLabels = 2, kEndLabels = 3, kSubs = 4 };

struct Arc {
    int u = 0;
    int v = 0;
    int len = 0;
    int edge = -1;  ///< the edge it came from, -1 for a cluster's border arc
};

struct Item {
    enum class Kind : unsigned char { Node, Bend, Label, EndLabel, Filler };
    Kind kind = Kind::Node;
    int layer = 0;
    int cluster = -1;
    double lo = 0.0;     ///< what it covers before its line or centre…
    double hi = 0.0;     ///< …and after it, across the flow
    double depth = 0.0;  ///< what it covers along the flow
    double sep = 0.0;    ///< its share of the gap to a neighbour
};

/// `b` stands at least `sep` after `a`.
struct Gap {
    int a = 0;
    int b = 0;
    double sep = 0.0;
};

/// One self-loop: where its line runs and where its labels begin, measured
/// from the side of the node, and half its opening there.
struct Loop {
    int edge = -1;
    double reach = 0.0;
    double half = 0.0;
    double label_lo = 0.0;
    double ends_lo = 0.0;    ///< where the labels of its two ends begin…
    double ends_half = 0.0;  ///< …and how far from the middle
};

/// What a line passes on its way: `in` and `out` are where it enters and
/// leaves the layer, `x` is where it stands in it.
struct Stop {
    int item = -1;   ///< -1 = the side of a frame
    double x = 0.0;
    double in = 0.0;
    double out = 0.0;
    double port = 0.0;  ///< where on a node, from its middle
    double mark = 0.0;  ///< how far a mark reaches beyond the layer
    bool marked = false;
    double end = 0.0;   ///< where in it a line begins or ends
    double shy = 0.0;   ///< how far its border there is from that of the layer
    int layer = 0;      ///< the layer it is in, or whose border the frame meets

    double at() const { return x + port; }
};

/// A line on its way from one layer to the next that does not go straight on.
struct Pass {
    int edge = 0;
    int step = 0;       ///< which part of its way
    double from = 0.0;
    double to = 0.0;
    double before = 0.0, behind = 0.0;  ///< what it goes along the flow at least, at both ends
    bool across = false;                ///< most of it goes across the flow
    bool stepped = false;
    double share = 0.5;                 ///< where in the gap, when it is alone
    int track = 0;

    double lo() const { return std::min(from, to); }
    double hi() const { return std::max(from, to); }
};

/// Lines whose ways across the flow overlap, each on a track of its own.
struct Bundle {
    std::vector<Pass> passes{};
    int tracks = 1;
    double before = 0.0, behind = 0.0;

    double depth() const { return before + behind + kTrack * static_cast<double>(tracks - 1); }
};

/// The loops of one node, each around the one before it.
struct LoopSet {
    std::vector<Loop> loops{};
    double extent = 0.0;  ///< all of them together, labels included
    double depth = 0.0;   ///< the same along the side
};

/// The labels of the two ends of a loop stand outside it, one on either side,
/// each in this room.
Extent ends_of(const Edge& e) {
    Extent ends;
    for (const Extent& label : {e.from_label, e.to_label})
        if (!label.empty()) ends = {std::max(ends.b, label.b), std::max(ends.d, label.d)};
    return ends;
}

double longest_mark(const Edge& e) { return std::max(e.from_mark, e.to_mark); }

bool any_marked(const std::vector<Edge>& loops) {
    return std::any_of(loops.begin(), loops.end(), [](const Edge& e) { return longest_mark(e) > 0.0; });
}

/// Half the opening of each loop when it passes around the labels of the one
/// before it: `first` for the innermost, then at least `apart` more each time.
std::vector<double> nested_openings(const std::vector<Edge>& loops, double first, double apart) {
    std::vector<double> out;
    double half = first;
    for (std::size_t i = 0; i < loops.size(); ++i) {
        if (i > 0) {
            const Edge& inner = loops[i - 1];
            const Extent ends = ends_of(inner);
            half += apart;
            if (!inner.label.empty()) half = std::max(half, inner.label.d / 2.0 + kClearance);
            if (!ends.empty()) half = std::max(half, out.back() + kEndLabelGap + ends.d + kClearance);
        }
        out.push_back(half);
    }
    return out;
}

/// `half_depth` is half the length of the side they leave from.
LoopSet nest_loops(const std::vector<int>& edges, const std::vector<Edge>& all, double half_depth) {
    LoopSet set;
    if (edges.empty()) return set;
    std::vector<Edge> own;
    for (const int edge : edges) own.push_back(all[static_cast<std::size_t>(edge)]);
    const double step =
        std::min(kLoopHalf, std::max(1.0, (half_depth - 2.0) / static_cast<double>(edges.size())));
    // Loops with marks at their ends stand as far apart as lines with marks do.
    const bool marked = any_marked(own);
    double apart = step;
    if (marked && edges.size() > 1)
        apart = std::min(kPortStep, std::max(1.0, (half_depth - 2.0 - step) / static_cast<double>(edges.size() - 1)));
    // The labels stand right beside their own loop if the next loop can pass
    // around them, and beyond all loops, in their order, if one cannot.
    const std::vector<double> openings = nested_openings(own, step, apart);
    const bool around = openings.back() <= std::max(half_depth - 2.0, step);
    double at = kLoopReach;
    for (std::size_t i = 0; i < own.size(); ++i) {
        Loop& loop = set.loops.emplace_back();
        const Extent label = own[i].label, ends = ends_of(own[i]);
        loop.edge = edges[i];
        loop.half = openings[i];
        if (!around) loop.half = marked ? step + apart * static_cast<double>(i) : step * static_cast<double>(i + 1);
        loop.reach = std::max(at, marked ? longest_mark(own[i]) + kLoopCorner + 4.0 : 0.0);
        set.extent = loop.reach + 2.0;
        set.depth = std::max(set.depth, label.d);
        if (around) {
            if (!label.empty()) {
                loop.label_lo = loop.reach + kLoopLabelGap;
                set.extent = loop.label_lo + label.b;
            }
            if (!ends.empty()) {
                loop.ends_lo = kLoopLabelGap;
                loop.ends_half = loop.half + kEndLabelGap;
                set.extent = std::max(set.extent, loop.ends_lo + ends.b);
                set.depth = std::max(set.depth, 2.0 * (loop.ends_half + ends.d));
            }
        }
        at = set.extent + kLoopStep;
    }
    if (!around)
        for (std::size_t i = 0; i < own.size(); ++i) {
            // One above the other: that of the one end, of the line, of the other.
            Loop& loop = set.loops[i];
            const Extent label = own[i].label, ends = ends_of(own[i]);
            if (label.empty() && ends.empty()) continue;
            loop.label_lo = loop.ends_lo = set.extent + kLoopLabelGap;
            loop.ends_half = label.d / 2.0 + kClearance;
            set.extent = loop.label_lo + std::max(label.b, ends.b);
            if (!ends.empty()) set.depth = std::max(set.depth, 2.0 * (loop.ends_half + ends.d));
        }
    return set;
}

/// Inversions in `seq`: the crossings between two layers. 64-bit on every
/// platform, because a dense layer has O(k²) of them. Merge sort, so that a
/// layer with thousands of lines costs no more than sorting it.
long long inversions(std::vector<int>& seq, std::vector<int>& buffer) {
    long long total = 0;
    const std::size_t n = seq.size();
    buffer.resize(n);
    for (std::size_t width = 1; width < n; width *= 2) {
        for (std::size_t lo = 0; lo < n; lo += 2 * width) {
            const std::size_t mid = std::min(lo + width, n);
            const std::size_t hi = std::min(lo + 2 * width, n);
            std::size_t i = lo, j = mid, k = lo;
            while (i < mid && j < hi) {
                if (seq[j] < seq[i]) {
                    total += static_cast<long long>(mid - i);
                    buffer[k++] = seq[j++];
                } else {
                    buffer[k++] = seq[i++];
                }
            }
            while (i < mid) buffer[k++] = seq[i++];
            while (j < hi) buffer[k++] = seq[j++];
        }
        seq.swap(buffer);
    }
    return total;
}

/// Pairs (x of a, y of b) with x > y: the crossings of the lines of two
/// neighbours when `a` stands before `b`. Both lists are sorted.
long long pair_crossings(const std::vector<int>& a, const std::vector<int>& b) {
    long long total = 0;
    std::size_t j = 0;
    for (const int x : a) {
        while (j < b.size() && b[j] < x) ++j;
        total += static_cast<long long>(j);
    }
    return total;
}

/// The part of the straight line from `p` to `q` inside the box, as fractions
/// of its length; false when there is none.
bool part_inside(Spot p, Spot q, const Box& box, double& t0, double& t1) {
    t0 = 0.0;
    t1 = 1.0;
    const auto clip = [&](double from, double delta, double lo, double hi) {
        if (delta == 0.0) return from > lo && from < hi;
        double a = (lo - from) / delta, b = (hi - from) / delta;
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
        return t0 < t1;
    };
    return clip(p.b, q.b - p.b, box.b_lo, box.b_hi) && clip(p.d, q.d - p.d, box.d_lo, box.d_hi);
}

/// A corner of a line, and how much of it may be rounded off.
struct Turn {
    Spot at{};
    double cap = kInf;
};

/// The line through `turns`: corners rounded by a quadratic curve that stays
/// inside the corner's own triangle. A spline through the points would
/// overshoot, and what lies beside a line is a node or a label. No curve
/// reaches past the turn before or after its own, even one the line goes
/// straight through: turns mark the borders of the layers, and beyond one
/// begins what the line must keep clear of.
std::vector<Spot> trace(const std::vector<Turn>& turns, DagCurve curve) {
    std::vector<Turn> way;
    way.reserve(turns.size());
    for (const Turn& turn : turns)
        if (way.empty() || std::abs(turn.at.b - way.back().at.b) > 1e-9 ||
            std::abs(turn.at.d - way.back().at.d) > 1e-9)
            way.push_back(turn);
    // Turns that do not turn only cost bytes, so they are not drawn.
    std::vector<char> bends(way.size(), 0);
    for (std::size_t i = 1; i + 1 < way.size(); ++i) {
        const Spot a = way[i - 1].at, p = way[i].at, c = way[i + 1].at;
        const double cross = (p.b - a.b) * (c.d - p.d) - (p.d - a.d) * (c.b - p.b);
        bends[i] = std::abs(cross) > 1e-7 ? 1 : 0;
    }
    constexpr int kSteps = 8;  // of the curve at a bend
    std::vector<Spot> out;
    out.reserve(2 + static_cast<std::size_t>(std::count(bends.begin(), bends.end(), 1)) *
                        (curve == DagCurve::Smooth ? kSteps + 1 : 1));
    const auto put = [&](Spot s) {
        if (out.empty() || std::abs(s.b - out.back().b) > 1e-9 || std::abs(s.d - out.back().d) > 1e-9)
            out.push_back(s);
    };
    if (way.empty()) return out;
    put(way.front().at);
    for (std::size_t i = 1; i + 1 < way.size(); ++i) {
        if (!bends[i]) continue;
        const Spot a = way[i - 1].at, p = way[i].at, c = way[i + 1].at;
        if (curve != DagCurve::Smooth) {
            put(p);
            continue;
        }
        const double la = ckplots::math::hypot(a.b - p.b, a.d - p.d);
        const double lc = ckplots::math::hypot(c.b - p.b, c.d - p.d);
        double ra = std::min(bends[i - 1] ? la / 2.0 : la, way[i].cap);
        double rc = std::min(bends[i + 1] ? lc / 2.0 : lc, way[i].cap);
        // A curve far longer on one side than on the other looks like a kink.
        ra = std::min(ra, rc * 3.0);
        rc = std::min(rc, ra * 3.0);
        const Spot from{p.b + (a.b - p.b) / la * ra, p.d + (a.d - p.d) / la * ra};
        const Spot to{p.b + (c.b - p.b) / lc * rc, p.d + (c.d - p.d) / lc * rc};
        put(from);
        for (int s = 1; s < kSteps; ++s) {
            const double t = static_cast<double>(s) / kSteps, u = 1.0 - t;
            put({u * u * from.b + 2.0 * u * t * p.b + t * t * to.b,
                 u * u * from.d + 2.0 * u * t * p.d + t * t * to.d});
        }
        put(to);
    }
    put(way.back().at);
    return out;
}

/// One connected part of a level. Every cluster in it has members, and every
/// edge can be drawn.
class Component {
public:
    Component(const Graph& graph, const Spacing& spacing, Account& account)
        : g_(graph), s_(spacing), account_(account), n_(static_cast<int>(graph.nodes.size())),
          cn_(static_cast<int>(graph.clusters.size())), m_(static_cast<int>(graph.edges.size())) {}

    Layout run() {
        read_clusters();
        read_loops();
        assign_ranks();
        build_layers();
        order_layers();
        order_end_labels();
        measure_layers();
        size_titles_beside();
        assign_breadth();
        assign_ports();
        place_landings();
        place_titles_across();
        assign_depth();
        assign_tracks();
        return finish();
    }

private:
    int enter(int c) const { return n_ + 2 * c; }
    int leave(int c) const { return n_ + 2 * c + 1; }
    bool is_loop(const Edge& e) const { return e.from == e.to; }

    void read_clusters();
    void read_loops();
    void assign_ranks();
    std::vector<char> cut_cycles(const std::vector<Arc>& arcs, int vertices) const;
    static std::vector<int> topological(const std::vector<Arc>& arcs, const std::vector<char>& cut,
                                        int vertices);
    void tighten(const std::vector<Arc>& arcs, const std::vector<int>& order,
                 std::vector<int>& rank) const;
    void build_layers();
    int add_item(Item item, std::size_t line);
    void link(int upper, int lower);
    void order_layers();
    void order_end_labels();
    std::vector<std::vector<int>> first_visit_order() const;
    void reindex();
    long long crossings();
    void sort_layer(int layer, bool use_up, bool late_ties);
    void transpose();
    void group_clusters();
    void arrange(const std::vector<int>& items, int cluster, const std::vector<double>* keys,
                 std::vector<int>& out);
    void assign_breadth();
    void read_gaps();
    void mark_conflicts();
    bool may_align(int upper, int lower) const;
    std::vector<int> align(bool from_top, bool from_left) const;
    bool compact(const std::vector<int>& root, bool mirrored, std::vector<double>& x) const;
    bool beside_labels(int item, Sub sub) const {
        return item >= n_ && sub_of_[items_[item].layer] % kSubs == sub;
    }
    void settle_end_labels();
    double port_range(int node) const;
    void assign_ports();
    void place_landings();
    void measure_layers();
    void size_titles_beside();
    void place_titles_across();
    void assign_depth();
    void stack_layers();
    std::vector<std::vector<Stop>> stops(const std::vector<Box>& frames) const;
    bool ends_at(const Stop& stop) const { return stop.item < n_; }  // at a node or a frame
    double straight(const Stop& stop) const;
    double stub(const Stop& stop, double gap, bool flat) const;
    bool direct(const Stop& a, const Stop& b) const;
    void assign_tracks();
    void keep_for_marks();
    std::vector<Box> frames() const;
    Layout finish();
    void draw_loops(Layout& out) const;
    Box beside_strip(int c, const Box& frame) const;
    std::vector<Turn> straight_past_titles(std::vector<Turn> turns, const std::vector<Box>& frames) const;
    std::vector<PlacedTitle> finish_titles(const Layout& out) const;
    bool clear(int item, Spot from, Spot to) const;

    /// The mark at the upper, or at the lower end of an edge.
    double mark(int edge, bool at_tail) const {
        const Edge& e = g_.edges[edge];
        return at_tail != (flipped_[edge] != 0) ? e.from_mark : e.to_mark;
    }
    /// The upper, or the lower end of an edge in the order of the layers.
    DagEnd end(int edge, bool at_tail) const {
        const Edge& e = g_.edges[edge];
        return at_tail != (flipped_[edge] != 0) ? e.from : e.to;
    }
    /// The rank a line leaves, or comes to.
    int rank_of(DagEnd end, bool at_tail) const {
        if (!end.is_cluster) return rank_[end.index];
        return at_tail ? last_[end.index] : first_[end.index];
    }
    /// How far a line is from its end when it comes to the open space between
    /// its rank and the next, where lines may bend: a node may be less deep
    /// than others of its rank, and the frames of that rank stand in between.
    double to_open(int edge, bool at_tail) const {
        const DagEnd e = end(edge, at_tail);
        const int r = rank_of(e, at_tail);
        const double frames = at_tail ? close_at_[r] : open_at_[r];
        if (e.is_cluster) return frames - (at_tail ? below_ : above_)[e.index];
        return frames + (thick_[items_[e.index].layer] - g_.nodes[e.index].size.d) / 2.0;
    }
    /// What of a mark reaches into that space.
    double mark_beyond(int edge, bool at_tail) const {
        return std::max(0.0, mark(edge, at_tail) - to_open(edge, at_tail));
    }
    /// How far a label keeps from the end of a line with such a mark.
    double lead(double mark) const {
        return mark > 0.0 ? std::max(s_.label, mark + kLabelRoom) : s_.label;
    }

    int innermost(DagEnd end) const {
        return end.is_cluster ? g_.clusters[end.index].parent : g_.nodes[end.index].cluster;
    }
    // These are asked for every item in every round, so none of them walks
    // along the parents: the path of a cluster names the one at each depth.
    std::size_t depth(int c) const { return c < 0 ? 0 : path_[c].size(); }
    bool covers(int c, int inner) const {
        return inner >= 0 && depth(inner) >= depth(c) && path_[inner][depth(c) - 1] == c;
    }
    int common(int a, int b) const {
        for (int x = a; x >= 0; x = g_.clusters[x].parent)
            if (covers(x, b)) return x;
        return -1;
    }
    /// The cluster directly inside `outer` that holds `inner`, one of those
    /// inside `outer` or that one itself; -1 if it is that one.
    int child_of(int outer, int inner) const {
        return depth(inner) > depth(outer) ? path_[inner][depth(outer)] : -1;
    }
    /// The innermost cluster that holds all `items`.
    int around(const std::vector<int>& items) const {
        int c = items_[items.front()].cluster;
        for (const int i : items)
            while (c >= 0 && !covers(c, items_[i].cluster)) c = g_.clusters[c].parent;
        return c;
    }

    const Graph& g_;
    const Spacing& s_;
    Account& account_;
    const int n_;
    const int cn_;
    const int m_;

    // Clusters: who is in whom.
    std::vector<std::vector<int>> members_;   ///< of a cluster and all it encloses
    std::vector<std::vector<int>> path_;      ///< from the outermost cluster to this one
    std::vector<Insets> inset_;
    /// Per cluster, those of its path that stand side by side with others.
    std::vector<std::vector<int>> rivals_;
    std::vector<int> group_of_;               ///< for arrange(): -1 for every cluster between its uses
    std::vector<LoopSet> node_loops_;
    std::vector<LoopSet> cluster_loops_;

    // Ranks.
    std::vector<int> rank_;                   ///< per node
    std::vector<char> flipped_;               ///< per edge: it runs against the flow
    std::vector<int> first_, last_;           ///< ranks a cluster spans
    int ranks_ = 0;

    // Layers. The first n_ items are the nodes.
    std::vector<int> layer_of_;               ///< per rank * kSubs + Sub, -1 = not used
    std::vector<int> sub_of_;                 ///< and back
    std::vector<Item> items_;
    std::vector<std::vector<int>> up_, down_;           ///< the lines between layers
    std::vector<std::vector<int>> pull_up_, pull_down_; ///< and what else holds items together
    std::vector<std::vector<int>> chain_;     ///< per edge: its items from tail to head
    std::vector<int> label_item_, start_item_, end_item_;
    struct Landing { int item; int cluster; bool below; };
    std::vector<Landing> landings_;           ///< where a line meets a frame
    std::vector<double> landing_at_;          ///< and where across the flow
    std::vector<std::vector<int>> group_;     ///< edges with the same two ends
    std::vector<int> sideways_;               ///< edges between ends that share their ranks
    std::vector<double> aside_;               ///< per cluster: room for those beside its frame
    std::vector<std::vector<int>> layers_;
    std::vector<int> pos_;

    // Coordinates.
    std::vector<std::vector<char>> conflict_; ///< parallel to up_
    std::vector<Gap> gaps_;                   ///< over items, then the two sides of each frame
    std::vector<double> x_;
    std::vector<double> frame_lo_, frame_hi_;
    /// Where on a node, from its middle, the line of an edge leaves the upper
    /// one of its nodes and arrives at the lower one.
    std::vector<double> tail_port_, head_port_;
    std::vector<char> bends_below_, bends_above_;  ///< per rank: a line does, beside an end label
    std::vector<char> turns_below_, turns_above_;  ///< per rank: …and behind it
    std::vector<double> marks_below_, marks_above_;  ///< per rank: how far marks reach beyond it
    std::vector<double> thick_, center_;      ///< per layer
    /// Per cluster, the deepest item directly in it in its first layer, and in
    /// its last; -kInf where only clusters inside it have any.
    std::vector<double> deepest_first_, deepest_last_;
    std::vector<double> above_, below_;       ///< per cluster: its frame, beyond its first and last layer
    std::vector<double> open_at_, close_at_;  ///< per rank: the farthest of them
    std::vector<std::vector<Bundle>> bundles_;  ///< per layer: between it and the next
    std::vector<double> least_;               ///< and the least that all lines need there
    double depth_ = 0.0;

    // Titles.
    std::vector<int> title_way_;
    std::vector<double> title_at_;            ///< where each begins, along its side of the frame
};

// -- structure ------------------------------------------------------------------

void Component::read_clusters() {
    members_.resize(static_cast<std::size_t>(cn_));
    path_.resize(static_cast<std::size_t>(cn_));
    inset_.reserve(static_cast<std::size_t>(cn_));
    std::map<int, int> children;
    for (int c = 0; c < cn_; ++c) {
        const Cluster& cluster = g_.clusters[c];
        // The side of the title is the title's to set, once it has its size.
        inset_.push_back(cluster.inset);
        if (cluster.parent >= 0) path_[c] = path_[cluster.parent];
        path_[c].push_back(c);
        ++children[cluster.parent];
    }
    for (int c = 0; c < cn_; ++c) {
        const int parent = g_.clusters[c].parent;
        rivals_.push_back(parent >= 0 ? rivals_[parent] : std::vector<int>{});
        if (children[parent] > 1) rivals_[c].push_back(c);
    }
    group_of_.assign(static_cast<std::size_t>(cn_), -1);
    for (int i = 0; i < n_; ++i)
        for (int c = g_.nodes[i].cluster; c >= 0; c = g_.clusters[c].parent)
            members_[c].push_back(i);
}

void Component::read_loops() {
    std::vector<std::vector<int>> of_node(static_cast<std::size_t>(n_)), of_cluster(static_cast<std::size_t>(cn_));
    for (int k = 0; k < m_; ++k) {
        const Edge& e = g_.edges[k];
        if (is_loop(e)) (e.from.is_cluster ? of_cluster : of_node)[e.from.index].push_back(k);
    }
    for (int i = 0; i < n_; ++i)
        node_loops_.push_back(of_node[i].empty() ? LoopSet{}
                                                 : nest_loops(of_node[i], g_.edges, g_.nodes[i].size.d / 2.0));
    // How long a frame gets is not known yet, only what it is at least.
    for (int c = 0; c < cn_; ++c)
        cluster_loops_.push_back(of_cluster[c].empty()
                                     ? LoopSet{}
                                     : nest_loops(of_cluster[c], g_.edges,
                                                  (inset_[c].d_lo + inset_[c].d_hi) / 2.0 + kLoopHalf));
}

// -- 1. ranks -------------------------------------------------------------------

/// Which arcs have to go so that no cycle is left. Only arcs that came from an
/// edge are ever cut: "this cluster contains that node" cannot be turned
/// round, so when a walk closes a cycle on a border arc, the last real edge on
/// the way there is cut instead and the walk begins again.
std::vector<char> Component::cut_cycles(const std::vector<Arc>& arcs, int vertices) const {
    std::vector<std::vector<int>> adj(static_cast<std::size_t>(vertices));
    for (std::size_t a = 0; a < arcs.size(); ++a)
        adj[arcs[a].u].push_back(static_cast<int>(a));
    std::vector<char> cut(arcs.size(), 0);
    struct Step { int vertex; std::size_t next; int arc; };
    const auto walk = [&]() -> bool {
        std::vector<char> color(static_cast<std::size_t>(vertices), 0);
        std::vector<Step> stack;  // iterative, so a long chain cannot overflow
        for (int s = 0; s < vertices; ++s) {
            if (color[s] != 0) continue;
            color[s] = 1;
            stack.push_back({s, 0, -1});
            while (!stack.empty()) {
                Step& top = stack.back();
                if (top.next >= adj[top.vertex].size()) {
                    color[top.vertex] = 2;
                    stack.pop_back();
                    continue;
                }
                const int a = adj[top.vertex][top.next++];
                if (cut[a]) continue;
                const int v = arcs[a].v;
                if (color[v] == 0) {
                    color[v] = 1;
                    stack.push_back({v, 0, a});
                } else if (color[v] == 1) {
                    if (arcs[a].edge >= 0) {
                        cut[a] = 1;
                        continue;
                    }
                    for (std::size_t i = stack.size(); i-- > 0 && stack[i].vertex != v;)
                        if (arcs[stack[i].arc].edge >= 0) {
                            cut[stack[i].arc] = 1;
                            return false;
                        }
                }
            }
        }
        return true;
    };
    while (!walk()) {}
    return cut;
}

std::vector<int> Component::topological(const std::vector<Arc>& arcs, const std::vector<char>& cut,
                                        int vertices) {
    std::vector<std::vector<int>> out(static_cast<std::size_t>(vertices));
    std::vector<int> pending(static_cast<std::size_t>(vertices), 0);
    for (std::size_t a = 0; a < arcs.size(); ++a) {
        if (!cut.empty() && cut[a]) continue;
        out[arcs[a].u].push_back(arcs[a].v);
        ++pending[arcs[a].v];
    }
    std::vector<int> order;
    order.reserve(static_cast<std::size_t>(vertices));
    for (int v = 0; v < vertices; ++v)
        if (pending[v] == 0) order.push_back(v);
    for (std::size_t head = 0; head < order.size(); ++head)
        for (const int w : out[order[head]])
            if (--pending[w] == 0) order.push_back(w);
    return order;
}

/// Ranking by the longest path puts every node as early as it can stand, so a
/// source far from what it feeds gets a line across the whole drawing. Move
/// nodes towards the side most of their lines go to while that makes the
/// lines, taken together, shorter.
void Component::tighten(const std::vector<Arc>& arcs, const std::vector<int>& order,
                        std::vector<int>& rank) const {
    const int vertices = static_cast<int>(rank.size());
    std::vector<std::vector<std::pair<int, int>>> in(static_cast<std::size_t>(vertices)),
        out(static_cast<std::size_t>(vertices));
    std::vector<int> pull(static_cast<std::size_t>(vertices), 0);  // lines after - lines before
    std::vector<int> lines_in(static_cast<std::size_t>(vertices), 0);
    std::vector<int> lines_out(static_cast<std::size_t>(vertices), 0);
    for (const Arc& arc : arcs) {
        out[arc.u].push_back({arc.v, arc.len});
        in[arc.v].push_back({arc.u, arc.len});
        if (arc.edge < 0) continue;
        ++lines_out[arc.u];
        ++lines_in[arc.v];
    }
    const auto cost = [&](const std::vector<int>& r) {
        long long total = 0;
        for (const Arc& arc : arcs)
            if (arc.edge >= 0) total += r[arc.v] - r[arc.u];
        for (int c = 0; c < cn_; ++c) {
            int lo = std::numeric_limits<int>::max(), hi = std::numeric_limits<int>::min();
            for (const int i : members_[c]) {
                lo = std::min(lo, r[i]);
                hi = std::max(hi, r[i]);
            }
            total += hi - lo;
        }
        return total;
    };
    std::vector<int> best = rank;
    long long best_cost = cost(rank);
    for (int pass = 0; pass < 3; ++pass) {
        const int bottom = *std::max_element(rank.begin(), rank.end());
        for (std::size_t i = order.size(); i-- > 0;) {
            const int v = order[i];
            int hi = std::numeric_limits<int>::max();
            for (const auto& [w, len] : out[v]) hi = std::min(hi, rank[w] - len);
            const bool border = v >= n_;
            if (border && (v - n_) % 2 == 1)
                rank[v] = out[v].empty() ? bottom : hi;
            else if (!out[v].empty() && (border || (lines_out[v] > 0 && lines_out[v] >= lines_in[v])))
                rank[v] = hi;
        }
        for (const int v : order) {
            if (in[v].empty()) continue;
            int lo = std::numeric_limits<int>::min();
            for (const auto& [u, len] : in[v]) lo = std::max(lo, rank[u] + len);
            const bool border = v >= n_;
            const bool leaving = border && (v - n_) % 2 == 1;
            if (leaving || (lines_in[v] > 0 && (border || lines_in[v] >= lines_out[v]))) rank[v] = lo;
        }
        const long long now = cost(rank);
        if (now >= best_cost) break;
        best_cost = now;
        best = rank;
    }
    rank = best;
}

void Component::assign_ranks() {
    // The nodes, and for every cluster one vertex before all it holds and one
    // after, so that an edge which names a cluster ranks all of it.
    const int vertices = n_ + 2 * cn_;
    std::vector<char> alone(static_cast<std::size_t>(n_), 1);
    std::vector<Arc> arcs;
    for (int c = 0; c < cn_; ++c) {
        arcs.push_back({enter(c), leave(c), 0, -1});
        const int p = g_.clusters[c].parent;
        if (p < 0) continue;
        arcs.push_back({enter(p), enter(c), 0, -1});
        arcs.push_back({leave(c), leave(p), 0, -1});
    }
    for (const Edge& e : g_.edges) {
        if (is_loop(e)) continue;
        if (!e.from.is_cluster) alone[e.from.index] = 0;
        if (!e.to.is_cluster) alone[e.to.index] = 0;
    }
    for (int i = 0; i < n_; ++i) {
        const int c = g_.nodes[i].cluster;
        if (c < 0 || alone[i]) continue;
        arcs.push_back({enter(c), i, 0, -1});
        arcs.push_back({i, leave(c), 0, -1});
    }
    for (int k = 0; k < m_; ++k) {
        const Edge& e = g_.edges[k];
        if (is_loop(e)) continue;
        arcs.push_back({e.from.is_cluster ? leave(e.from.index) : e.from.index,
                        e.to.is_cluster ? enter(e.to.index) : e.to.index,
                        std::max(1, e.min_length), k});
    }

    // A cut edge that agrees with the order of the rest was cut for nothing;
    // one that does not is turned round. Either way it still draws the way it
    // was written.
    flipped_.assign(static_cast<std::size_t>(m_), 0);
    const std::vector<char> cut = cut_cycles(arcs, vertices);
    {
        const std::vector<int> order = topological(arcs, cut, vertices);
        std::vector<int> place(static_cast<std::size_t>(vertices), 0);
        for (std::size_t i = 0; i < order.size(); ++i) place[order[i]] = static_cast<int>(i);
        for (std::size_t a = 0; a < arcs.size(); ++a) {
            if (!cut[a] || place[arcs[a].u] < place[arcs[a].v]) continue;
            // Turned round, it joins the other borders of its clusters.
            const Edge& e = g_.edges[arcs[a].edge];
            flipped_[arcs[a].edge] = 1;
            arcs[a].u = e.to.is_cluster ? leave(e.to.index) : e.to.index;
            arcs[a].v = e.from.is_cluster ? enter(e.from.index) : e.from.index;
        }
    }
    // Turning an edge between clusters changes the vertices it joins, which
    // can close a cycle the cut did not see. Such an edge asks for nothing.
    std::vector<char> idle(arcs.size(), 0);
    std::vector<int> order = topological(arcs, idle, vertices);
    for (std::size_t a = arcs.size(); order.size() < static_cast<std::size_t>(vertices) && a-- > 0;) {
        if (arcs[a].edge < 0 || !flipped_[arcs[a].edge]) continue;
        idle[a] = 1;
        order = topological(arcs, idle, vertices);
    }
    std::vector<Arc> active;
    for (std::size_t a = 0; a < arcs.size(); ++a)
        if (!idle[a]) active.push_back(arcs[a]);

    std::vector<int> rank(static_cast<std::size_t>(vertices), 0);
    {
        std::vector<std::vector<std::pair<int, int>>> out(static_cast<std::size_t>(vertices));
        for (const Arc& arc : active) out[arc.u].push_back({arc.v, arc.len});
        for (const int u : order)
            for (const auto& [w, len] : out[u]) rank[w] = std::max(rank[w], rank[u] + len);
    }
    tighten(active, order, rank);

    // A node of a cluster without any line stands with the first of the others.
    first_.assign(static_cast<std::size_t>(cn_), -1);
    last_.assign(static_cast<std::size_t>(cn_), -1);
    const auto span = [&](bool all) {
        std::fill(first_.begin(), first_.end(), std::numeric_limits<int>::max());
        std::fill(last_.begin(), last_.end(), std::numeric_limits<int>::min());
        for (int c = 0; c < cn_; ++c)
            for (const int i : members_[c]) {
                if (!all && alone[i]) continue;
                first_[c] = std::min(first_[c], rank[i]);
                last_[c] = std::max(last_[c], rank[i]);
            }
    };
    span(false);
    for (int i = 0; i < n_; ++i) {
        if (!alone[i]) continue;
        const int c = g_.nodes[i].cluster;
        if (c < 0) continue;
        rank[i] = first_[c] <= last_[c] ? first_[c] : rank[enter(c)];
    }
    const int top = *std::min_element(rank.begin(), rank.begin() + n_);
    for (int& r : rank) r -= top;
    span(true);
    rank_.assign(rank.begin(), rank.begin() + n_);
    ranks_ = *std::max_element(rank_.begin(), rank_.end()) + 1;
}

// -- 2. layers ------------------------------------------------------------------

int Component::add_item(Item item, std::size_t line) {
    account_.add_bend(line);
    items_.push_back(item);
    up_.emplace_back();
    down_.emplace_back();
    return static_cast<int>(items_.size()) - 1;
}

void Component::link(int upper, int lower) {
    down_[upper].push_back(lower);
    up_[lower].push_back(upper);
}

void Component::build_layers() {
    struct Way {
        DagEnd tail, head;
        int a = 0, b = 0;     ///< ranks it joins, a < b
        int mid = -1;         ///< sub-layer of its label
        bool start = false;   ///< a label beside its first stretch…
        bool end = false;     ///< …and its last
    };
    std::vector<Way> ways(static_cast<std::size_t>(m_));
    std::map<std::array<int, 4>, int> group_of;
    std::vector<char> used(static_cast<std::size_t>(ranks_ * kSubs), 0);
    for (int r = 0; r < ranks_; ++r) used[r * kSubs] = 1;
    for (int k = 0; k < m_; ++k) {
        const Edge& e = g_.edges[k];
        if (is_loop(e)) continue;
        Way& w = ways[k];
        w.tail = flipped_[k] ? e.to : e.from;
        w.head = flipped_[k] ? e.from : e.to;
        w.a = w.tail.is_cluster ? last_[w.tail.index] : rank_[w.tail.index];
        w.b = w.head.is_cluster ? first_[w.head.index] : rank_[w.head.index];
        if (w.a >= w.b) {
            // A cluster and something that stands after one part of it and
            // before another: they share their ranks, and the line runs across.
            sideways_.push_back(k);
            continue;
        }
        w.start = !(flipped_[k] ? e.to_label : e.from_label).empty();
        w.end = !(flipped_[k] ? e.from_label : e.to_label).empty();
        if (w.start) used[w.a * kSubs + kStartLabels] = 1;
        if (w.end) used[(w.b - 1) * kSubs + kEndLabels] = 1;
        if (!e.label.empty()) {
            // The middle of the line. Where that is a rank, the label stands
            // among its nodes if it would push two ranks apart, and else in
            // the gap before it, which is there anyway.
            const int sum = w.a + w.b;
            const bool fits = e.label.d + 2.0 * s_.label <= s_.rank;
            if (sum % 2 != 0) w.mid = (sum - 1) / 2 * kSubs + kMidLabels;
            else w.mid = fits ? (sum / 2 - 1) * kSubs + kMidLabels : sum / 2 * kSubs;
            used[w.mid] = 1;
        }
        // A line that ends at a frame gets a bend of its own before it, which
        // is where on the frame it lands.
        if (w.tail.is_cluster) used[w.a * kSubs + kMidLabels] = 1;
        if (w.head.is_cluster) used[(w.b - 1) * kSubs + kMidLabels] = 1;
        std::array<int, 4> key{w.tail.is_cluster, w.tail.index, w.head.is_cluster, w.head.index};
        const auto [it, fresh] = group_of.emplace(key, static_cast<int>(group_.size()));
        if (fresh) group_.emplace_back();
        group_[it->second].push_back(k);
    }
    // Lines between the same two nodes would lie on top of each other if they
    // had nothing to go round.
    for (const std::vector<int>& group : group_)
        if (group.size() > 1)
            for (const int k : group)
                if (ways[k].b - ways[k].a == 1) used[ways[k].a * kSubs + kMidLabels] = 1;

    layer_of_.assign(used.size(), -1);
    for (std::size_t s = 0; s < used.size(); ++s)
        if (used[s]) {
            layer_of_[s] = static_cast<int>(sub_of_.size());
            sub_of_.push_back(static_cast<int>(s));
        }

    items_.reserve(static_cast<std::size_t>(n_ + m_));
    for (int i = 0; i < n_; ++i) {
        const Extent size = g_.nodes[i].size;
        const LoopSet& loops = node_loops_[i];
        Item item;
        item.layer = layer_of_[rank_[i] * kSubs];
        item.cluster = g_.nodes[i].cluster;
        item.lo = size.b / 2.0;
        item.hi = size.b / 2.0 + loops.extent;
        item.depth = std::max(size.d, loops.depth);
        item.sep = s_.node / 2.0;
        items_.push_back(item);
    }
    aside_.assign(static_cast<std::size_t>(cn_), 0.0);
    for (const int k : sideways_) {
        const Edge& e = g_.edges[k];
        const double leads = lead(e.from_mark) + lead(e.to_mark);
        const double room = leads + e.label.b;
        for (const DagEnd& end : {e.from, e.to}) {
            if (end.is_cluster) {
                aside_[end.index] = std::max(aside_[end.index], room);
            } else {
                Item& item = items_[end.index];
                item.lo = std::max(item.lo, g_.nodes[end.index].size.b / 2.0 + room);
                item.hi = std::max(item.hi, g_.nodes[end.index].size.b / 2.0 + room);
                item.depth = std::max(item.depth, e.label.d);
            }
        }
    }
    up_.resize(items_.size());
    down_.resize(items_.size());

    chain_.resize(static_cast<std::size_t>(m_));
    label_item_.assign(static_cast<std::size_t>(m_), -1);
    start_item_.assign(static_cast<std::size_t>(m_), -1);
    end_item_.assign(static_cast<std::size_t>(m_), -1);
    for (int k = 0; k < m_; ++k) {
        const Way& w = ways[k];
        const Edge& e = g_.edges[k];
        if (is_loop(e) || w.a >= w.b) continue;
        const Extent start_label = flipped_[k] ? e.to_label : e.from_label;
        const Extent end_label = flipped_[k] ? e.from_label : e.to_label;
        // A bend belongs to the innermost cluster around BOTH ends, so a long
        // line inside a cluster stays in its frame and one that leaves it does
        // not drag the frame along.
        const int through = common(innermost(w.tail), innermost(w.head));
        // The label of an end is where that end is: in its frame, if the frame
        // goes on behind the node.
        const auto home = [&](DagEnd end, int rank) {
            for (int c = innermost(end); c >= 0 && c != through; c = g_.clusters[c].parent)
                if (first_[c] <= rank && rank < last_[c]) return c;
            return through;
        };
        std::vector<int>& chain = chain_[k];
        if (!w.tail.is_cluster) chain.push_back(w.tail.index);
        for (int s = w.a * kSubs + 1; s < w.b * kSubs; ++s) {
            if (layer_of_[s] < 0) continue;
            Item item;
            item.kind = Item::Kind::Bend;
            item.layer = layer_of_[s];
            item.cluster = through;
            item.sep = s_.edge / 2.0;
            const auto beside = [&](Extent label) {
                item.kind = Item::Kind::EndLabel;
                item.hi = kEndLabelGap + label.b;
                item.depth = label.d;
            };
            if (s == w.mid) {
                item.kind = Item::Kind::Label;
                item.lo = item.hi = e.label.b / 2.0;
                item.depth = e.label.d;
                label_item_[k] = static_cast<int>(items_.size());
            } else if (w.start && s == w.a * kSubs + kStartLabels) {
                beside(start_label);
                item.cluster = home(w.tail, w.a);
                start_item_[k] = static_cast<int>(items_.size());
            } else if (w.end && s == (w.b - 1) * kSubs + kEndLabels) {
                beside(end_label);
                item.cluster = home(w.head, w.b - 1);
                end_item_[k] = static_cast<int>(items_.size());
            }
            const int id = add_item(item, e.line);
            if (!chain.empty()) link(chain.back(), id);
            chain.push_back(id);
        }
        if (w.tail.is_cluster) landings_.push_back({chain.front(), w.tail.index, false});
        if (w.head.is_cluster) landings_.push_back({chain.back(), w.head.index, true});
        if (!w.head.is_cluster) {
            link(chain.back(), w.head.index);
            chain.push_back(w.head.index);
        }
    }

    layers_.resize(sub_of_.size());
    for (std::size_t i = 0; i < items_.size(); ++i)
        layers_[items_[i].layer].push_back(static_cast<int>(i));

    // A frame covers every layer between its first and its last. Where a
    // cluster has nothing of its own in one of them, something has to hold its
    // place there, or a neighbour could settle inside the frame.
    pull_up_.resize(items_.size());
    pull_down_.resize(items_.size());
    for (int c = cn_ - 1; c >= 0; --c) {
        const int from = layer_of_[first_[c] * kSubs], to = layer_of_[last_[c] * kSubs];
        std::vector<int> previous;
        bool previous_filled = false;
        for (int l = from; l <= to; ++l) {
            std::vector<int> own;
            for (const int i : layers_[l])
                if (covers(c, items_[i].cluster)) own.push_back(i);
            const bool filled = own.empty();
            if (filled) {
                Item item;
                item.kind = Item::Kind::Filler;
                item.layer = l;
                item.cluster = c;
                item.sep = s_.edge / 2.0;
                own.push_back(add_item(item, 0));
                layers_[l].push_back(own.back());
                pull_up_.emplace_back();
                pull_down_.emplace_back();
            }
            if (filled || previous_filled)
                for (const int u : previous)
                    for (const int v : own) {
                        pull_down_[u].push_back(v);
                        pull_up_[v].push_back(u);
                    }
            previous = std::move(own);
            previous_filled = filled;
        }
    }
    for (const Landing& landing : landings_) {
        const int c = landing.cluster;
        const int l = layer_of_[(landing.below ? first_[c] : last_[c]) * kSubs];
        for (const int i : layers_[l]) {
            if (!covers(c, items_[i].cluster)) continue;
            (landing.below ? pull_down_ : pull_up_)[landing.item].push_back(i);
            (landing.below ? pull_up_ : pull_down_)[i].push_back(landing.item);
        }
    }
}

// -- 3. order -------------------------------------------------------------------

void Component::reindex() {
    for (const std::vector<int>& layer : layers_)
        for (std::size_t i = 0; i < layer.size(); ++i) pos_[layer[i]] = static_cast<int>(i);
}

/// Every layer in the order a walk along the lines meets its items: a start
/// without crossings wherever the graph is a tree.
std::vector<std::vector<int>> Component::first_visit_order() const {
    std::vector<std::vector<int>> layers(layers_.size());
    std::vector<char> seen(items_.size(), 0);
    std::vector<std::pair<int, std::size_t>> stack;
    for (const std::vector<int>& layer : layers_)
        for (const int start : layer) {
            if (seen[start]) continue;
            seen[start] = 1;
            layers[items_[start].layer].push_back(start);
            stack.push_back({start, 0});
            while (!stack.empty()) {
                const int u = stack.back().first;
                const std::size_t i = stack.back().second++;
                const std::size_t lines = down_[u].size();
                if (i >= lines + pull_down_[u].size()) {
                    stack.pop_back();
                    continue;
                }
                const int v = i < lines ? down_[u][i] : pull_down_[u][i - lines];
                if (seen[v]) continue;
                seen[v] = 1;
                layers[items_[v].layer].push_back(v);
                stack.push_back({v, 0});
            }
        }
    return layers;
}

long long Component::crossings() {
    // Where a line ends at a frame, the middle of the cluster stands for it.
    std::vector<std::vector<std::pair<int, int>>> between(layers_.size());
    for (std::size_t i = 0; i < items_.size(); ++i)
        for (const int v : down_[i])
            between[items_[i].layer].push_back({pos_[i], pos_[v]});
    for (const Landing& landing : landings_) {
        const std::vector<int>& there =
            (landing.below ? pull_down_ : pull_up_)[landing.item];
        int lo = std::numeric_limits<int>::max(), hi = 0;
        for (const int i : there) {
            lo = std::min(lo, pos_[i]);
            hi = std::max(hi, pos_[i]);
        }
        const int middle = lo + (hi - lo) / 2;
        const int l = items_[landing.item].layer;
        if (landing.below) between[l].push_back({pos_[landing.item], middle});
        else between[l - 1].push_back({middle, pos_[landing.item]});
    }
    long long total = 0;
    std::vector<int> seq, buffer;
    for (std::vector<std::pair<int, int>>& pairs : between) {
        if (pairs.size() < 2) continue;
        std::sort(pairs.begin(), pairs.end());
        seq.clear();
        for (const auto& pair : pairs) seq.push_back(pair.second);
        total += inversions(seq, buffer);
    }
    return total;
}

/// Order one layer by the mean place of what each item is joined to in the
/// layer before (or after) it. What is joined to nothing there keeps its slot.
void Component::sort_layer(int l, bool use_up, bool late_ties) {
    std::vector<int>& layer = layers_[l];
    std::vector<std::pair<double, int>> keyed;
    std::vector<std::size_t> slots;
    for (std::size_t i = 0; i < layer.size(); ++i) {
        const int v = layer[i];
        const std::vector<int>& lines = use_up ? up_[v] : down_[v];
        const std::vector<int>& pulls = use_up ? pull_up_[v] : pull_down_[v];
        if (lines.empty() && pulls.empty()) continue;
        double sum = 0.0;
        for (const int w : lines) sum += pos_[w];
        for (const int w : pulls) sum += pos_[w];
        keyed.push_back({sum / static_cast<double>(lines.size() + pulls.size()), v});
        slots.push_back(i);
    }
    if (late_ties) std::reverse(keyed.begin(), keyed.end());
    std::stable_sort(keyed.begin(), keyed.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    for (std::size_t i = 0; i < slots.size(); ++i) layer[slots[i]] = keyed[i].second;
    for (std::size_t i = 0; i < layer.size(); ++i) pos_[layer[i]] = static_cast<int>(i);
}

/// Swap neighbours wherever that alone removes crossings; the means above
/// cannot see such pairs.
void Component::transpose() {
    std::vector<std::vector<int>> above(items_.size()), below(items_.size());
    const auto places = [&](const std::vector<int>& lines, std::vector<int>& out) {
        out.clear();
        for (const int w : lines) out.push_back(pos_[w]);
        std::sort(out.begin(), out.end());
    };
    for (int round = 0; round < 4; ++round) {
        bool changed = false;
        for (std::vector<int>& layer : layers_) {
            for (const int v : layer) {
                places(up_[v], above[v]);
                places(down_[v], below[v]);
            }
            for (std::size_t i = 0; i + 1 < layer.size(); ++i) {
                const int a = layer[i], b = layer[i + 1];
                if (items_[a].cluster != items_[b].cluster) continue;
                const long long now = pair_crossings(above[a], above[b]) +
                                      pair_crossings(below[a], below[b]);
                if (now == 0) continue;
                const long long then = pair_crossings(above[b], above[a]) +
                                       pair_crossings(below[b], below[a]);
                if (then >= now) continue;
                std::swap(layer[i], layer[i + 1]);
                std::swap(pos_[a], pos_[b]);
                changed = true;
            }
        }
        if (!changed) break;
    }
}

/// Append `items`, all of one layer, to `out` so that every cluster's items
/// form one run at every nesting level, disturbing the order found so far as
/// little as that allows (Forster's constrained crossing reduction). An item's
/// place in `items` is its key: an integer, hence exact. With `keys`, clusters
/// side by side stand in the order of their keys, which is the same in every
/// layer.
void Component::arrange(const std::vector<int>& items, int cluster, const std::vector<double>* keys,
                        std::vector<int>& out) {
    if (items.size() == 1) out.push_back(items.front());
    if (items.size() < 2) return;
    // Nothing is to be sorted before they part.
    cluster = around(items);
    struct Group {
        int cluster = -1;  ///< -1 marks a bare item that sits directly here
        // 64-bit on every platform: the comparison below multiplies these,
        // and a 32-bit `long` (Windows) would wrap on a large layer and pick
        // a different order there than on unix.
        long long key_sum = 0;
        long long key_count = 0;
        std::vector<int> items{};
    };
    std::vector<Group> groups;
    int runs = 0;  // groups that are a cluster
    for (std::size_t i = 0; i < items.size(); ++i) {
        const int child = child_of(cluster, items_[items[i]].cluster);
        int g = child < 0 ? -1 : group_of_[child];
        if (g < 0) {
            g = static_cast<int>(groups.size());
            groups.push_back({child, 0, 0, {}});
            if (child >= 0) {
                group_of_[child] = g;
                ++runs;
            }
        }
        groups[g].key_sum += static_cast<long long>(i);
        ++groups[g].key_count;
        groups[g].items.push_back(items[i]);
    }
    for (const Group& group : groups)
        if (group.cluster >= 0) group_of_[group.cluster] = -1;
    std::vector<int> order(groups.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        // Mean place, compared without division so the ordering carries no
        // rounding of its own.
        return groups[a].key_sum * groups[b].key_count < groups[b].key_sum * groups[a].key_count;
    });
    if (keys != nullptr && runs > 1) {
        std::vector<std::size_t> slots;
        std::vector<int> clusters;
        for (std::size_t i = 0; i < order.size(); ++i)
            if (groups[order[i]].cluster >= 0) {
                slots.push_back(i);
                clusters.push_back(order[i]);
            }
        std::stable_sort(clusters.begin(), clusters.end(), [&](int a, int b) {
            const int ca = groups[a].cluster, cb = groups[b].cluster;
            const double ka = (*keys)[ca], kb = (*keys)[cb];
            return ka != kb ? ka < kb : ca < cb;
        });
        for (std::size_t i = 0; i < slots.size(); ++i) order[slots[i]] = clusters[i];
    }
    for (const int g : order) {
        const Group& group = groups[g];
        if (group.cluster < 0) out.push_back(group.items.front());
        else arrange(group.items, group.cluster, keys, out);
    }
}

/// Make the order one that frames can be drawn around: every cluster in one
/// run, and two clusters side by side on the same sides of each other in all
/// layers they share.
void Component::group_clusters() {
    if (cn_ == 0) return;
    const auto arrange_all = [&](const std::vector<double>* keys) {
        for (std::vector<int>& layer : layers_) {
            std::vector<int> arranged;
            arranged.reserve(layer.size());
            arrange(layer, -1, keys, arranged);
            layer = std::move(arranged);
        }
        reindex();
    };
    arrange_all(nullptr);
    if (std::all_of(rivals_.begin(), rivals_.end(), [](const std::vector<int>& r) { return r.empty(); })) return;
    std::vector<double> key(static_cast<std::size_t>(cn_), 0.0);
    std::vector<int> count(static_cast<std::size_t>(cn_), 0);
    for (const std::vector<int>& layer : layers_)
        for (std::size_t i = 0; i < layer.size(); ++i) {
            const int around = items_[layer[i]].cluster;
            if (around < 0) continue;
            const double place = (static_cast<double>(i) + 0.5) / static_cast<double>(layer.size());
            for (const int c : rivals_[around]) {
                key[c] += place;
                ++count[c];
            }
        }
    for (int c = 0; c < cn_; ++c)
        if (count[c] > 0) key[c] /= count[c];
    arrange_all(&key);
}

void Component::order_layers() {
    pos_.assign(items_.size(), 0);
    const std::vector<std::vector<int>> starts[2] = {layers_, first_visit_order()};
    const int last = static_cast<int>(layers_.size()) - 1;
    const bool small = items_.size() <= kMaxTransposed;
    std::size_t steps = 1;  // of one round
    for (const Item& item : items_) steps += 1 + depth(item.cluster);
    const int rounds = static_cast<int>(std::clamp<std::size_t>(kMaxSorted / steps, 2, small ? 24 : 10));
    std::vector<std::vector<int>> best;
    long long best_count = std::numeric_limits<long long>::max();
    for (const std::vector<std::vector<int>>& start : starts) {
        layers_ = start;
        reindex();
        group_clusters();
        long long count = crossings();
        if (count < best_count) {
            best_count = count;
            best = layers_;
        }
        int idle = 0;
        for (int round = 0; round < rounds && best_count > 0 && idle < 6; ++round) {
            const bool late_ties = round % 4 >= 2;
            if (round % 2 == 0)
                for (int l = 1; l <= last; ++l) sort_layer(l, true, late_ties);
            else
                for (int l = last - 1; l >= 0; --l) sort_layer(l, false, late_ties);
            group_clusters();
            if (small) transpose();
            count = crossings();
            ++idle;
            if (count < best_count) {
                best_count = count;
                best = layers_;
                idle = 0;
            }
        }
    }
    layers_ = best;
    reindex();
}

/// Where labels of ends stand, lines cross behind them and not between them and
/// the nodes: the lines are in the order of their nodes there.
void Component::order_end_labels() {
    for (std::size_t l = 0; l < layers_.size(); ++l) {
        const int sub = sub_of_[l] % kSubs;
        if (sub != kStartLabels && sub != kEndLabels) continue;
        const std::vector<std::vector<int>>& nodes = sub == kStartLabels ? up_ : down_;
        std::vector<int>& layer = layers_[l];
        for (std::size_t i = 1; i < layer.size(); ++i)
            for (std::size_t j = i; j > 0; --j) {
                const int a = layer[j - 1], b = layer[j];
                if (items_[a].cluster != items_[b].cluster) break;
                if (nodes[a].empty() || nodes[b].empty() || pos_[nodes[a].front()] <= pos_[nodes[b].front()]) break;
                std::swap(layer[j - 1], layer[j]);
            }
    }
    reindex();
}

// -- 4. coordinates across the flow ----------------------------------------------
//
// Brandes and Köpf's method: items are aligned with the middle one of their
// neighbours into vertical blocks, four times, once from each side, and each
// time packed as tightly as the gaps allow; an item's place is the mean of the
// two middle ones of its four. Two things are different here. The sides of a
// cluster's frame are blocks too, straight through all its layers, so a frame
// is part of the packing and nothing can end up in it. And what is packed are
// the constraints themselves, not neighbours in a layer, so items may cover
// different amounts before and after their line.

/// Lines that cross the straight middle part of a long one give way to it.
void Component::mark_conflicts() {
    conflict_.resize(items_.size());
    for (std::size_t v = 0; v < items_.size(); ++v) conflict_[v].assign(up_[v].size(), 0);
    const auto bend = [&](int i) { return items_[i].kind != Item::Kind::Node; };
    for (std::size_t l = 1; l < layers_.size(); ++l) {
        const std::vector<int>& layer = layers_[l];
        const int width = static_cast<int>(layers_[l - 1].size());
        int from = 0;
        std::size_t scanned = 0;
        for (std::size_t i = 0; i < layer.size(); ++i) {
            const int v = layer[i];
            int inner = -1;
            if (bend(v))
                for (const int u : up_[v])
                    if (bend(u)) inner = pos_[u];
            if (inner < 0 && i + 1 < layer.size()) continue;
            const int to = inner < 0 ? width : inner;
            for (; scanned <= i; ++scanned) {
                const int w = layer[scanned];
                for (std::size_t j = 0; j < up_[w].size(); ++j) {
                    const int u = up_[w][j];
                    if ((pos_[u] < from || pos_[u] > to) && !(bend(u) && bend(w)))
                        conflict_[w][j] = 1;
                }
            }
            from = to;
        }
    }
}

/// May two items of neighbouring layers stand in one straight block? Not if
/// that would cross the side of a frame that runs through both layers.
bool Component::may_align(int upper, int lower) const {
    if (cn_ == 0) return true;
    const Item& u = items_[upper];
    const Item& v = items_[lower];
    for (int c = u.cluster; c >= 0 && !covers(c, v.cluster); c = g_.clusters[c].parent)
        if (layer_of_[last_[c] * kSubs] >= v.layer) return false;
    for (int c = v.cluster; c >= 0 && !covers(c, u.cluster); c = g_.clusters[c].parent)
        if (layer_of_[first_[c] * kSubs] <= u.layer) return false;
    return true;
}

/// The blocks of one of the four alignments, as the item each item follows.
std::vector<int> Component::align(bool from_top, bool from_left) const {
    std::vector<int> root(items_.size()), next(items_.size());
    std::iota(root.begin(), root.end(), 0);
    std::iota(next.begin(), next.end(), 0);
    const auto place = [&](int i) {
        return from_left ? pos_[i] : -pos_[i];
    };
    std::vector<int> joined;
    const int count = static_cast<int>(layers_.size());
    for (int step = 1; step < count; ++step) {
        const int l = from_top ? step : count - 1 - step;
        const std::vector<int>& layer = layers_[l];
        int reached = std::numeric_limits<int>::min();
        for (std::size_t j = 0; j < layer.size(); ++j) {
            const int v = from_left ? layer[j] : layer[layer.size() - 1 - j];
            joined = from_top ? up_[v] : down_[v];
            const std::size_t lines = joined.size();
            if (lines == 0 && items_[v].kind != Item::Kind::Node) {
                const std::vector<int>& pulls = from_top ? pull_up_[v] : pull_down_[v];
                joined = pulls;
            }
            if (joined.empty()) continue;
            std::sort(joined.begin(), joined.end(),
                      [&](int a, int b) { return place(a) < place(b); });
            const std::size_t lo = (joined.size() - 1) / 2, hi = joined.size() / 2;
            for (std::size_t i = lo; i <= hi; ++i) {
                const int w = joined[i];
                if (next[v] != v || place(w) <= reached) continue;
                if (lines > 0) {
                    const int upper = from_top ? w : v, lower = from_top ? v : w;
                    const std::vector<int>& ups = up_[lower];
                    const std::size_t at = static_cast<std::size_t>(
                        std::find(ups.begin(), ups.end(), upper) - ups.begin());
                    if (conflict_[lower][at]) continue;
                }
                if (!may_align(from_top ? w : v, from_top ? v : w)) continue;
                next[w] = v;
                root[v] = root[w];
                next[v] = root[v];
                reached = place(w);
            }
        }
    }
    return root;
}

/// Everything that keeps two things apart across the flow: neighbours in a
/// layer, a frame and what it holds, a frame and what stands beside it.
void Component::read_gaps() {
    const int count = static_cast<int>(items_.size());
    const auto lo_side = [&](int c) { return count + 2 * c; };
    const auto hi_side = [&](int c) { return count + 2 * c + 1; };
    const double frame_sep = s_.node / 2.0;
    static const std::vector<int> none;
    for (const std::vector<int>& layer : layers_) {
        const std::vector<int>* before = &none;
        int previous = -1;
        for (std::size_t i = 0; i <= layer.size(); ++i) {
            const int v = i < layer.size() ? layer[i] : -1;
            const int c = v >= 0 ? items_[v].cluster : -1;
            const std::vector<int>& after = c >= 0 ? path_[c] : none;
            std::size_t shared = 0;
            while (shared < before->size() && shared < after.size() &&
                   (*before)[shared] == after[shared])
                ++shared;
            // Close the frames that end here, from the innermost out…
            int a = previous;
            double a_hi = previous >= 0 ? items_[previous].hi : 0.0;
            double a_sep = previous >= 0 ? items_[previous].sep : 0.0;
            for (std::size_t j = before->size(); j-- > shared;) {
                const int f = (*before)[j];
                gaps_.push_back({a, hi_side(f), a_hi + inset_[f].b_hi});
                a = hi_side(f);
                a_hi = std::max(cluster_loops_[f].extent, aside_[f]);
                a_sep = frame_sep;
            }
            // …open the ones that begin here, from the innermost out…
            int b = v;
            double b_lo = v >= 0 ? items_[v].lo : 0.0;
            double b_sep = v >= 0 ? items_[v].sep : 0.0;
            for (std::size_t j = after.size(); j-- > shared;) {
                const int f = after[j];
                gaps_.push_back({lo_side(f), b, inset_[f].b_lo + b_lo});
                b = lo_side(f);
                b_lo = aside_[f];
                b_sep = frame_sep;
            }
            // …and keep what is now outermost on both sides apart.
            if (a >= 0 && b >= 0) gaps_.push_back({a, b, a_hi + a_sep + b_sep + b_lo});
            previous = v;
            before = &after;
        }
    }
    for (int c = 0; c < cn_; ++c) gaps_.push_back({lo_side(c), hi_side(c), g_.clusters[c].min_size.b});
}

/// Pack the blocks as tightly as the gaps allow, from the left or, mirrored,
/// from the right. False when the blocks contradict the gaps.
bool Component::compact(const std::vector<int>& root, bool mirrored, std::vector<double>& x) const {
    const std::size_t count = items_.size() + 2 * static_cast<std::size_t>(cn_);
    const auto block = [&](int v) {
        return v < static_cast<int>(items_.size()) ? root[v] : v;
    };
    std::vector<int> first(count + 1, 0), pending(count, 0);
    for (const Gap& gap : gaps_) {
        const int a = block(mirrored ? gap.b : gap.a), b = block(mirrored ? gap.a : gap.b);
        if (a == b) return false;
        ++first[a + 1];
        ++pending[b];
    }
    for (std::size_t i = 0; i < count; ++i) first[i + 1] += first[i];
    std::vector<int> at(first.begin(), first.end() - 1);
    std::vector<std::pair<int, double>> out(gaps_.size());
    for (const Gap& gap : gaps_) {
        const int a = block(mirrored ? gap.b : gap.a), b = block(mirrored ? gap.a : gap.b);
        out[at[a]++] = {b, gap.sep};
    }
    std::vector<int> order;
    order.reserve(count);
    for (std::size_t v = 0; v < count; ++v)
        if (pending[v] == 0) order.push_back(static_cast<int>(v));
    std::vector<double> place(count, 0.0);
    for (std::size_t head = 0; head < order.size(); ++head) {
        const int u = order[head];
        for (int i = first[u]; i < first[u + 1]; ++i) {
            const auto& [w, sep] = out[i];
            place[w] = std::max(place[w], place[u] + sep);
            if (--pending[w] == 0) order.push_back(w);
        }
    }
    if (order.size() != count) return false;
    // Close the gaps that packing to one side left on the other. The far side
    // of a frame stays with what the frame holds.
    for (std::size_t i = order.size(); i-- > 0;) {
        const int u = order[i];
        const int side = u - static_cast<int>(items_.size());
        if (side >= 0 && (side % 2 == 1) != mirrored) continue;
        double limit = kInf;
        for (int j = first[u]; j < first[u + 1]; ++j)
            limit = std::min(limit, place[out[j].first] - out[j].second);
        if (limit < kInf) place[u] = std::max(place[u], limit);
    }
    x.resize(count);
    for (std::size_t v = 0; v < count; ++v) {
        const double p = place[block(static_cast<int>(v))];
        x[v] = mirrored ? -p : p;
    }
    return true;
}

void Component::assign_breadth() {
    read_gaps();
    mark_conflicts();
    const std::size_t count = items_.size() + 2 * static_cast<std::size_t>(cn_);
    std::array<std::vector<double>, 4> x;
    std::array<double, 4> lo{}, hi{};
    std::size_t narrowest = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const bool from_top = i < 2, from_left = i % 2 == 0;
        if (!compact(align(from_top, from_left), !from_left, x[i])) {
            std::vector<int> loose(items_.size());
            std::iota(loose.begin(), loose.end(), 0);
            compact(loose, !from_left, x[i]);
        }
        lo[i] = kInf;
        hi[i] = -kInf;
        for (std::size_t v = 0; v < count; ++v) {
            const bool item = v < items_.size();
            lo[i] = std::min(lo[i], x[i][v] - (item ? items_[v].lo : 0.0));
            hi[i] = std::max(hi[i], x[i][v] + (item ? items_[v].hi : 0.0));
        }
        if (hi[i] - lo[i] < hi[narrowest] - lo[narrowest]) narrowest = i;
    }
    for (std::size_t i = 0; i < 4; ++i) {
        const double shift = i % 2 == 0 ? lo[narrowest] - lo[i] : hi[narrowest] - hi[i];
        for (double& value : x[i]) value += shift;
    }
    // The mean of the two middle ones keeps every gap that all four keep.
    x_.resize(count);
    for (std::size_t v = 0; v < count; ++v) {
        std::array<double, 4> all{x[0][v], x[1][v], x[2][v], x[3][v]};
        std::sort(all.begin(), all.end());
        x_[v] = (all[1] + all[2]) / 2.0;
    }

    settle_end_labels();

    // A frame's sides now stand somewhere between what it holds and what is
    // beside it. Draw them in to what it holds.
    frame_lo_.assign(static_cast<std::size_t>(cn_), kInf);
    frame_hi_.assign(static_cast<std::size_t>(cn_), -kInf);
    for (std::size_t v = 0; v < items_.size(); ++v) {
        const int c = items_[v].cluster;
        if (c < 0) continue;
        frame_lo_[c] = std::min(frame_lo_[c], x_[v] - items_[v].lo);
        frame_hi_[c] = std::max(frame_hi_[c], x_[v] + items_[v].hi);
    }
    for (int c = cn_ - 1; c >= 0; --c) {
        double& a = frame_lo_[c];
        double& b = frame_hi_[c];
        a -= inset_[c].b_lo;
        b += inset_[c].b_hi;
        const double limit_lo = x_[items_.size() + 2 * static_cast<std::size_t>(c)];
        const double limit_hi = x_[items_.size() + 2 * static_cast<std::size_t>(c) + 1];
        if (const double need = g_.clusters[c].min_size.b - (b - a); need > 0.0) {
            a = std::max(limit_lo, a - need / 2.0);
            b = a + g_.clusters[c].min_size.b;
            if (b > limit_hi) {
                b = limit_hi;
                a = b - g_.clusters[c].min_size.b;
            }
        }
        if (const int p = g_.clusters[c].parent; p >= 0) {
            frame_lo_[p] = std::min(frame_lo_[p], a - aside_[c]);
            frame_hi_[p] = std::max(frame_hi_[p], b + std::max(aside_[c], cluster_loops_[c].extent));
        }
    }
}

// -- 5. coordinates along the flow ------------------------------------------------

/// How far from its middle a line may meet a node.
double Component::port_range(int node) const {
    const double side = g_.nodes[node].size.b;
    return std::max(side / 2.0 - kNodeCorner, side * 0.3);
}

/// The label of an end stood where its line comes from, which may be far from
/// the node it speaks of. Bring it there, as near as what stands beside it
/// allows, and with it the other lines of that rank's nodes: they all go their
/// way behind the labels.
void Component::settle_end_labels() {
    std::map<std::pair<int, bool>, std::vector<int>> sides;
    for (const std::vector<int>& chain : chain_) {
        if (chain.size() < 2) continue;
        if (chain.front() < n_ && beside_labels(chain[1], kStartLabels))
            sides[{chain.front(), true}].push_back(chain[1]);
        if (const int v = chain[chain.size() - 2]; chain.back() < n_ && beside_labels(v, kEndLabels))
            sides[{chain.back(), false}].push_back(v);
    }
    if (sides.empty()) return;

    std::vector<double> goal(x_);
    for (auto& [side, labels] : sides) {
        std::sort(labels.begin(), labels.end(), [&](int a, int b) { return pos_[a] < pos_[b]; });
        const auto step = [&](std::size_t i) {
            const Item& a = items_[labels[i]];
            const Item& b = items_[labels[i + 1]];
            return a.hi + a.sep + b.sep + b.lo;
        };
        double all = 0.0;
        for (std::size_t i = 0; i + 1 < labels.size(); ++i) all += step(i);
        const double half = std::max(port_range(side.first), all / 2.0);
        double least = x_[side.first] - half, most = x_[side.first] + half;
        for (std::size_t i = 0; i < labels.size(); ++i) {
            if (i > 0) least = goal[labels[i - 1]] + step(i - 1);
            goal[labels[i]] = std::max(std::min(x_[labels[i]], most), least);
        }
        for (std::size_t i = labels.size(); i-- > 0;) {
            goal[labels[i]] = std::min(goal[labels[i]], most);
            if (i > 0) most = goal[labels[i]] - step(i - 1);
        }
    }

    // What stands next to each: at most one thing on either side.
    std::vector<const Gap*> before(items_.size(), nullptr), after(items_.size(), nullptr);
    for (const Gap& gap : gaps_) {
        if (gap.b < static_cast<int>(items_.size())) before[gap.b] = &gap;
        if (gap.a < static_cast<int>(items_.size())) after[gap.a] = &gap;
    }
    for (const std::vector<int>& layer : layers_) {
        for (const int v : layer)
            if (goal[v] < x_[v]) x_[v] = std::max(goal[v], before[v] ? x_[before[v]->a] + before[v]->sep : -kInf);
        for (std::size_t i = layer.size(); i-- > 0;) {
            const int v = layer[i];
            if (goal[v] > x_[v]) x_[v] = std::min(goal[v], after[v] ? x_[after[v]->b] - after[v]->sep : kInf);
        }
    }
}

/// Where on a node its lines begin and end: next to each other, in the order of
/// where they go, so that their arrowheads do not cover each other.
void Component::assign_ports() {
    tail_port_.assign(static_cast<std::size_t>(m_), 0.0);
    head_port_.assign(static_cast<std::size_t>(m_), 0.0);
    struct End {
        double toward;
        int edge;
        bool at_tail;
        bool labelled;
        bool marked;
    };
    std::map<std::pair<int, bool>, std::vector<End>> sides;
    for (int k = 0; k < m_; ++k) {
        const std::vector<int>& chain = chain_[k];
        if (chain.size() < 2) continue;
        if (chain.front() < n_)
            sides[{chain.front(), true}].push_back(
                {x_[chain[1]], k, true, beside_labels(chain[1], kStartLabels), mark(k, true) > 0.0});
        if (const int v = chain[chain.size() - 2]; chain.back() < n_)
            sides[{chain.back(), false}].push_back(
                {x_[v], k, false, beside_labels(v, kEndLabels), mark(k, false) > 0.0});
    }
    for (auto& [side, ends] : sides) {
        const auto [node, below] = side;
        const auto port_of = [&](const End& end) -> double& {
            return (end.at_tail ? tail_port_ : head_port_)[end.edge];
        };
        const bool labelled = std::any_of(ends.begin(), ends.end(), [](const End& e) { return e.labelled; });
        const bool marked = std::any_of(ends.begin(), ends.end(), [](const End& e) { return e.marked; });
        if (ends.size() < 2 && !labelled) continue;
        std::stable_sort(ends.begin(), ends.end(), [](const End& a, const End& b) { return a.toward < b.toward; });
        const double last = static_cast<double>(ends.size() - 1);
        if (labelled || marked) {
            // A label stands beside the place its line comes to. So the line
            // meets the node there as well, or at the nearest place, and keeps
            // its distance from the others. That also gives marks all the room
            // the side has.
            const double half = port_range(node);
            const double step = last > 0.0 ? std::min(kPortStep, 2.0 * half / last) : 0.0;
            for (std::size_t i = 0; i < ends.size(); ++i) {
                const double least = i == 0 ? -half : port_of(ends[i - 1]) + step;
                port_of(ends[i]) = std::max(std::clamp(ends[i].toward - x_[node], -half, half), least);
            }
            for (std::size_t i = ends.size(); i-- > 0;)
                port_of(ends[i]) =
                    std::min(port_of(ends[i]), half - step * static_cast<double>(ends.size() - 1 - i));
        } else {
            // One that goes straight on does so from the middle.
            double middle = last / 2.0;
            for (std::size_t i = 0; i < ends.size(); ++i)
                if (std::abs(ends[i].toward - x_[node]) < 0.01) middle = static_cast<double>(i);
            double step = std::min(kPortStep, g_.nodes[node].size.b * 0.3 / std::max(middle, last - middle));
            if (step < kPortLeast) {
                // They need all of the side, and that one has to make way.
                const double half = port_range(node);
                step = std::min(kPortLeast, 2.0 * half / last);
                middle = std::max(last - half / step, std::min(middle, half / step));
            }
            for (std::size_t i = 0; i < ends.size(); ++i)
                port_of(ends[i]) = (static_cast<double>(i) - middle) * step;
        }
    }
    // Where the labels of ends stand right beside the nodes, a line that has to
    // bend on its way from one to the other needs room for that.
    for (const auto& [side, ends] : sides)
        for (const End& end : ends) {
            const auto [node, below] = side;
            const double port = (end.at_tail ? tail_port_ : head_port_)[end.edge];
            if (std::abs(x_[node] + port - end.toward) < 0.5) continue;
            (below ? bends_below_ : bends_above_)[rank_[node]] = 1;
        }
    for (const std::vector<int>& chain : chain_)
        for (std::size_t i = 0; i + 1 < chain.size(); ++i) {
            if (std::abs(x_[chain[i]] - x_[chain[i + 1]]) < 0.5) continue;
            const int upper = sub_of_[items_[chain[i]].layer] / kSubs;
            if (beside_labels(chain[i], kStartLabels)) turns_below_[upper] = 1;
            if (beside_labels(chain[i + 1], kEndLabels)) turns_above_[upper + 1] = 1;
        }
}

/// Where the lines that name a cluster meet its frame: where they come to it,
/// or at the nearest place on that side. Those that would meet it at the same
/// place, all coming from beyond a corner, meet it next to each other.
void Component::place_landings() {
    landing_at_.assign(landings_.size(), 0.0);
    std::map<std::pair<int, bool>, std::vector<std::size_t>> sides;
    for (std::size_t i = 0; i < landings_.size(); ++i)
        sides[{landings_[i].cluster, landings_[i].below}].push_back(i);
    for (auto& [side, on] : sides) {
        const double begin = frame_lo_[side.first], end = frame_hi_[side.first];
        const double middle = (begin + end) / 2.0;
        const double lo = std::min(begin + kFrameCorner, middle);
        const double hi = std::max(end - kFrameCorner, middle);
        const auto from = [&](std::size_t i) { return x_[landings_[i].item]; };
        std::stable_sort(on.begin(), on.end(), [&](std::size_t a, std::size_t b) { return from(a) < from(b); });
        const std::size_t n = on.size();
        const double step = n < 2 ? 0.0 : std::min(kPortStep, (hi - lo) / static_cast<double>(n - 1));
        const auto at = [&](std::size_t i) -> double& { return landing_at_[on[i]]; };
        for (std::size_t i = 0; i < n; ++i)
            at(i) = std::max(std::clamp(from(on[i]), lo, hi), i == 0 ? lo : at(i - 1) + step);
        for (std::size_t i = n; i-- > 0;)
            at(i) = std::min(at(i), hi - step * static_cast<double>(n - 1 - i));
    }
}

void Component::measure_layers() {
    thick_.assign(layers_.size(), 0.0);
    least_.assign(layers_.size(), 0.0);
    for (const Item& item : items_) thick_[item.layer] = std::max(thick_[item.layer], item.depth);
    for (std::vector<char>* flags : {&bends_below_, &bends_above_, &turns_below_, &turns_above_})
        flags->assign(static_cast<std::size_t>(ranks_), 0);
    title_way_.assign(static_cast<std::size_t>(cn_), -1);
    title_at_.assign(static_cast<std::size_t>(cn_), 0.0);
    deepest_first_.assign(static_cast<std::size_t>(cn_), -kInf);
    deepest_last_.assign(static_cast<std::size_t>(cn_), -kInf);
    for (const Item& item : items_) {
        const int c = item.cluster;
        if (c < 0) continue;
        if (item.layer == layer_of_[first_[c] * kSubs]) deepest_first_[c] = std::max(deepest_first_[c], item.depth);
        if (item.layer == layer_of_[last_[c] * kSubs]) deepest_last_[c] = std::max(deepest_last_[c], item.depth);
    }
}

/// A title that stands along the flow may be as long as its frame, and that is
/// known before anything has a place across the flow. How many lines it has is
/// then known too, and with them the room it takes there. Where in its strip it
/// stands is decided when the lines are drawn (see finish).
void Component::size_titles_beside() {
    const auto beside = [&](int c) {
        const Title& title = g_.clusters[c].title;
        return title.side == Title::Side::Beside && !title.ways.empty();
    };
    bool any = false;
    for (int c = 0; c < cn_; ++c) any = any || beside(c);
    if (!any) return;

    // A line across the flow to something in the frame may have to pass the
    // title right before it ends.
    std::vector<double> below(static_cast<std::size_t>(cn_), 0.0);
    for (const int k : sideways_)
        for (const bool from : {true, false}) {
            const Edge& e = g_.edges[k];
            const DagEnd here = from ? e.from : e.to, there = from ? e.to : e.from;
            const int through = common(innermost(here), innermost(there));
            for (int c = innermost(here); c >= 0 && c != through; c = g_.clusters[c].parent)
                below[c] = std::max(below[c], kSeen + std::max(kHead, from ? e.from_mark : e.to_mark));
        }

    // The frames as long as they are without the room that bends need: they
    // only get longer.
    const std::vector<Insets> plain = inset_;
    frame_lo_.assign(static_cast<std::size_t>(cn_), 0.0);
    frame_hi_.assign(static_cast<std::size_t>(cn_), 0.0);
    assign_depth();
    const std::vector<Box> boxes = frames();
    inset_ = plain;
    for (int c = 0; c < cn_; ++c) {
        if (!beside(c)) continue;
        const Title& title = g_.clusters[c].title;
        std::vector<double> lengths;
        for (const Extent& way : title.ways) lengths.push_back(way.d);
        title_way_[c] = place_title(lengths, {}, 0.0, boxes[c].d_hi - boxes[c].d_lo - 2.0 * title.pad).way;
        inset_[c].b_lo = title.above + title.ways[title_way_[c]].b + std::max(title.below, below[c]);
    }
}

/// A title across the flow stands where lines come into its frame or leave it.
/// They cross its strip straight, so where they do is known now, and the title
/// gets a place beside them. If there is none, it interrupts them, and the
/// frame gets the room to show how they go on behind it.
void Component::place_titles_across() {
    struct Crossing {
        double at = 0.0;
        double below = 0.0;  ///< what has to be free behind the title if it is in the way
    };
    std::vector<std::vector<Crossing>> crossings(static_cast<std::size_t>(cn_));
    const auto side_of = [&](int c) { return g_.clusters[c].title.side; };
    // From the innermost frame around the end of the line outwards.
    const auto cross = [&](int inner, int through, int rank, Title::Side side, double at, double below) {
        for (int c = inner; c >= 0 && c != through; c = g_.clusters[c].parent) {
            const bool low = side == Title::Side::Low;
            if ((low ? first_[c] : last_[c]) != rank || side_of(c) != side) return;
            if (g_.clusters[c].title.ways.empty()) {
                below -= low ? inset_[c].d_lo : inset_[c].d_hi;
                continue;
            }
            crossings[c].push_back({at, below});
            below = kSeen - g_.clusters[c].title.above;
        }
    };
    std::vector<double> tail_at(static_cast<std::size_t>(m_), 0.0), head_at(static_cast<std::size_t>(m_), 0.0);
    std::vector<int> edge_of(items_.size(), -1);
    for (int k = 0; k < m_; ++k) {
        if (chain_[k].empty()) continue;
        tail_at[k] = x_[chain_[k].front()] + tail_port_[k];
        head_at[k] = x_[chain_[k].back()] + head_port_[k];
        for (const int v : chain_[k])
            if (v >= n_) edge_of[v] = k;
    }
    for (std::size_t i = 0; i < landings_.size(); ++i)
        (landings_[i].below ? head_at : tail_at)[edge_of[landings_[i].item]] = landing_at_[i];
    for (int k = 0; k < m_; ++k) {
        if (chain_[k].empty()) continue;
        for (const bool at_tail : {true, false}) {
            const DagEnd here = end(k, at_tail), there = end(k, !at_tail);
            double below = kSeen + std::max(kHead, mark(k, at_tail));
            // A frame keeps its insets from the deepest of its nodes, so that
            // there is more room before the others.
            if (const int c = innermost(here); !here.is_cluster && c >= 0)
                below -= std::max(0.0, (at_tail ? deepest_last_ : deepest_first_)[c] - g_.nodes[here.index].size.d) / 2.0;
            cross(innermost(here), common(innermost(here), innermost(there)), rank_of(here, at_tail),
                  at_tail ? Title::Side::High : Title::Side::Low, (at_tail ? tail_at : head_at)[k], below);
        }
    }
    for (int i = 0; i < n_; ++i) {
        if (!g_.nodes[i].gate) continue;
        int c = g_.nodes[i].cluster;
        while (c >= 0 && g_.clusters[c].title.ways.empty()) c = g_.clusters[c].parent;
        if (c >= 0 && side_of(c) == Title::Side::Low) crossings[c].push_back({x_[i], 0.0});
    }

    for (int c = 0; c < cn_; ++c) {
        const Title& title = g_.clusters[c].title;
        if (title.ways.empty() || title.side == Title::Side::Beside) continue;
        std::vector<double> lengths;
        for (const Extent& way : title.ways) lengths.push_back(way.b);
        std::vector<Stretch> lines;
        for (const Crossing& crossing : crossings[c]) lines.push_back({crossing.at, crossing.at});
        const TitleSpot spot = place_title(lengths, lines, frame_lo_[c] + title.pad, frame_hi_[c] - title.pad);
        title_way_[c] = spot.way;
        title_at_[c] = spot.at;
        double below = title.below;
        if (spot.crossed)
            for (const Crossing& crossing : crossings[c])
                if (crossing.at > spot.at - kBesideTitle && crossing.at < spot.at + lengths[spot.way] + kBesideTitle)
                    below = std::max(below, crossing.below);
        (title.side == Title::Side::Low ? inset_[c].d_lo : inset_[c].d_hi) =
            title.above + title.ways[spot.way].d + below;
    }
}

/// The room marks need beyond the frames of their rank.
void Component::keep_for_marks() {
    marks_below_.assign(static_cast<std::size_t>(ranks_), 0.0);
    marks_above_.assign(static_cast<std::size_t>(ranks_), 0.0);
    for (int k = 0; k < m_; ++k) {
        if (chain_[k].empty()) continue;  // a loop, or a line across the flow
        double& below = marks_below_[rank_of(end(k, true), true)];
        double& above = marks_above_[rank_of(end(k, false), false)];
        below = std::max(below, mark_beyond(k, true));
        above = std::max(above, mark_beyond(k, false));
    }
}

/// Put the layers after each other. Between two ranks lie the frames that
/// close, the labels, and the frames that open, in this order.
void Component::stack_layers() {
    close_at_.assign(static_cast<std::size_t>(ranks_), 0.0);
    open_at_.assign(static_cast<std::size_t>(ranks_), 0.0);
    std::vector<double> opens(static_cast<std::size_t>(cn_), 0.0), closes = opens;
    for (int c = 0; c < cn_; ++c) {
        // A frame that opens where the one around it opens needs room for both.
        const int p = g_.clusters[c].parent;
        opens[c] = inset_[c].d_lo + (p >= 0 && first_[p] == first_[c] ? opens[p] : 0.0);
        closes[c] = inset_[c].d_hi + (p >= 0 && last_[p] == last_[c] ? closes[p] : 0.0);
        open_at_[first_[c]] = std::max(open_at_[first_[c]], opens[c]);
        close_at_[last_[c]] = std::max(close_at_[last_[c]], closes[c]);
    }
    // The frame itself stands around what is there: a node that is less deep
    // than its layer, or another frame with its own insets.
    above_.assign(static_cast<std::size_t>(cn_), -kInf);
    below_.assign(static_cast<std::size_t>(cn_), -kInf);
    for (int c = cn_ - 1; c >= 0; --c) {  // what is inside a frame first
        const int p = g_.clusters[c].parent;
        above_[c] = std::max(above_[c], (deepest_first_[c] - thick_[layer_of_[first_[c] * kSubs]]) / 2.0) + inset_[c].d_lo;
        below_[c] = std::max(below_[c], (deepest_last_[c] - thick_[layer_of_[last_[c] * kSubs]]) / 2.0) + inset_[c].d_hi;
        if (p >= 0 && first_[p] == first_[c]) above_[p] = std::max(above_[p], above_[c]);
        if (p >= 0 && last_[p] == last_[c]) below_[p] = std::max(below_[p], below_[c]);
    }
    keep_for_marks();
    center_.assign(layers_.size(), 0.0);
    double at = open_at_[0];
    center_[0] = at + thick_[0] / 2.0;
    at += thick_[0];
    for (std::size_t l = 0; l + 1 < layers_.size();) {
        // From one rank's nodes to the next: the gaps in between, and the
        // spare room up to the distance asked for.
        std::size_t next = l + 1;
        while (sub_of_[next] % kSubs != kNodes) ++next;
        std::vector<double> gap, least;
        std::vector<char> elastic;
        double needed = 0.0;
        // What marks take of the first gap and of the last.
        const double below = marks_below_[sub_of_[l] / kSubs], above = marks_above_[sub_of_[next] / kSubs];
        for (std::size_t i = l; i < next; ++i) {
            const int s = sub_of_[i] % kSubs, t = sub_of_[i + 1] % kSubs;
            double sep = 0.0;
            bool stretch = true;
            if (s == kNodes && t == kStartLabels) {
                sep = (bends_below_[sub_of_[l] / kSubs] ? 4.0 + kBendRoom : 4.0) + below;
                stretch = false;
            } else if (s == kEndLabels) {
                sep = (bends_above_[sub_of_[next] / kSubs] ? 4.0 + kBendRoom : 4.0) + above;
                stretch = false;
            } else if (s == kNodes || t == kNodes) {
                const double thick = thick_[s == kNodes ? i + 1 : i];
                sep = t == kNodes && s == kNodes ? 0.0 : (thick > 0.0 ? s_.label : 0.0);
                const double marks = (s == kNodes ? below : 0.0) + (t == kNodes ? above : 0.0);
                if (marks > 0.0) sep = std::max(sep, marks + (thick > 0.0 ? kLabelRoom : kBendRoom));
            } else {
                sep = 8.0;
            }
            // Behind a label at an end is where the line goes across.
            if ((s == kStartLabels && turns_below_[sub_of_[l] / kSubs]) ||
                (t == kEndLabels && turns_above_[sub_of_[next] / kSubs]))
                sep = std::max(sep, kPast + kLabelRoom);
            gap.push_back(sep);
            least.push_back(std::max(sep, least_[i]));
            elastic.push_back(stretch ? 1 : 0);
            needed += sep + (i > l ? thick_[i] : 0.0);
        }
        const auto free = static_cast<double>(std::count(elastic.begin(), elastic.end(), 1));
        if (needed < s_.rank)
            for (std::size_t i = 0; i < gap.size(); ++i) {
                if (free > 0.0 && !elastic[i]) continue;
                gap[i] += (s_.rank - needed) / (free > 0.0 ? free : static_cast<double>(gap.size()));
            }
        // Where the lines need more, the other gaps give what they can spare.
        double lack = 0.0, spare = 0.0;
        for (std::size_t i = 0; i < gap.size(); ++i) (gap[i] < least[i] ? lack : spare) += std::abs(least[i] - gap[i]);
        const double given = lack < spare ? lack / spare : 1.0;
        for (std::size_t i = 0; i < gap.size(); ++i)
            gap[i] = gap[i] < least[i] ? least[i] : gap[i] - (gap[i] - least[i]) * given;
        const int r = sub_of_[l] / kSubs;
        gap.front() += close_at_[r];
        gap.back() += open_at_[r + 1];
        for (std::size_t i = l; i < next; ++i) {
            at += gap[i - l];
            center_[i + 1] = at + thick_[i + 1] / 2.0;
            at += thick_[i + 1];
        }
        l = next;
    }
    depth_ = at + close_at_[ranks_ - 1];
}

/// A cluster's frame, from the items and the frames inside it. It has something
/// in each of its layers, so what is in the first and in the last of them says
/// how far it reaches.
std::vector<Box> Component::frames() const {
    std::vector<Box> boxes(static_cast<std::size_t>(cn_));
    for (int c = 0; c < cn_; ++c)
        boxes[c] = {frame_lo_[c], frame_hi_[c], center_[layer_of_[first_[c] * kSubs]] - deepest_first_[c] / 2.0,
                    center_[layer_of_[last_[c] * kSubs]] + deepest_last_[c] / 2.0, true};
    for (int c = cn_ - 1; c >= 0; --c) {  // what is inside a frame first
        const int p = g_.clusters[c].parent;
        boxes[c].d_lo -= inset_[c].d_lo;
        boxes[c].d_hi += inset_[c].d_hi;
        if (p >= 0 && first_[p] == first_[c]) boxes[p].d_lo = std::min(boxes[p].d_lo, boxes[c].d_lo);
        if (p >= 0 && last_[p] == last_[c]) boxes[p].d_hi = std::max(boxes[p].d_hi, boxes[c].d_hi);
    }
    return boxes;
}

/// Where every line goes, from layer to layer. The frames of a rank belong to
/// its layer: lines go straight through them and bend only in the open space
/// beyond, so that they cross each frame, and pass each title, in line with
/// where they come from or go to inside.
std::vector<std::vector<Stop>> Component::stops(const std::vector<Box>& frames) const {
    const auto top = [&](int l) {
        const int s = sub_of_[l];
        return center_[l] - thick_[l] / 2.0 - (s % kSubs == kNodes ? open_at_[s / kSubs] : 0.0);
    };
    const auto bottom = [&](int l) {
        const int s = sub_of_[l];
        return center_[l] + thick_[l] / 2.0 + (s % kSubs == kNodes ? close_at_[s / kSubs] : 0.0);
    };
    std::vector<std::vector<Stop>> ways(static_cast<std::size_t>(m_));
    std::vector<int> edge_of(items_.size(), -1);
    for (int k = 0; k < m_; ++k) {
        for (const int v : chain_[k]) {
            Stop stop;
            stop.item = v;
            stop.x = x_[v];
            stop.layer = items_[v].layer;
            stop.in = top(stop.layer);
            stop.out = bottom(stop.layer);
            ways[k].push_back(stop);
            if (v >= n_) edge_of[v] = k;
        }
        if (chain_[k].size() < 2) continue;
        ways[k].front().port = tail_port_[k];
        ways[k].back().port = head_port_[k];
        for (const bool at_tail : {true, false}) {
            Stop& end = at_tail ? ways[k].front() : ways[k].back();
            if (end.item >= n_) continue;
            end.end = center_[end.layer];
            end.shy = to_open(k, at_tail);
            end.mark = mark_beyond(k, at_tail);
            end.marked = mark(k, at_tail) > 0.0;
        }
    }
    for (std::size_t i = 0; i < landings_.size(); ++i) {
        const auto [item, cluster, below] = landings_[i];
        const int k = edge_of[item];
        const Box& frame = frames[cluster];
        Stop side;
        side.x = landing_at_[i];
        side.layer = layer_of_[(below ? first_[cluster] : last_[cluster]) * kSubs];
        side.in = side.out = below ? top(side.layer) : bottom(side.layer);
        side.end = below ? frame.d_lo : frame.d_hi;
        side.shy = to_open(k, !below);
        side.mark = mark_beyond(k, !below);
        side.marked = mark(k, !below) > 0.0;
        ways[k].insert(below ? ways[k].end() : ways[k].begin(), side);
    }
    return ways;
}

/// How far a line goes on straight beyond a stop, and beyond a mark that was
/// given its room: an arrowhead stands on it there, or its label interrupts it,
/// and the two pieces a reader sees have to lie on one axis. The label of an
/// end is no obstacle until the line turns towards it.
double Component::straight(const Stop& stop) const {
    if (ends_at(stop)) return stop.marked ? 0.0 : kHead;
    const Item::Kind kind = items_[stop.item].kind;
    return kind == Item::Kind::Label ? kUpright : kind == Item::Kind::EndLabel ? kPast : 0.0;
}

/// And how much of a gap it goes along the flow there, with the bend.
double Component::stub(const Stop& stop, double gap, bool flat) const {
    const double least = straight(stop) > 0.0 || stop.marked ? straight(stop) + kCorner : 0.0;
    return ends_at(stop) || flat ? std::max(gap * kStub, least) : least;
}

/// Whether a line may go straight from one bend to the next: nothing is in the
/// way, and it is not too flat.
bool Component::direct(const Stop& a, const Stop& b) const {
    const Spot p{a.x, a.out + a.mark}, q{b.x, b.in - b.mark};
    if (std::abs(q.b - p.b) > kSteepest * (q.d - p.d)) return false;
    return (a.item < 0 || clear(a.item, p, q)) && (b.item < 0 || clear(b.item, p, q));
}

/// Give each line of a bundle its track. Of two lines that go to the same side
/// the one that starts farther out is the first to turn: then neither crosses
/// the other, unless it has to. Two that go to opposite sides cross once in
/// either order, and only need different tracks.
void assign_tracks_to(Bundle& bundle) {
    std::vector<Pass*> up, down;  // to greater and to smaller breadth
    for (Pass& pass : bundle.passes) (pass.to > pass.from ? up : down).push_back(&pass);
    std::stable_sort(up.begin(), up.end(), [](const Pass* a, const Pass* b) {
        return a->from != b->from ? a->from > b->from : a->to > b->to;
    });
    std::stable_sort(down.begin(), down.end(), [](const Pass* a, const Pass* b) {
        return a->from != b->from ? a->from < b->from : a->to < b->to;
    });
    // Per track, the lines on it in the order of their coming.
    std::vector<std::vector<const Pass*>> ups, downs;
    for (Pass* pass : up) {
        std::size_t t = ups.size();
        while (t > 0 && ups[t - 1].back()->from >= pass->to + kTrack) --t;
        if (t == ups.size()) ups.emplace_back();
        ups[t].push_back(pass);
        pass->track = static_cast<int>(t);
    }
    for (Pass* pass : down) {
        std::size_t t = downs.size();
        while (t > 0 && (downs[t - 1].empty() || downs[t - 1].back()->from <= pass->to - kTrack)) --t;
        const auto taken = [&](const std::vector<const Pass*>& others) {
            // They follow each other from far to near: the first that begins
            // before this one's end is the only one that can reach it.
            const auto it = std::partition_point(others.begin(), others.end(), [&](const Pass* other) {
                return other->from >= pass->hi() + kTrack;
            });
            return it != others.end() && (*it)->to > pass->lo() - kTrack;
        };
        while (t < ups.size() && taken(ups[t])) ++t;
        if (t >= downs.size()) downs.resize(t + 1);
        downs[t].push_back(pass);
        pass->track = static_cast<int>(t);
    }
    bundle.tracks = static_cast<int>(std::max(ups.size(), downs.size()));
}

/// Lines that have to go across the flow in the same gap between two layers
/// would run on top of each other there. Those whose ways overlap get tracks
/// of their own, and the gap the room for them. A line that goes across alone
/// and not far keeps its soft curve; it only needs room for its bends, and for
/// a straight piece where an arrowhead or a label stands on it.
void Component::assign_tracks() {
    bundles_.assign(layers_.size(), {});
    const std::vector<std::vector<Stop>> ways = stops(frames());
    std::vector<std::vector<Pass>> passes(layers_.size());
    // The labels of ends stand as near to their nodes as the lines allow.
    const auto tight = [&](int l) {
        return sub_of_[l] % kSubs == kEndLabels || sub_of_[l + 1] % kSubs == kStartLabels;
    };
    for (int k = 0; k < m_; ++k) {
        const DagCurve curve = g_.edges[k].curve;
        for (std::size_t i = 0; i + 1 < ways[k].size(); ++i) {
            const Stop& a = ways[k][i];
            const Stop& b = ways[k][i + 1];
            const double way = std::abs(b.at() - a.at());
            // Between a node and the labels right beside it no line bends early.
            const double before = a.mark + (tight(a.layer) ? 0.0 : straight(a));
            const double behind = b.mark + (tight(a.layer) ? 0.0 : straight(b));
            if (!tight(a.layer))
                least_[a.layer] = std::max(least_[a.layer], before + behind + (way < 0.5 ? 0.0 : 2.0 * kCorner));
            if (way < 0.5) continue;
            Pass pass;
            pass.edge = k;
            pass.step = static_cast<int>(i);
            pass.from = a.at();
            pass.to = b.at();
            pass.before = before + kTurnRoom;
            pass.behind = behind + kTurnRoom;
            pass.stepped = curve == DagCurve::Step || curve == DagCurve::StepBefore || curve == DagCurve::StepAfter;
            if (pass.stepped) {
                pass.share = curve == DagCurve::Step ? 0.5 : curve == DagCurve::StepBefore ? 0.25 : 0.75;
                if (flipped_[k]) pass.share = 1.0 - pass.share;
            }
            const double gap = b.in - b.mark - a.out - a.mark;
            const double slanted = gap - stub(a, gap, false) - stub(b, gap, false);
            pass.across = pass.stepped || (way > kShortWay && (way > kSteepest * slanted || !direct(a, b)));
            passes[a.layer].push_back(pass);
        }
    }
    for (std::size_t l = 0; l < passes.size(); ++l) {
        std::vector<Pass>& here = passes[l];
        std::stable_sort(here.begin(), here.end(), [](const Pass& a, const Pass& b) { return a.lo() < b.lo(); });
        for (std::size_t i = 0; i < here.size();) {
            Bundle bundle;
            double reach = here[i].hi();
            bool across = false;
            for (; i < here.size() && (bundle.passes.empty() || here[i].lo() < reach + kTrack); ++i) {
                reach = std::max(reach, here[i].hi());
                across = across || here[i].across;
                bundle.before = std::max(bundle.before, here[i].before);
                bundle.behind = std::max(bundle.behind, here[i].behind);
                bundle.passes.push_back(here[i]);
            }
            if (!across) continue;
            const Pass& first = bundle.passes.front();
            if (bundle.passes.size() == 1 && !first.stepped &&
                (first.hi() - first.lo() < kLongWay || g_.edges[first.edge].curve == DagCurve::Linear))
                continue;
            if (bundle.passes.size() == 1) {
                // With no other beside it, it needs room for its bends alone.
                bundle.before += kCorner - kTurnRoom;
                bundle.behind += kCorner - kTurnRoom;
            }
            assign_tracks_to(bundle);
            least_[l] = std::max(least_[l], bundle.depth());
            bundles_[l].push_back(std::move(bundle));
        }
    }
    assign_depth();
}

void Component::assign_depth() {
    stack_layers();
    // A frame that has to be longer than what it holds gets the difference as
    // margin, and everything after it moves out of the way.
    std::vector<Box> boxes = frames();
    for (int c = cn_ - 1; c >= 0; --c) {
        const Box& box = boxes[c];
        const double need = g_.clusters[c].min_size.d - (box.d_hi - box.d_lo);
        if (need <= 0.0) continue;
        inset_[c].d_lo += need / 2.0;
        inset_[c].d_hi += need / 2.0;
        stack_layers();
        boxes = frames();
    }
}

// -- 6. the drawing ---------------------------------------------------------------

/// Is the straight line free of the nodes and labels that share a layer with
/// `item`, where it begins or ends?
bool Component::clear(int item, Spot from, Spot to) const {
    const std::vector<int>& layer = layers_[items_[item].layer];
    const double middle = center_[items_[item].layer];
    const double lo = std::min(from.b, to.b) - kClearance, hi = std::max(from.b, to.b) + kClearance;
    const auto free = [&](int v) {
        const Item& other = items_[v];
        if (other.depth <= 0.0) return true;
        double t0 = 0.0, t1 = 0.0;
        return !part_inside(from, to,
                            {x_[v] - other.lo - kClearance, x_[v] + other.hi + kClearance,
                             middle - other.depth / 2.0 - kClearance, middle + other.depth / 2.0 + kClearance, true},
                            t0, t1);
    };
    for (std::size_t i = static_cast<std::size_t>(pos_[item]) + 1; i < layer.size(); ++i) {
        if (x_[layer[i]] - items_[layer[i]].lo > hi) break;
        if (!free(layer[i])) return false;
    }
    for (std::size_t i = static_cast<std::size_t>(pos_[item]); i-- > 0;) {
        if (x_[layer[i]] + items_[layer[i]].hi < lo) break;
        if (!free(layer[i])) return false;
    }
    return true;
}

void Component::draw_loops(Layout& out) const {
    const auto draw = [&](const LoopSet& set, double side, double inner, double middle) {
        for (const Loop& loop : set.loops) {
            const double far = side + loop.reach;
            out.routes[loop.edge] = trace({{{inner, middle - loop.half}},
                                           {{far, middle - loop.half}, kLoopCorner},
                                           {{far, middle + loop.half}, kLoopCorner},
                                           {{inner, middle + loop.half}}},
                                          DagCurve::Smooth);
            const Extent label = g_.edges[loop.edge].label;
            if (!label.empty())
                out.labels[loop.edge].add(side + loop.label_lo, side + loop.label_lo + label.b,
                                          middle - label.d / 2.0, middle + label.d / 2.0);
            const Extent first = g_.edges[loop.edge].from_label, last = g_.edges[loop.edge].to_label;
            const double lo = side + loop.ends_lo;
            if (!first.empty())
                out.from_labels[loop.edge].add(lo, lo + first.b, middle - loop.ends_half - first.d,
                                               middle - loop.ends_half);
            if (!last.empty())
                out.to_labels[loop.edge].add(lo, lo + last.b, middle + loop.ends_half,
                                             middle + loop.ends_half + last.d);
        }
    };
    for (int i = 0; i < n_; ++i)
        draw(node_loops_[i], x_[i] + g_.nodes[i].size.b / 2.0, x_[i], center_[items_[i].layer]);
    for (int c = 0; c < cn_; ++c) {
        const Box& frame = out.frames[c];
        draw(cluster_loops_[c], frame.b_hi, frame.b_hi, (frame.d_lo + frame.d_hi) / 2.0);
    }
}

/// The strip in which a title along the flow stands.
Box Component::beside_strip(int c, const Box& frame) const {
    const Title& title = g_.clusters[c].title;
    const double lo = frame.b_lo + title.above;
    Box strip;
    strip.add(lo, lo + title.ways[title_way_[c]].b, frame.d_lo + title.pad, frame.d_hi - title.pad);
    return strip;
}

/// A line that comes into a frame between two ranks crosses the strip of a
/// title along the flow. A turn on either side of the strip keeps the curves of
/// its bends out of it: the title may interrupt the line there, and what is
/// seen of it before and behind has to be in line.
std::vector<Turn> Component::straight_past_titles(std::vector<Turn> turns, const std::vector<Box>& frames) const {
    for (int c = 0; c < cn_; ++c) {
        if (title_way_[c] < 0 || g_.clusters[c].title.side != Title::Side::Beside) continue;
        const Box strip = beside_strip(c, frames[c]);
        for (std::size_t i = 0; i + 1 < turns.size(); ++i) {
            const Spot p = turns[i].at, q = turns[i + 1].at;
            if (std::min(p.b, q.b) >= strip.b_lo || std::max(p.b, q.b) <= strip.b_hi) continue;
            if (std::max(p.d, q.d) <= strip.d_lo || std::min(p.d, q.d) >= strip.d_hi) continue;
            const auto at = [&](double b) {
                return Turn{{b, p.d + (q.d - p.d) * (b - p.b) / (q.b - p.b)}};
            };
            const bool up = p.b < q.b;
            const std::array<Turn, 2> both{at(up ? strip.b_lo : strip.b_hi), at(up ? strip.b_hi : strip.b_lo)};
            turns.insert(turns.begin() + static_cast<std::ptrdiff_t>(i) + 1, both.begin(), both.end());
            i += 2;
        }
    }
    return turns;
}

/// Where the titles stand, now that all lines are drawn.
std::vector<PlacedTitle> Component::finish_titles(const Layout& out) const {
    std::vector<PlacedTitle> titles(static_cast<std::size_t>(cn_));
    std::vector<Box> reach(out.routes.size());  // most lines are nowhere near a title
    for (std::size_t k = 0; k < reach.size(); ++k)
        for (const Spot& spot : out.routes[k]) reach[k].add(spot.b, spot.b, spot.d, spot.d);
    for (int c = 0; c < cn_; ++c) {
        if (title_way_[c] < 0) continue;
        const Title& title = g_.clusters[c].title;
        const Extent size = title.ways[title_way_[c]];
        const Box& frame = out.frames[c];
        titles[c].way = title_way_[c];
        if (title.side != Title::Side::Beside) {
            const double d = title.side == Title::Side::Low ? frame.d_lo + title.above
                                                            : frame.d_hi - title.above - size.d;
            titles[c].box.add(title_at_[c], title_at_[c] + size.b, d, d + size.d);
            continue;
        }
        const Box strip = beside_strip(c, frame);
        const double sign = title.from_high ? -1.0 : 1.0;  // the strip as it is read
        std::vector<Stretch> lines;
        for (std::size_t k = 0; k < reach.size(); ++k) {
            const Box& all = reach[k];
            if (!all.any || all.b_hi < strip.b_lo || all.b_lo > strip.b_hi || all.d_hi < strip.d_lo ||
                all.d_lo > strip.d_hi)
                continue;
            const std::vector<Spot>& route = out.routes[k];
            for (std::size_t i = 0; i + 1 < route.size(); ++i) {
                const Spot p = route[i], q = route[i + 1];
                double t0 = 0.0, t1 = 1.0;
                if (!part_inside(p, q, strip, t0, t1)) continue;
                const double a = sign * (p.d + (q.d - p.d) * t0), b = sign * (p.d + (q.d - p.d) * t1);
                lines.push_back({std::min(a, b), std::max(a, b)});
            }
        }
        const double lo = std::min(sign * strip.d_lo, sign * strip.d_hi);
        const double hi = std::max(sign * strip.d_lo, sign * strip.d_hi);
        const double at = place_title({size.d}, lines, lo, hi).at;
        titles[c].box.add(strip.b_lo, strip.b_hi, std::min(sign * at, sign * (at + size.d)),
                          std::max(sign * at, sign * (at + size.d)));
    }
    return titles;
}

Layout Component::finish() {
    Layout out;
    out.centers.resize(static_cast<std::size_t>(n_));
    out.routes.resize(static_cast<std::size_t>(m_));
    out.labels.resize(static_cast<std::size_t>(m_));
    out.from_labels.resize(static_cast<std::size_t>(m_));
    out.to_labels.resize(static_cast<std::size_t>(m_));
    std::vector<int> leaving(static_cast<std::size_t>(n_), 0), arriving = leaving;
    for (const std::vector<int>& chain : chain_) {
        if (chain.size() < 2) continue;
        if (chain.front() < n_) ++leaving[chain.front()];
        if (chain.back() < n_) ++arriving[chain.back()];
    }
    for (int i = 0; i < n_; ++i) out.crowd.push_back(std::max(leaving[i], arriving[i]));
    for (int i = 0; i < n_; ++i) out.centers[i] = {x_[i], center_[items_[i].layer]};
    out.frames = frames();
    draw_loops(out);

    const std::vector<std::vector<Stop>> ways = stops(out.frames);
    // Where each line that has a track goes across, by its steps.
    std::vector<std::vector<std::optional<double>>> level(static_cast<std::size_t>(m_));
    for (int k = 0; k < m_; ++k) level[k].resize(ways[k].size());
    for (const std::vector<Bundle>& between : bundles_)
        for (const Bundle& bundle : between) {
            const Pass& any = bundle.passes.front();
            const double lo = ways[any.edge][any.step].out + bundle.before;
            const double hi = ways[any.edge][any.step + 1].in - bundle.behind;
            const double last = static_cast<double>(bundle.tracks - 1);
            const double spare = std::max(0.0, hi - lo - kTrack * last);
            const double step = std::min(kWideTrack, kTrack + spare / (last + 2.0));
            const double share = bundle.tracks == 1 && bundle.passes.size() == 1 ? any.share : 0.5;
            const double first = lo + std::max(0.0, hi - lo - step * last) * share;
            for (const Pass& pass : bundle.passes) level[pass.edge][pass.step] = first + step * pass.track;
        }

    // A line leaves a node, and arrives at one, along the flow. Between two
    // bends it goes straight where nothing is in the way and it is not too
    // flat, else out of the layer, across, and into the next.
    for (int k = 0; k < m_; ++k) {
        const std::vector<Stop>& way = ways[k];
        if (way.size() < 2) continue;
        const DagCurve curve = g_.edges[k].curve;
        std::vector<Turn> turns;
        for (std::size_t i = 0; i + 1 < way.size(); ++i) {
            const Stop& a = way[i];
            const Stop& b = way[i + 1];
            const double from = a.at(), to = b.at();
            const double lo = a.out + a.mark, hi = b.in - b.mark, gap = hi - lo;
            // The corner at the border of a layer may be cut only a little,
            // or the line gets too near to what is beside it there.
            const double cap_a = a.out > a.in ? 16.0 : kInf, cap_b = b.out > b.in ? 16.0 : kInf;
            if (ends_at(a)) turns.push_back({{from, a.end}});
            turns.push_back({{from, a.out}, ends_at(a) ? kInf : cap_a});
            if (from == to) {
                // Straight on. The curve of a bend before or behind this ends
                // where a mark begins.
                if (a.marked) turns.push_back({{from, lo}});
                if (b.marked) turns.push_back({{to, hi}});
            } else if (level[k][i]) {
                // The marks at the ends stay on straight pieces, and a little
                // of the line is seen between them and the corners.
                const double at = *level[k][i];
                const auto corner = [](double room) {
                    return std::min(kTrackCorner, std::max(room - (kTurnRoom - kCorner) / 2.0, kCorner));
                };
                const double leaves = std::min(lo + straight(a), at - kCorner);
                const double arrives = std::max(hi - straight(b), at + kCorner);
                turns.push_back({{from, leaves}});
                turns.push_back({{from, at}, corner(at - leaves)});
                turns.push_back({{to, at}, corner(arrives - at)});
                turns.push_back({{to, arrives}});
            } else if (curve == DagCurve::Linear && gap > 0.0) {
                // From corner to corner, but upright where a label is, and for
                // the whole of an arrowhead or not at all.
                const auto upright = [&](const Stop& stop) {
                    const double end = stop.shy < 0.5 ? 0.0 : std::max(0.0, straight(stop) + kCorner - stop.shy);
                    return std::min(ends_at(stop) ? end : straight(stop), gap * kStub);
                };
                turns.push_back({{from, lo + upright(a)}});
                turns.push_back({{to, hi - upright(b)}});
            } else {
                // Straight on, then the bend, and across what is left of the gap.
                const bool flat = !direct(a, b);
                double stub_a = stub(a, gap, flat), stub_b = stub(b, gap, flat);
                if (const double both = stub_a + stub_b; both > gap) {
                    stub_a *= gap / both;
                    stub_b *= gap / both;
                }
                turns.push_back({{from, lo + std::min(straight(a), stub_a * 0.7)}});
                turns.push_back({{from, lo + stub_a}});
                turns.push_back({{to, hi - stub_b}});
                turns.push_back({{to, hi - std::min(straight(b), stub_b * 0.7)}});
            }
            turns.push_back({{to, b.in}, ends_at(b) ? kInf : cap_b});
            if (ends_at(b)) turns.push_back({{to, b.end}});
        }
        turns = straight_past_titles(std::move(turns), out.frames);
        std::vector<Spot> route = trace(turns, curve);
        if (flipped_[k]) std::reverse(route.begin(), route.end());
        out.routes[k] = std::move(route);
        if (const int v = label_item_[k]; v >= 0) {
            const Item& item = items_[v];
            out.labels[k].add(x_[v] - item.lo, x_[v] + item.hi, center_[item.layer] - item.depth / 2.0,
                              center_[item.layer] + item.depth / 2.0);
        }
        const auto beside = [&](int v, Box& box) {
            if (v < 0) return;
            const Item& item = items_[v];
            box.add(x_[v] + kEndLabelGap, x_[v] + item.hi, center_[item.layer] - item.depth / 2.0,
                    center_[item.layer] + item.depth / 2.0);
        };
        beside(start_item_[k], flipped_[k] ? out.to_labels[k] : out.from_labels[k]);
        beside(end_item_[k], flipped_[k] ? out.from_labels[k] : out.to_labels[k]);
    }

    for (const int k : sideways_) {
        const Edge& e = g_.edges[k];
        const auto box_of = [&](DagEnd end) {
            if (end.is_cluster) return out.frames[end.index];
            const Extent size = g_.nodes[end.index].size;
            const Spot c = out.centers[end.index];
            Box box;
            box.add(c.b - size.b / 2.0, c.b + size.b / 2.0, c.d - size.d / 2.0, c.d + size.d / 2.0);
            return box;
        };
        const Box a = box_of(e.from), b = box_of(e.to);
        const double d = !e.from.is_cluster ? out.centers[e.from.index].d
                         : !e.to.is_cluster ? out.centers[e.to.index].d
                                            : (std::max(a.d_lo, b.d_lo) + std::min(a.d_hi, b.d_hi)) / 2.0;
        const bool after = a.b_lo + a.b_hi <= b.b_lo + b.b_hi;  // `to` stands after `from`
        const double from = e.from.is_cluster ? (after ? a.b_hi : a.b_lo) : out.centers[e.from.index].b;
        const double to = e.to.is_cluster ? (after ? b.b_lo : b.b_hi) : out.centers[e.to.index].b;
        out.routes[k] = {{from, d}, {to, d}};
        if (e.label.empty()) continue;
        // Beside the node, where room was kept for it, or beside the frame.
        const Box& near = e.from.is_cluster && !e.to.is_cluster ? b : a;
        const bool above = &near == &a ? after : !after;
        const double gap = lead(&near == &a ? e.from_mark : e.to_mark);
        const double at = above ? near.b_hi + gap : near.b_lo - gap - e.label.b;
        out.labels[k].add(at, at + e.label.b, d - e.label.d / 2.0, d + e.label.d / 2.0);
    }

    out.titles = finish_titles(out);

    // Move everything to where it begins at zero.
    double lo = kInf, hi = -kInf;
    for (std::size_t v = 0; v < items_.size(); ++v) {
        lo = std::min(lo, x_[v] - items_[v].lo);
        hi = std::max(hi, x_[v] + items_[v].hi);
    }
    for (int c = 0; c < cn_; ++c) {
        lo = std::min(lo, out.frames[c].b_lo - aside_[c]);
        hi = std::max(hi, out.frames[c].b_hi + std::max(aside_[c], cluster_loops_[c].extent));
    }
    for (Spot& p : out.centers) p.b -= lo;
    for (std::vector<Spot>& route : out.routes)
        for (Spot& p : route) p.b -= lo;
    for (PlacedTitle& title : out.titles) {
        title.box.b_lo -= lo;
        title.box.b_hi -= lo;
    }
    for (std::vector<Box>* boxes : {&out.frames, &out.labels, &out.from_labels, &out.to_labels})
        for (Box& box : *boxes) {
            box.b_lo -= lo;
            box.b_hi -= lo;
        }
    out.size = {hi - lo, depth_};
    return out;
}

} // namespace

double loop_side(const std::vector<Edge>& loops) {
    if (loops.empty()) return 0.0;
    // Half a pixel to spare: nest_loops compares sums of the same numbers.
    return 2.0 * (nested_openings(loops, kLoopHalf, any_marked(loops) ? kPortStep : kLoopHalf).back() + 2.5);
}

double crowded_side(int lines, double apart) {
    return lines < 2 ? 0.0 : static_cast<double>(lines - 1) * apart + 2.0 * kNodeCorner;
}

void Account::refuse(std::size_t line, std::string_view what) const {
    throw Error(cworks::validation_failed(line > 0 ? at_line(type, line, what)
                                                   : std::string(type) + ": " + std::string(what)));
}

void Account::add_copies(std::size_t lines, std::size_t line) {
    copied_lines += lines;
    if (copied_lines > kMaxDagParts)
        refuse(line, "too many connections have the same text: more than 65536 repeated lines of text cannot be drawn");
}

/// Every bend and every label is an item of a layer, so this bounds the time
/// and the memory of all that follows.
void Account::add_bend(std::size_t line) {
    if (++bends > kMaxDagParts - copied_lines)
        refuse(line, copied_lines == 0
                         ? "too many connections pass too many ranks: more than 65536 bends cannot be drawn"
                         : "too many connections pass too many ranks: more than 65536 bends and repeated lines of "
                           "text cannot be drawn");
}

Layout lay_out(const Graph& graph, const Spacing& spacing, Account& account) {
    const int n = static_cast<int>(graph.nodes.size());
    const int cn = static_cast<int>(graph.clusters.size());
    const int m = static_cast<int>(graph.edges.size());
    Layout out;
    out.centers.resize(graph.nodes.size());
    out.crowd.resize(graph.nodes.size());
    out.frames.resize(graph.clusters.size());
    out.titles.resize(graph.clusters.size());
    out.routes.resize(graph.edges.size());
    out.labels.resize(graph.edges.size());
    out.from_labels.resize(graph.edges.size());
    out.to_labels.resize(graph.edges.size());

    std::vector<char> filled(graph.clusters.size(), 0);
    for (const Node& node : graph.nodes)
        for (int c = node.cluster; c >= 0; c = graph.clusters[c].parent) filled[c] = 1;
    const auto encloses = [&](DagEnd outer, DagEnd inner) {
        if (!outer.is_cluster || outer == inner) return false;
        for (int c = inner.is_cluster ? inner.index : graph.nodes[inner.index].cluster; c >= 0;
             c = graph.clusters[c].parent)
            if (c == outer.index) return true;
        return false;
    };
    const auto exists = [&](DagEnd end) {
        if (end.index < 0) return false;
        return end.is_cluster ? end.index < cn && filled[end.index] : end.index < n;
    };
    std::vector<char> usable(graph.edges.size(), 0);
    for (int k = 0; k < m; ++k) {
        const Edge& e = graph.edges[k];
        usable[k] = exists(e.from) && exists(e.to) && !encloses(e.from, e.to) && !encloses(e.to, e.from);
    }

    // Parts that nothing joins are laid out on their own and set side by side,
    // so that a tall node in one does not pull the ranks of another apart. A
    // cluster joins all it holds.
    std::vector<int> part(static_cast<std::size_t>(n + cn));
    std::iota(part.begin(), part.end(), 0);
    const auto find = [&](int v) {
        while (part[v] != v) v = part[v] = part[part[v]];
        return v;
    };
    const auto join = [&](int a, int b) {
        a = find(a);
        b = find(b);
        if (a != b) part[std::max(a, b)] = std::min(a, b);
    };
    const auto key = [&](DagEnd end) { return end.is_cluster ? n + end.index : end.index; };
    for (int i = 0; i < n; ++i)
        if (graph.nodes[i].cluster >= 0) join(i, n + graph.nodes[i].cluster);
    for (int c = 0; c < cn; ++c)
        if (graph.clusters[c].parent >= 0 && filled[c]) join(n + c, n + graph.clusters[c].parent);
    for (int k = 0; k < m; ++k)
        if (usable[k]) join(key(graph.edges[k].from), key(graph.edges[k].to));

    struct Part {
        Graph graph{};
        std::vector<int> nodes{}, clusters{}, edges{};
    };
    std::vector<Part> parts;
    std::vector<int> number(static_cast<std::size_t>(n + cn), -1);  // of a part, by its root
    std::vector<int> local(static_cast<std::size_t>(n + cn), -1);
    for (int i = 0; i < n; ++i) {
        const int root = find(i);
        if (number[root] < 0) {
            number[root] = static_cast<int>(parts.size());
            parts.emplace_back();
        }
        Part& p = parts[number[root]];
        local[i] = static_cast<int>(p.nodes.size());
        p.nodes.push_back(i);
        p.graph.nodes.push_back(graph.nodes[i]);
    }
    for (int c = 0; c < cn; ++c) {
        if (!filled[c]) continue;
        Part& p = parts[number[find(n + c)]];
        local[n + c] = static_cast<int>(p.clusters.size());
        p.clusters.push_back(c);
        Cluster cluster = graph.clusters[c];
        if (cluster.parent >= 0) cluster.parent = local[n + cluster.parent];
        p.graph.clusters.push_back(cluster);
    }
    for (Part& p : parts)
        for (Node& node : p.graph.nodes)
            if (node.cluster >= 0) node.cluster = local[n + node.cluster];
    for (int k = 0; k < m; ++k) {
        if (!usable[k]) continue;
        Edge edge = graph.edges[k];
        Part& p = parts[number[find(key(edge.from))]];
        edge.from.index = local[key(edge.from)];
        edge.to.index = local[key(edge.to)];
        p.edges.push_back(k);
        p.graph.edges.push_back(edge);
    }

    double at = 0.0;
    for (const Part& p : parts) {
        Layout done = Component(p.graph, spacing, account).run();
        const auto shifted = [&](Box box) {
            box.b_lo += at;
            box.b_hi += at;
            return box;
        };
        for (std::size_t i = 0; i < p.nodes.size(); ++i) {
            out.centers[p.nodes[i]] = {done.centers[i].b + at, done.centers[i].d};
            out.crowd[p.nodes[i]] = done.crowd[i];
        }
        for (std::size_t c = 0; c < p.clusters.size(); ++c) {
            out.frames[p.clusters[c]] = shifted(done.frames[c]);
            out.titles[p.clusters[c]] = {done.titles[c].way, shifted(done.titles[c].box)};
        }
        for (std::size_t k = 0; k < p.edges.size(); ++k) {
            for (Spot& spot : done.routes[k]) spot.b += at;
            const int e = p.edges[k];
            out.routes[e] = std::move(done.routes[k]);
            if (done.labels[k].any) out.labels[e] = shifted(done.labels[k]);
            if (done.from_labels[k].any) out.from_labels[e] = shifted(done.from_labels[k]);
            if (done.to_labels[k].any) out.to_labels[e] = shifted(done.to_labels[k]);
        }
        out.size.b = at + done.size.b;
        out.size.d = std::max(out.size.d, done.size.d);
        at += done.size.b + spacing.node;
    }
    return out;
}

} // namespace cdiagram::detail::level
