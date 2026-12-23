// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "ortho_layout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <string>
#include <utility>

#include <cworks/app_error.hpp>

#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "title_place.hpp"

namespace cdiagram::detail {

namespace {

constexpr double kMargin = 16.0;    ///< between a line and a border beside it; an arrowhead fits
constexpr double kTrack = 14.0;     ///< between two lines side by side
constexpr double kLabelGap = 7.0;   ///< between a label and what is beside it
constexpr double kMarker = 16.0;    ///< of a line between its end and a label: its arrowhead,
                                    ///< and with the gap beside the label 12 px to follow it by
constexpr double kShortest = 32.0;  ///< a line straight from one box to another

// What a way costs besides its length, in pixels of detour.
constexpr int kBend = 60;
constexpr int kCrossing = 45;
constexpr int kCornerCrossing = 12;
constexpr int kForeignFrame = 150;
constexpr int kTitleCell = 60;
constexpr int kNarrowStrip = 8;
constexpr int kCompany = 2;

/// Bounds on the work, for hostile input: beyond them the drawing is refused.
constexpr std::size_t kMaxCells = 1000000;
/// Pixels from one end to the other. Blocks inside blocks can grow with every
/// level, and the search counts in whole numbers.
constexpr double kMaxExtent = 1e7;
constexpr long long kMaxSteps = 16000000;
/// After this much work the search heads for the goal and takes the first way
/// it finds, whatever that crosses. It keeps clear of every box like any other,
/// but it may make a detour. Where so many lines cross, none can be followed
/// anyway; and to avoid some of the crossings is what takes the time.
constexpr long long kPatientSteps = 10000000;
constexpr int kHaste = 3;
/// Up to this much work the ways are looked for a second time, when all the
/// others are known.
constexpr long long kRefineSteps = 3000000;

// Directions of travel, clockwise as seen on the screen.
constexpr int kRight = 0, kDown = 1, kLeft = 2, kUp = 3;
constexpr bool sideways(int dir) { return dir == kRight || dir == kLeft; }
constexpr bool ascending(int dir) { return dir == kRight || dir == kDown; }
constexpr int opposite(int dir) { return (dir + 2) % 4; }

template <class T>
T& at(std::vector<T>& v, int i) { return v[static_cast<std::size_t>(i)]; }
template <class T>
const T& at(const std::vector<T>& v, int i) { return v[static_cast<std::size_t>(i)]; }

/// The strips of one direction: strip 0 is outside before everything, strip s
/// lies between borders s-1 and s, the last one is outside behind everything.
struct Axis {
    std::vector<double> borders;  ///< where the builder wants them, ascending
    std::vector<double> nominal;  ///< width of each strip there
    std::vector<int> middle;      ///< of each strip, for the search
    std::vector<char> covered;    ///< a box somewhere spans the strip
    std::vector<double> least;    ///< what labels and titles ask of the strip
    std::vector<double> start;    ///< the result: the low border of each strip, and the end

    int strips() const { return static_cast<int>(nominal.size()); }

    void prepare() {
        std::sort(borders.begin(), borders.end());
        std::vector<double> distinct;
        for (const double b : borders)
            if (distinct.empty() || b - distinct.back() > 0.01) distinct.push_back(b);
        borders = std::move(distinct);
        nominal.assign(borders.size() + 1, 0.0);
        for (std::size_t i = 1; i < borders.size(); ++i) nominal[i] = borders[i] - borders[i - 1];
        const double origin = borders.empty() ? 0.0 : borders.front();
        for (std::size_t i = 0; i < nominal.size(); ++i) {
            const double lo = i == 0 ? origin - kMargin : borders[i - 1];
            const double hi = i < borders.size() ? borders[i] : lo + kMargin;
            middle.push_back(static_cast<int>(std::lround((lo + hi) / 2.0 - origin)));
        }
        covered.assign(nominal.size(), 0);
        least = nominal;
    }

    /// The border at `v`.
    int border(double v) const {
        const auto it = std::lower_bound(borders.begin(), borders.end(), v - 0.01);
        return static_cast<int>(std::min<std::ptrdiff_t>(
            it - borders.begin(), static_cast<std::ptrdiff_t>(borders.size()) - 1));
    }
};

/// The strips a rectangle covers, on both axes.
struct Span {
    int lo[2] = {0, 0};
    int hi[2] = {-1, -1};
    bool empty() const { return hi[0] < lo[0] || hi[1] < lo[1]; }
    bool holds(const Span& o) const {
        return lo[0] <= o.lo[0] && lo[1] <= o.lo[1] && hi[0] >= o.hi[0] && hi[1] >= o.hi[1];
    }
};

/// A straight stretch of a way. One on axis 0 is vertical and lies in a
/// column; one on axis 1 is horizontal and lies in a row.
struct Run {
    int axis = 0;
    int strip = 0;
    int lo = 0, hi = 0;  ///< the cells along it
    bool forward = true; ///< it is travelled from lo to hi
    int first = 0;       ///< its first cell in Way::cells
    double at = 0.0;     ///< the result: where in the strip it lies
};

/// The way of one connection.
struct Way {
    std::vector<int> cells;
    int start_dir = 0;  ///< the direction in which it leaves its first end…
    int end_dir = 0;    ///< …and in which it arrives
    std::vector<Run> runs;
};

/// A place where a way may begin or end.
struct Terminal {
    int cell = 0;
    int dir = 0;  ///< the direction of travel there
    int cost = 0;
};

/// Where the label of a connection goes.
struct LabelSpot {
    int run = -1;
    int lo = 0, hi = 0;  ///< the cells along the run it may use
    bool item = false;   ///< it keeps other lines away from itself in cell `lo`
};

/// What needs a place across a strip: a stretch of a line, as wide as its
/// label where it carries one, or a label that lines cross beside.
struct Item {
    int edge = 0;
    int run = -1;                     ///< -1 for a label
    int lo = 0, hi = 0;               ///< the cells along the strip
    int fat_lo = 0, fat_hi = -1;      ///< those of them where the label is
    double fat = 0.0;                 ///< half the size of the label
    double lead = 0.0, trail = 0.0;   ///< room it needs before and behind its middle
    double lowest = 0.0;              ///< as far to the low side of the strip as it can go
    double at = 0.0;                  ///< the result: its middle
};

/// What the search has to know of a cell. All of it is asked for at once, so
/// it lies in one place.
struct Cell {
    int frame = -1;            ///< the innermost frame
    int straight[2] = {0, 0};  ///< ways straight through, by axis
    int corner = 0;            ///< ways that turn there
    bool solid = false;        ///< a box
    bool title = false;        ///< the title band of a frame
};

/// How the search came to a cell in one direction.
struct Reached {
    int cost = 0;
    int from = -1;
    int search = 0;  ///< the one that was here last; negative when it is done with the place
    int goal = -1;   ///< the terminal that ends here, while the search runs
};

class Ortho {
public:
    explicit Ortho(const OrthoGraph& graph) : g_(graph) {}

    OrthoResult run() {
        cut_into_cells();
        find_ways();
        place_labels();
        collect_items();
        for (int axis = 0; axis < 2; ++axis)
            for (int s = 0; s < axis_[axis].strips(); ++s) pack(axis, s);
        settle();
        make_room_for_titles();
        return result();
    }

private:
    int cols() const { return axis_[0].strips(); }
    int rows() const { return axis_[1].strips(); }
    int cell(int col, int row) const { return row * cols() + col; }
    int col_of(int c) const { return c % cols(); }
    int row_of(int c) const { return c / cols(); }
    /// The place of a cell along a run on `axis`.
    int along(int c, int axis) const { return axis == 0 ? row_of(c) : col_of(c); }
    int cell_on(int axis, int strip, int k) const { return axis == 0 ? cell(strip, k) : cell(k, strip); }

    [[noreturn]] void refuse(const std::string& why) const {
        throw Error(cworks::validation_failed(g_.type + ": " + why));
    }

    Span span_of(const RectF& r) const {
        Span s;
        if (r.w <= 0.0 || r.h <= 0.0) return s;
        s.lo[0] = axis_[0].border(r.x) + 1;
        s.hi[0] = axis_[0].border(r.x + r.w);
        s.lo[1] = axis_[1].border(r.y) + 1;
        s.hi[1] = axis_[1].border(r.y + r.h);
        return s;
    }

    void cut_into_cells();
    std::vector<Terminal> terminals(const OrthoEnd& end, const OrthoEnd& other, bool start) const;
    bool encloses(int frame, const OrthoEnd& end) const;
    void allow_frames(const OrthoEdge& edge);
    bool find_way(int k);
    void record(int k, int sign);
    void find_ways();
    void place_labels();
    double for_marker(const Way& way, const Run& run, int p, bool before) const;
    LabelSpot best_spot(int k) const;
    void collect_items();
    int exit_of(const Way& way, int i, int step) const;
    int vote(int ea, int ia, int sa, int eb, int ib, int sb, int travel);
    int before(const Item& a, const Item& b, int axis);
    void pack(int axis, int s);
    /// The box, and its side, at which a stretch of a line ends.
    struct Dock {
        int box = -1;
        int side = 0;
    };
    Dock dock_of(const Item& item, int axis) const;
    void spread(int axis, int s);
    void settle();
    void make_room_for_titles();
    bool place_title(int f, RectF& place, double& missing) const;
    RectF rect_of(const Span& s) const;
    std::vector<Point> points_of(const Way& way) const;
    OrthoResult result() const;

    const OrthoGraph& g_;
    Axis axis_[2];
    std::vector<Span> box_span_;
    std::vector<Span> frame_span_;
    std::vector<Cell> cells_;
    std::vector<char> fence_[2];  ///< per cell: a frame's border between it and the next, by axis
    std::vector<int> cover_[2];   ///< per cell: runs on either axis
    std::vector<char> allowed_;   ///< per frame, for the edge looked at

    std::vector<Reached> reached_;  ///< per cell and direction, and the end of the search
    std::vector<int> left_[2];      ///< per strip: how far it is at least to a goal
    int search_ = 0;
    long long steps_ = 0;

    std::vector<Way> ways_;
    std::vector<LabelSpot> spots_;
    std::vector<std::vector<Item>> items_[2];
    std::vector<double> needed_[2];
};

void Ortho::cut_into_cells() {
    const auto add = [&](const RectF& r) {
        // Also true for what is not a number any more.
        for (const double end : {r.x, r.y, r.x + r.w, r.y + r.h})
            if (!(std::abs(end) <= kMaxExtent))
                refuse("the diagram is too large to be drawn: it is more than 10000000 px wide or high");
        if (r.w <= 0.0 || r.h <= 0.0) return;
        axis_[0].borders.insert(axis_[0].borders.end(), {r.x, r.x + r.w});
        axis_[1].borders.insert(axis_[1].borders.end(), {r.y, r.y + r.h});
    };
    for (const OrthoBox& box : g_.boxes) add(box.rect);
    for (const OrthoFrame& frame : g_.frames) {
        add(frame.rect);
        if (frame.rect.w > 0.0 && frame.title_band > 0.0)
            axis_[1].borders.push_back(frame.rect.y + frame.title_band);
    }
    axis_[0].prepare();
    axis_[1].prepare();
    const std::size_t count =
        static_cast<std::size_t>(cols()) * static_cast<std::size_t>(rows());
    if (count > kMaxCells)
        refuse("the diagram is too large to be drawn: the borders of its boxes cut it into " +
               std::to_string(count) + " cells, where " + std::to_string(kMaxCells) + " are the most");

    cells_.assign(count, {});
    for (int a = 0; a < 2; ++a) {
        cover_[a].assign(count, 0);
        fence_[a].assign(count, 0);
    }
    const auto each_cell = [&](const Span& s, auto&& visit) {
        for (int row = s.lo[1]; row <= s.hi[1]; ++row)
            for (int col = s.lo[0]; col <= s.hi[0]; ++col) visit(cell(col, row));
    };
    for (std::size_t f = 0; f < g_.frames.size(); ++f) {
        const OrthoFrame& frame = g_.frames[f];
        const Span span = span_of(frame.rect);
        frame_span_.push_back(span);
        each_cell(span, [&](int c) {
            at(cells_, c).frame = static_cast<int>(f);
            at(cells_, c).title = false;
        });
        for (int a = 0; a < 2 && !span.empty(); ++a)
            for (int k = span.lo[1 - a]; k <= span.hi[1 - a]; ++k) {
                if (span.lo[a] > 0) at(fence_[a], cell_on(a, span.lo[a] - 1, k)) = 1;
                at(fence_[a], cell_on(a, span.hi[a], k)) = 1;
            }
        if (frame.title_band <= 0.0 || span.empty()) continue;
        Span band = span;
        band.hi[1] = axis_[1].border(frame.rect.y + frame.title_band);
        each_cell(band, [&](int c) { at(cells_, c).title = true; });
    }
    for (const OrthoBox& box : g_.boxes) {
        const Span span = span_of(box.rect);
        box_span_.push_back(span);
        each_cell(span, [&](int c) { at(cells_, c).solid = true; });
        for (int a = 0; a < 2; ++a)
            for (int s = span.lo[a]; s <= span.hi[a]; ++s) at(axis_[a].covered, s) = 1;
    }
    allowed_.assign(g_.frames.size(), 0);
}

// --- Ways ------------------------------------------------------------------

/// Is `end` inside the frame?
bool Ortho::encloses(int frame, const OrthoEnd& end) const {
    int f = end.is_frame ? at(g_.frames, end.index).parent : at(g_.boxes, end.index).frame;
    for (; f >= 0; f = at(g_.frames, f).parent)
        if (f == frame) return true;
    return false;
}

/// The places where a way may leave `end` (or arrive there).
std::vector<Terminal> Ortho::terminals(const OrthoEnd& end, const OrthoEnd& other,
                                       bool start) const {
    std::vector<Terminal> found;
    const Span& span = end.is_frame ? at(frame_span_, end.index) : at(box_span_, end.index);
    if (span.empty()) return found;
    const bool inside = end.is_frame && encloses(end.index, other);
    const RectF& rect = end.is_frame ? at(g_.frames, end.index).rect : at(g_.boxes, end.index).rect;
    const bool beside = end.is_frame && end.beside >= 0;
    const RectF& aim = beside ? at(g_.boxes, end.beside).rect : rect;
    constexpr std::array<Side, 4> kSides{Side::Bottom, Side::Top, Side::Right, Side::Left};
    for (const Side side : kSides) {
        if (end.side && *end.side != side) continue;
        const int out = side == Side::Left ? kLeft
                        : side == Side::Right ? kRight
                        : side == Side::Top ? kUp : kDown;
        const int across = sideways(out) ? 0 : 1;  // the axis the side is a border of
        const int lengthwise = 1 - across;
        int next = ascending(out) ? span.hi[across] + 1 : span.lo[across] - 1;
        if (inside) next += ascending(out) ? -1 : 1;
        if (next < 0 || next >= axis_[across].strips()) continue;
        const double aim_at = lengthwise == 0 ? aim.x + aim.w / 2.0 : aim.y + aim.h / 2.0;
        // What a pixel away from there costs: more than the length it can save,
        // so that a line leaves in the middle unless that spares it a bend. On
        // a long side it is seen less, and at a frame there is no middle.
        constexpr double kLongSide = 240.0;
        const double size = lengthwise == 0 ? aim.w : aim.h;
        const double aside = end.is_frame && !beside ? 0.25 : 1.5 * std::min(1.0, kLongSide / std::max(size, 1.0));
        const Axis& axis = axis_[lengthwise];
        const double origin = axis.borders.front();
        // The strip the middle of the side lies in.
        const int central = std::clamp(axis.border(aim_at + 0.02), span.lo[lengthwise],
                                       span.hi[lengthwise]);
        for (int s = span.lo[lengthwise]; s <= span.hi[lengthwise]; ++s) {
            if (!end.is_frame && at(g_.boxes, end.index).centered && s != central) continue;
            const int c = across == 0 ? cell(next, s) : cell(s, next);
            if (at(cells_, c).solid || (at(cells_, c).title && sideways(out))) continue;
            const double off = std::abs(axis.middle[static_cast<std::size_t>(s)] + origin - aim_at);
            const int cost = s == central ? 0 : 6 + static_cast<int>(aside * off);
            const int away = inside ? opposite(out) : out;
            found.push_back({c, start ? away : opposite(away), cost});
        }
    }
    return found;
}

/// The frames the way of `edge` has any business in: those around its ends.
void Ortho::allow_frames(const OrthoEdge& edge) {
    std::fill(allowed_.begin(), allowed_.end(), static_cast<char>(0));
    for (const auto& [end, other] : {std::pair{&edge.from, &edge.to}, std::pair{&edge.to, &edge.from}}) {
        int f = end->is_frame ? at(g_.frames, end->index).parent : at(g_.boxes, end->index).frame;
        if (end->is_frame && encloses(end->index, *other)) at(allowed_, end->index) = 1;
        for (; f >= 0; f = at(g_.frames, f).parent) at(allowed_, f) = 1;
    }
}

bool Ortho::find_way(int k) {
    const OrthoEdge& edge = at(g_.edges, k);
    Way& way = at(ways_, k);
    way = {};
    const std::vector<Terminal> starts = terminals(edge.from, edge.to, true);
    const std::vector<Terminal> goals = terminals(edge.to, edge.from, false);
    if (starts.empty() || goals.empty()) return false;
    allow_frames(edge);

    // The distance that is left at least: to the rectangle around the goals.
    int lo[2] = {axis_[0].middle.back(), axis_[1].middle.back()};
    int hi[2] = {axis_[0].middle.front(), axis_[1].middle.front()};
    for (const Terminal& goal : goals) {
        const int m[2] = {at(axis_[0].middle, col_of(goal.cell)), at(axis_[1].middle, row_of(goal.cell))};
        for (int a = 0; a < 2; ++a) {
            lo[a] = std::min(lo[a], m[a]);
            hi[a] = std::max(hi[a], m[a]);
        }
    }
    // Where the search heads for the goal, this distance counts more than the
    // way so far.
    const int haste = steps_ < kPatientSteps ? 1 : kHaste;
    for (int a = 0; a < 2; ++a) {
        left_[a].clear();
        for (const int m : axis_[a].middle) left_[a].push_back(haste * std::max({0, lo[a] - m, m - hi[a]}));
    }

    const int finish = static_cast<int>(cells_.size()) * 4;
    reached_.resize(static_cast<std::size_t>(finish) + 1);
    for (std::size_t g = 0; g < goals.size(); ++g) {
        int& goal = at(reached_, goals[g].cell * 4 + goals[g].dir).goal;
        if (goal < 0 || goals[g].cost < goals[static_cast<std::size_t>(goal)].cost) goal = static_cast<int>(g);
    }
    ++search_;
    // The places to go on from: the lowest estimate first, and of those the
    // lowest place. Both in one number, which is quicker to compare.
    using Open = std::uint64_t;
    std::priority_queue<Open, std::vector<Open>, std::greater<>> open;
    const auto reach = [&](int state, int cost, int estimate, int from) {
        Reached& place = at(reached_, state);
        if (place.search == -search_) return;  // done with, in haste
        if (place.search == search_ && place.cost <= cost) return;
        place.search = search_;
        place.cost = cost;
        place.from = from;
        open.push(static_cast<Open>(static_cast<std::uint32_t>(estimate)) << 32 | static_cast<std::uint32_t>(state));
    };
    // What a cell costs that is entered in direction `dir`.
    const auto toll = [&](const Cell& c, int col, int row, int dir) {
        const int axis = sideways(dir) ? 1 : 0;
        int cost = haste > 1 ? 0
                             : c.straight[1 - axis] * kCrossing + c.corner * kCornerCrossing +
                                   c.straight[axis] * kCompany;
        if (at(axis_[axis].nominal, axis == 0 ? col : row) < 2.0 * kMargin) cost += kNarrowStrip;
        if (c.title) cost += kTitleCell;
        return cost;
    };
    const int across = cols(), down = rows();
    for (const Terminal& start : starts) {
        const int col = col_of(start.cell), row = row_of(start.cell);
        const int cost = start.cost + toll(at(cells_, start.cell), col, row, start.dir);
        reach(start.cell * 4 + start.dir, cost, cost + at(left_[0], col) + at(left_[1], row), -1);
    }
    int last = -1;
    while (!open.empty()) {
        const Open top = open.top();
        open.pop();
        const int state = static_cast<int>(top & 0xFFFFFFFFU), estimate = static_cast<int>(top >> 32);
        if (state == finish) {
            last = at(reached_, state).from;
            break;
        }
        Reached& place = at(reached_, state);
        const int cost = place.cost, c = state / 4, dir = state % 4;
        const int row = c / across, col = c - row * across;
        const int left = at(left_[0], col) + at(left_[1], row);
        if (place.search == -search_ || estimate != cost + left) continue;  // found a better way since
        if (haste > 1) place.search = -search_;
        if (++steps_ > kMaxSteps)
            throw Error(cworks::validation_failed(
                at_line(g_.type, edge.line,
                        "the diagram has too many connections to be drawn: with this one the search for "
                        "their ways takes more than " + std::to_string(kMaxSteps) + " steps")));
        if (place.goal >= 0) {
            const int whole = cost + goals[static_cast<std::size_t>(place.goal)].cost;
            reach(finish, whole, whole, state);
        }
        const Cell& here = at(cells_, c);
        if (!here.title) {
            const int turned = cost + kBend + (haste > 1 ? 0 : here.straight[sideways(dir) ? 1 : 0] * kCrossing / 2);
            reach(c * 4 + (dir + 1) % 4, turned, turned + left, state);
            reach(c * 4 + (dir + 3) % 4, turned, turned + left, state);
        }
        const int next_col = col + (dir == kRight ? 1 : dir == kLeft ? -1 : 0);
        const int next_row = row + (dir == kDown ? 1 : dir == kUp ? -1 : 0);
        if (next_col < 0 || next_row < 0 || next_col >= across || next_row >= down) continue;
        const int next = next_row * across + next_col;
        const Cell& there = at(cells_, next);
        if (there.solid || (there.title && sideways(dir))) continue;
        int step = sideways(dir) ? std::abs(at(axis_[0].middle, next_col) - at(axis_[0].middle, col))
                                 : std::abs(at(axis_[1].middle, next_row) - at(axis_[1].middle, row));
        if (there.frame >= 0 && !at(allowed_, there.frame))
            step = 2 * step + (there.frame != here.frame ? kForeignFrame : 0);
        const int on = cost + step + 1 + toll(there, next_col, next_row, dir);
        reach(next * 4 + dir, on, on + at(left_[0], next_col) + at(left_[1], next_row), state);
    }
    for (const Terminal& goal : goals) at(reached_, goal.cell * 4 + goal.dir).goal = -1;
    if (last < 0) return false;

    std::vector<int> states_taken;
    for (int state = last; state >= 0; state = at(reached_, state).from) states_taken.push_back(state);
    std::reverse(states_taken.begin(), states_taken.end());
    way.start_dir = states_taken.front() % 4;
    way.end_dir = states_taken.back() % 4;
    int current = -1;
    for (const int state : states_taken) {
        const int c = state / 4, dir = state % 4;
        if (way.cells.empty() || way.cells.back() != c) way.cells.push_back(c);
        const int axis = sideways(dir) ? 1 : 0;
        if (dir != current) {
            Run run;
            run.axis = axis;
            run.strip = axis == 0 ? col_of(c) : row_of(c);
            run.lo = run.hi = along(c, axis);
            run.forward = ascending(dir);
            run.first = static_cast<int>(way.cells.size()) - 1;
            way.runs.push_back(run);
            current = dir;
        }
        Run& run = way.runs.back();
        run.lo = std::min(run.lo, along(c, axis));
        run.hi = std::max(run.hi, along(c, axis));
    }
    return true;
}

/// Enter way `k` into the cells it passes, or take it out of them.
void Ortho::record(int k, int sign) {
    const Way& way = at(ways_, k);
    std::vector<int> runs_in(way.cells.size(), 0);
    std::vector<int> axis_in(way.cells.size(), 0);
    for (const Run& run : way.runs)
        for (int i = run.first; i <= run.first + run.hi - run.lo; ++i) {
            ++at(runs_in, i);
            at(axis_in, i) = run.axis;
            at(cover_[run.axis], at(way.cells, i)) += sign;
        }
    for (std::size_t i = 0; i < way.cells.size(); ++i) {
        const int c = way.cells[i];
        if (runs_in[i] == 1) at(cells_, c).straight[axis_in[i]] += sign;
        else at(cells_, c).corner += sign;
    }
}

void Ortho::find_ways() {
    const int count = static_cast<int>(g_.edges.size());
    ways_.resize(g_.edges.size());
    // The short ones first: they have the least choice.
    const auto middle_of = [&](const OrthoEnd& end) {
        const RectF& r = end.is_frame ? at(g_.frames, end.index).rect : at(g_.boxes, end.index).rect;
        return Point{r.x + r.w / 2.0, r.y + r.h / 2.0};
    };
    std::vector<std::pair<double, int>> order;
    for (int k = 0; k < count; ++k) {
        const Point p = middle_of(at(g_.edges, k).from), q = middle_of(at(g_.edges, k).to);
        order.push_back({std::abs(p.x - q.x) + std::abs(p.y - q.y), k});
    }
    std::sort(order.begin(), order.end());
    for (const auto& entry : order)
        if (find_way(entry.second)) record(entry.second, 1);
    // Now that every way is known, each can look for a better one.
    for (int pass = 0; pass < 2 && count > 1 && steps_ < kRefineSteps; ++pass)
        for (const auto& entry : order) {
            if (at(ways_, entry.second).runs.empty()) continue;
            record(entry.second, -1);
            find_way(entry.second);
            record(entry.second, 1);
        }
}

// --- Labels ----------------------------------------------------------------

/// What the line `run` of `way` still has to have of kMarker before strip `p`,
/// or behind it, for a label in `p`: nothing beyond a corner, where the line
/// goes on, and less where the strips up to its end have some of it already.
double Ortho::for_marker(const Way& way, const Run& run, int p, bool before) const {
    const std::size_t r = static_cast<std::size_t>(&run - way.runs.data());
    if (before == run.forward ? r > 0 : r + 1 < way.runs.size()) return 0.0;
    const std::vector<double>& nominal = axis_[1 - run.axis].nominal;
    double left = kMarker;
    for (int i = p + (before ? -1 : 1); i >= run.lo && i <= run.hi && left > 0.0; i += before ? -1 : 1)
        left -= at(nominal, i);
    return std::max(0.0, left);
}

LabelSpot Ortho::best_spot(int k) const {
    const Way& way = at(ways_, k);
    const DagNodeSize label = at(g_.edges, k).label;
    LabelSpot best;
    if (way.runs.empty() || label.w <= 0.0 || label.h <= 0.0) return best;
    // How far along the way each cell is.
    std::vector<double> distance(way.cells.size(), 0.0);
    for (std::size_t i = 1; i < way.cells.size(); ++i)
        distance[i] = distance[i - 1] +
                      std::abs(at(axis_[0].middle, col_of(way.cells[i])) - at(axis_[0].middle, col_of(way.cells[i - 1]))) +
                      std::abs(at(axis_[1].middle, row_of(way.cells[i])) - at(axis_[1].middle, row_of(way.cells[i - 1])));
    double best_score = 0.0;
    const auto offer = [&](const LabelSpot& spot, double score) {
        if (best.run >= 0 && score >= best_score) return;
        best = spot;
        best_score = score;
    };
    for (std::size_t r = 0; r < way.runs.size(); ++r) {
        const Run& run = way.runs[r];
        const Axis& lengthwise = axis_[1 - run.axis];
        const double length = run.axis == 1 ? label.w : label.h;
        const double thickness = run.axis == 1 ? label.h : label.w;
        const bool corner_first = r > 0, corner_last = r + 1 < way.runs.size();
        const bool corner_lo = run.forward ? corner_first : corner_last;
        const bool corner_hi = run.forward ? corner_last : corner_first;
        const auto lead = [&](int p) { return for_marker(way, run, p, true) + kLabelGap; };
        const auto trail = [&](int q) { return for_marker(way, run, q, false) + kLabelGap; };
        const auto corners = [&](int p) {
            return static_cast<int>(p == run.lo && corner_lo) + static_cast<int>(p == run.hi && corner_hi);
        };
        const auto strangers = [&](int p) {
            return at(cover_[1 - run.axis], cell_on(run.axis, run.strip, p)) - corners(p);
        };
        const double widened =
            std::max(0.0, thickness + 2.0 * kLabelGap - at(axis_[run.axis].nominal, run.strip));
        const auto off_middle = [&](int p, int q) {
            const auto along_way = [&](int p_) {
                return at(distance, run.first + (run.forward ? p_ - run.lo : run.hi - p_));
            };
            return std::abs((along_way(p) + along_way(q)) / 2.0 - distance.back() / 2.0) / 8.0;
        };
        const double base = 3.0 * widened + (run.axis == 0 ? 12.0 : 0.0);
        for (int p = run.lo; p <= run.hi; ++p) {
            if (strangers(p) > 0) {
                const double need = length + lead(p) + trail(p) + strangers(p) * kTrack;
                offer({static_cast<int>(r), p, p, true},
                      base + 3.0 * std::max(0.0, need - at(lengthwise.nominal, p)) +
                          25.0 * strangers(p) + 10.0 + off_middle(p, p));
                continue;
            }
            // As far as nothing crosses, neither a line nor the border of a frame.
            int q = p;
            while (q < run.hi && strangers(q + 1) == 0 &&
                   !at(fence_[1 - run.axis], cell_on(run.axis, run.strip, q)))
                ++q;
            double room = 0.0, beside_title = 0.0;
            bool open = false;
            for (int i = p; i <= q; ++i) {
                if (at(cells_, cell_on(run.axis, run.strip, i)).title) beside_title = 40.0;
                if (corners(i) == 0) {
                    room += at(lengthwise.nominal, i);
                    open = true;
                } else if (corners(i) == 1) {
                    room += kMargin;
                }
            }
            if (open) {
                offer({static_cast<int>(r), p, q, false},
                      base + beside_title + 3.0 * std::max(0.0, length + lead(p) + trail(q) - room) +
                          off_middle(p, q));
            } else {
                for (int i = p; i <= q; ++i)
                    offer({static_cast<int>(r), i, i, true},
                          base + beside_title + 10.0 + off_middle(i, i) +
                              3.0 * std::max(0.0, length + 2.0 * kLabelGap + corners(i) * kMargin -
                                                      at(lengthwise.nominal, i)));
            }
            p = q;
        }
    }
    return best;
}

/// Ask for the width `more` than the strips lo..hi have, in the one of them
/// that can best be widened: beside the boxes rather than under one.
void widen(Axis& axis, int lo, int hi, double more, const std::vector<char>& usable) {
    int best = -1;
    for (int s = lo; s <= hi; ++s) {
        if (!usable.empty() && !at(usable, s - lo)) continue;
        if (best < 0 || at(axis.covered, s) < at(axis.covered, best) ||
            (at(axis.covered, s) == at(axis.covered, best) &&
             at(axis.nominal, s) > at(axis.nominal, best)))
            best = s;
    }
    if (best >= 0) at(axis.least, best) = std::max(at(axis.least, best), at(axis.nominal, best) + more);
}

void Ortho::place_labels() {
    spots_.resize(ways_.size());
    for (int k = 0; k < static_cast<int>(ways_.size()); ++k) {
        const Way& way = at(ways_, k);
        if (way.runs.empty()) continue;
        if (way.runs.size() == 1) {
            // Straight from one end to the other: long enough to be seen.
            const Run& run = way.runs.front();
            Axis& lengthwise = axis_[1 - run.axis];
            double room = 0.0;
            for (int i = run.lo; i <= run.hi; ++i) room += at(lengthwise.nominal, i);
            if (room < kShortest) widen(lengthwise, run.lo, run.hi, kShortest - room, {});
        }
        const LabelSpot spot = best_spot(k);
        at(spots_, k) = spot;
        if (spot.run < 0 || spot.item) continue;
        // Nothing crosses the line here, so it only has to be long enough.
        const Run& run = at(way.runs, spot.run);
        const bool corner_first = spot.run > 0;
        const bool corner_last = spot.run + 1 < static_cast<int>(way.runs.size());
        const bool corner_lo = run.forward ? corner_first : corner_last;
        const bool corner_hi = run.forward ? corner_last : corner_first;
        Axis& lengthwise = axis_[1 - run.axis];
        double room = 0.0;
        std::vector<char> usable;
        for (int i = spot.lo; i <= spot.hi; ++i) {
            const bool corner = (i == run.lo && corner_lo) || (i == run.hi && corner_hi);
            usable.push_back(corner ? 0 : 1);
            room += corner ? kMargin : at(lengthwise.nominal, i);
        }
        const double need = (run.axis == 1 ? at(g_.edges, k).label.w : at(g_.edges, k).label.h) +
                            for_marker(way, run, spot.lo, true) + for_marker(way, run, spot.hi, false) +
                            2.0 * kLabelGap;
        if (room < need) widen(lengthwise, spot.lo, spot.hi, need - room, usable);
    }
}

// --- Tracks ----------------------------------------------------------------

void Ortho::collect_items() {
    for (int a = 0; a < 2; ++a) {
        items_[a].resize(static_cast<std::size_t>(axis_[a].strips()));
        needed_[a].assign(static_cast<std::size_t>(axis_[a].strips()), 0.0);
    }
    for (int k = 0; k < static_cast<int>(ways_.size()); ++k) {
        const Way& way = at(ways_, k);
        const LabelSpot& spot = at(spots_, k);
        const DagNodeSize label = at(g_.edges, k).label;
        for (int r = 0; r < static_cast<int>(way.runs.size()); ++r) {
            const Run& run = at(way.runs, r);
            Item item;
            item.edge = k;
            item.run = r;
            item.lo = run.lo;
            item.hi = run.hi;
            item.lead = item.trail = kMargin;
            if (spot.run == r) {
                item.fat = (run.axis == 1 ? label.h : label.w) / 2.0;
                item.fat_lo = spot.lo;
                item.fat_hi = spot.hi;
                item.lead = item.trail = std::max(kMargin, item.fat + kLabelGap);
            }
            at(items_[run.axis], run.strip).push_back(item);
            if (spot.run != r || !spot.item) continue;
            // Lines cross here, so the label needs a place among them.
            Item own;
            own.edge = k;
            own.lo = own.hi = own.fat_lo = own.fat_hi = run.strip;
            own.fat = (run.axis == 1 ? label.w : label.h) / 2.0;
            own.lead = own.fat + kLabelGap + for_marker(way, run, spot.lo, true);
            own.trail = own.fat + kLabelGap + for_marker(way, run, spot.lo, false);
            at(items_[1 - run.axis], spot.lo).push_back(own);
        }
    }
}

/// The direction in which a way leaves its i-th cell when it is followed
/// forwards (step 1) or backwards (step -1); at its ends, into the box there.
int Ortho::exit_of(const Way& way, int i, int step) const {
    const int next = i + step;
    if (next < 0) return opposite(way.start_dir);
    if (next >= static_cast<int>(way.cells.size())) return way.end_dir;
    const int here = at(way.cells, i), there = at(way.cells, next);
    if (row_of(here) == row_of(there)) return col_of(there) > col_of(here) ? kRight : kLeft;
    return row_of(there) > row_of(here) ? kDown : kUp;
}

/// Follow two ways that run side by side from a common cell until they part.
/// Which of them has to be on the left, seen in the direction of travel, so
/// that they part without crossing: -1 the first, 1 the second, 0 either.
int Ortho::vote(int ea, int ia, int sa, int eb, int ib, int sb, int travel) {
    const Way& a = at(ways_, ea);
    const Way& b = at(ways_, eb);
    const auto rank = [](int exit, int heading) {
        const int turn = (exit - heading + 4) % 4;
        return turn == 3 ? 0 : turn == 0 ? 1 : turn == 1 ? 2 : -1;
    };
    while (steps_ < kMaxSteps) {
        ++steps_;
        const int xa = exit_of(a, ia, sa), xb = exit_of(b, ib, sb);
        const int na = ia + sa, nb = ib + sb;
        const bool more = na >= 0 && nb >= 0 && na < static_cast<int>(a.cells.size()) &&
                          nb < static_cast<int>(b.cells.size());
        if (more && at(a.cells, na) == at(b.cells, nb)) {
            ia = na;
            ib = nb;
            travel = xa;
            continue;
        }
        const int ra = rank(xa, travel), rb = rank(xb, travel);
        return ra < 0 || rb < 0 || ra == rb ? 0 : ra < rb ? -1 : 1;
    }
    return 0;
}

/// Which of two items in a strip should come first, so that the lines do not
/// cross where they need not: -1 `a`, 1 `b`, 0 either; -2 and 2 where it is
/// not a matter of taste.
int Ortho::before(const Item& a, const Item& b, int axis) {
    if (a.run < 0 && b.run < 0) return 0;
    if (a.run < 0 || b.run < 0) {
        // A label and a line: only the line's own corners matter. A label on
        // the stretch that leaves a corner cannot be on its other side.
        const Item& label = a.run < 0 ? a : b;
        const Item& line = a.run < 0 ? b : a;
        if (label.edge != line.edge) return 0;
        const int carrier = at(spots_, label.edge).run;
        const Way& way = at(ways_, label.edge);
        if (std::abs(carrier - line.run) != 1) return 0;
        const Run& run = at(way.runs, carrier);
        // The corner is where the carrier begins (the line comes before it) or ends.
        const bool at_low_end = (line.run < carrier) == run.forward;
        const bool label_first = !at_low_end;
        return (label_first == (a.run < 0)) ? -2 : 2;
    }
    if (a.edge == b.edge) return 0;
    const bool swapped = a.edge > b.edge;
    const Item& first = swapped ? b : a;
    const Item& second = swapped ? a : b;
    const Run& u = at(at(ways_, first.edge).runs, first.run);
    const Run& v = at(at(ways_, second.edge).runs, second.run);
    const int lo = std::max(u.lo, v.lo), hi = std::min(u.hi, v.hi);
    // On which side is the left of someone who goes up (down) a column, or
    // left (right) along a row? For the way towards the low end it is the low
    // side in a column, the high side in a row.
    const auto look = [&](bool towards_low) {
        const int k = towards_low ? lo : hi;
        const int iu = u.first + (u.forward ? k - u.lo : u.hi - k);
        const int iv = v.first + (v.forward ? k - v.lo : v.hi - k);
        const int travel = axis == 0 ? (towards_low ? kUp : kDown) : (towards_low ? kLeft : kRight);
        const int left = vote(first.edge, iu, u.forward == towards_low ? -1 : 1, second.edge, iv,
                              v.forward == towards_low ? -1 : 1, travel);
        const bool left_is_low = (axis == 0) == towards_low;
        return left_is_low ? left : -left;
    };
    const int low = look(true), high = look(false);
    int order = low != 0 ? low : high;
    // They cross once whatever is done: then on the way to where the first of
    // them goes, and nowhere before.
    if (low != 0 && high != 0 && low != high) order = u.forward ? high : low;
    if (order == 0) {
        // The same way from one end to the other: side by side in the order of
        // the source, the first on the left as it goes.
        const bool left_is_low = (axis == 0) != u.forward;
        order = left_is_low ? -1 : 1;
    }
    return swapped ? -order : order;
}

/// The least distance between the middles of two items that lie in the same
/// cells; negative when they do not.
double apart(const Item& a, const Item& b) {
    const int lo = std::max(a.lo, b.lo), hi = std::min(a.hi, b.hi);
    if (lo > hi) return -1.0;
    const bool fat_a = std::max(a.fat_lo, lo) <= std::min(a.fat_hi, hi);
    const bool fat_b = std::max(b.fat_lo, lo) <= std::min(b.fat_hi, hi);
    double need = a.run < 0 || b.run < 0 ? 0.0 : kTrack;
    if (fat_a) need = std::max(need, a.fat + kLabelGap);
    if (fat_b) need = std::max(need, b.fat + kLabelGap);
    if (fat_a && fat_b && std::max(a.fat_lo, b.fat_lo) <= std::min(a.fat_hi, b.fat_hi))
        need = std::max(need, a.fat + b.fat + kLabelGap);
    return need;
}

/// Give every item of a strip its place across it.
void Ortho::pack(int axis, int s) {
    std::vector<Item>& items = at(items_[axis], s);
    const std::size_t n = items.size();
    if (n == 0) return;
    // How many of the items still to be placed should come before each. What
    // before() says of two of them takes one byte, for there can be millions
    // of pairs; `order_of(i, j)` is for i < j.
    std::vector<int> soft(n, 0), hard(n, 0);
    std::vector<signed char> orders(n * (n - 1) / 2);
    const auto order_of = [&](std::size_t i, std::size_t j) -> signed char& {
        return orders[j * (j - 1) / 2 + i];
    };
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = i + 1; j < n; ++j) {
            if (apart(items[i], items[j]) < 0.0) continue;
            const int order = before(items[i], items[j], axis);
            if (order == 0) continue;
            order_of(i, j) = static_cast<signed char>(order);
            ++(order == 2 || order == -2 ? hard : soft)[order < 0 ? j : i];
        }
    std::vector<Item> placed;
    std::vector<char> done(n, 0);
    for (std::size_t round = 0; round < n; ++round) {
        std::size_t best = n;
        for (std::size_t i = 0; i < n; ++i) {
            if (done[i]) continue;
            if (best == n || std::pair(hard[i], soft[i]) < std::pair(hard[best], soft[best])) best = i;
            if (hard[best] == 0 && soft[best] == 0) break;
        }
        done[best] = 1;
        for (std::size_t i = 0; i < n; ++i) {
            if (i == best) continue;
            const int order = i < best ? -order_of(i, best) : order_of(best, i);
            if (order < 0) --(order == -2 ? hard : soft)[i];
        }
        placed.push_back(items[best]);
    }
    items = std::move(placed);
    double needed = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        items[i].lowest = items[i].lead;
        for (std::size_t j = 0; j < i; ++j)
            if (const double gap = apart(items[j], items[i]); gap >= 0.0)
                items[i].lowest = std::max(items[i].lowest, items[j].lowest + gap);
        needed = std::max(needed, items[i].lowest + items[i].trail);
    }
    at(needed_[axis], s) = needed;
}

/// The box beside which a stretch begins or ends: the smaller one if it goes
/// straight from one to another, because there the eye sees the middle.
Ortho::Dock Ortho::dock_of(const Item& item, int axis) const {
    Dock best;
    if (item.run < 0) return best;
    const Way& way = at(ways_, item.edge);
    const OrthoEdge& edge = at(g_.edges, item.edge);
    double least = 0.0;
    const auto offer = [&](const OrthoEnd& end, int side) {
        const int box = end.is_frame ? end.beside : end.index;
        if (box < 0) return;
        const RectF& rect = at(g_.boxes, box).rect;
        const double size = axis == 0 ? rect.w : rect.h;
        if (best.box >= 0 && size >= least) return;
        best = {box, side};
        least = size;
    };
    if (item.run == 0) offer(edge.from, way.start_dir);
    if (item.run + 1 == static_cast<int>(way.runs.size())) offer(edge.to, opposite(way.end_dir));
    return best;
}

/// Give the items of a strip their final places. A line that ends at a box
/// meets it in the middle of its side, several of them stand evenly around
/// it, as far as there is room; everything else goes half way between as far
/// to one side as it can go and as far to the other.
void Ortho::spread(int axis, int s) {
    std::vector<Item>& items = at(items_[axis], s);
    const Axis& strips = axis_[axis];
    const double origin = at(strips.start, s), width = at(strips.start, s + 1) - origin;
    std::vector<double> highest(items.size());
    for (std::size_t i = items.size(); i-- > 0;) {
        highest[i] = width - items[i].trail;
        for (std::size_t j = i + 1; j < items.size(); ++j)
            if (const double gap = apart(items[i], items[j]); gap >= 0.0)
                highest[i] = std::min(highest[i], highest[j] - gap);
    }
    std::vector<Dock> docks;
    std::map<std::pair<int, int>, int> total, seen;
    for (const Item& item : items) {
        docks.push_back(dock_of(item, axis));
        if (docks.back().box >= 0) ++total[{docks.back().box, docks.back().side}];
    }
    for (std::size_t i = 0; i < items.size(); ++i) {
        Item& item = items[i];
        double place = (item.lowest + highest[i]) / 2.0;
        if (const Dock& dock = docks[i]; dock.box >= 0) {
            const std::pair<int, int> side{dock.box, dock.side};
            const Span& box = at(box_span_, dock.box);
            const double middle = (at(strips.start, box.lo[axis]) + at(strips.start, box.hi[axis] + 1)) / 2.0;
            const double rank = seen[side]++ - (total[side] - 1) / 2.0;
            place = std::clamp(middle + rank * kTrack - origin, item.lowest, std::max(item.lowest, highest[i]));
        }
        // Those before it leave it room up to `highest`, whatever they chose.
        for (std::size_t j = 0; j < i; ++j)
            if (const double gap = apart(items[j], item); gap >= 0.0)
                place = std::max(place, items[j].at - origin + gap);
        item.at = origin + place;
        if (item.run >= 0) at(at(ways_, item.edge).runs, item.run).at = item.at;
    }
}

/// The final width of every strip, and with it the place of every item.
void Ortho::settle() {
    for (int a = 0; a < 2; ++a) {
        Axis& axis = axis_[a];
        axis.start.assign(1, 0.0);
        for (int s = 0; s < axis.strips(); ++s)
            axis.start.push_back(axis.start.back() + std::max(at(axis.least, s), at(needed_[a], s)));
        for (int s = 0; s < axis.strips(); ++s) spread(a, s);
    }
}

// --- Titles and the result -------------------------------------------------

RectF Ortho::rect_of(const Span& s) const {
    if (s.empty()) return {};
    const double x = at(axis_[0].start, s.lo[0]), y = at(axis_[1].start, s.lo[1]);
    return {x, y, at(axis_[0].start, s.hi[0] + 1) - x, at(axis_[1].start, s.hi[1] + 1) - y};
}

/// The place of frame `f`'s title beside the lines that cross its band. When
/// there is none, `missing` is what the stretch behind the last line lacks.
bool Ortho::place_title(int f, RectF& place, double& missing) const {
    const OrthoFrame& frame = at(g_.frames, f);
    const Span& span = at(frame_span_, f);
    place = {};
    if (span.empty() || frame.title.w <= 0.0) return true;
    const RectF rect = rect_of(span);
    const int last_row = axis_[1].border(frame.rect.y + frame.title_band);
    const double height = at(axis_[1].start, last_row + 1) - rect.y;
    std::vector<Stretch> lines;
    double behind = rect.x;
    for (int s = span.lo[0]; s <= span.hi[0]; ++s)
        for (const Item& item : at(items_[0], s)) {
            if (item.run < 0 || item.lo > last_row || item.hi < span.lo[1]) continue;
            const bool label = item.fat_lo <= std::min(item.fat_hi, last_row) && item.fat_hi >= span.lo[1];
            const double half = label ? item.fat : 0.0;
            lines.push_back({item.at - half, item.at + half});
            behind = std::max(behind, item.at + half + kBesideTitle);
        }
    const TitleSpot spot = detail::place_title({frame.title.w}, lines, rect.x, rect.x + rect.w);
    place = {spot.at, rect.y, frame.title.w, height};
    missing = behind + frame.title.w - (rect.x + rect.w);
    return !spot.crossed;
}

/// Widen the frames whose title has no place beside the lines that enter
/// there. What is added on the right of the last line may move that line by
/// half of it, so twice as much is asked for. Then the title has its place, and
/// no line has to be interrupted for one: what other frames ask for moves the
/// right border of this one at least as far as any line in it.
void Ortho::make_room_for_titles() {
    constexpr int kRounds = 8;
    for (int round = 0; round < kRounds; ++round) {
        bool changed = false;
        for (int f = 0; f < static_cast<int>(g_.frames.size()); ++f) {
            RectF place;
            double missing = 0.0;
            if (place_title(f, place, missing)) continue;
            const int s = at(frame_span_, f).hi[0];
            Axis& axis = axis_[0];
            at(axis.least, s) = std::max(at(axis.least, s),
                                         at(axis.start, s + 1) - at(axis.start, s) +
                                             (at(items_[0], s).empty() ? missing : 2.0 * missing));
            changed = true;
        }
        if (!changed) return;
        settle();
    }
}

std::vector<Point> Ortho::points_of(const Way& way) const {
    std::vector<Point> points;
    if (way.runs.empty()) return points;
    // Where the way meets the border of its first and its last cell.
    const auto border = [&](int c, int dir, bool entering) {
        const int axis = sideways(dir) ? 0 : 1;
        const int strip = axis == 0 ? col_of(c) : row_of(c);
        return at(axis_[axis].start, ascending(dir) == entering ? strip : strip + 1);
    };
    const auto on = [](const Run& run, double lengthwise) {
        return run.axis == 0 ? Point{run.at, lengthwise} : Point{lengthwise, run.at};
    };
    points.push_back(on(way.runs.front(), border(way.cells.front(), way.start_dir, true)));
    for (std::size_t r = 0; r + 1 < way.runs.size(); ++r)
        points.push_back(on(way.runs[r], way.runs[r + 1].at));
    points.push_back(on(way.runs.back(), border(way.cells.back(), way.end_dir, false)));
    return points;
}

OrthoResult Ortho::result() const {
    OrthoResult out;
    for (const Span& span : box_span_) out.boxes.push_back(rect_of(span));
    for (int f = 0; f < static_cast<int>(frame_span_.size()); ++f) {
        out.frames.push_back(rect_of(at(frame_span_, f)));
        RectF place;
        double missing = 0.0;
        (void)place_title(f, place, missing);
        out.titles.push_back(place);
    }
    for (int k = 0; k < static_cast<int>(ways_.size()); ++k) {
        const Way& way = at(ways_, k);
        out.routes.push_back(points_of(way));
        const LabelSpot& spot = at(spots_, k);
        if (spot.run < 0) {
            out.label_rects.push_back({});
            continue;
        }
        const Run& run = at(way.runs, spot.run);
        const DagNodeSize label = at(g_.edges, k).label;
        const Axis& lengthwise = axis_[1 - run.axis];
        double middle = 0.0;
        if (spot.item) {
            for (const Item& item : at(items_[1 - run.axis], spot.lo))
                if (item.run < 0 && item.edge == k) middle = item.at;
        } else {
            // Between the corners, or the ends, of the stretch.
            const std::vector<Point>& points = out.routes.back();
            const Point p = at(points, spot.run), q = at(points, spot.run + 1);
            const double a = run.axis == 0 ? p.y : p.x, b = run.axis == 0 ? q.y : q.x;
            double lo = std::max(std::min(a, b), at(lengthwise.start, spot.lo));
            double hi = std::min(std::max(a, b), at(lengthwise.start, spot.hi + 1));
            const bool ends_low = (run.forward ? spot.run == 0
                                               : spot.run + 1 == static_cast<int>(way.runs.size()));
            const bool ends_high = (run.forward ? spot.run + 1 == static_cast<int>(way.runs.size())
                                                : spot.run == 0);
            if (ends_low) lo = std::max(lo, std::min(a, b) + kMarker);
            if (ends_high) hi = std::min(hi, std::max(a, b) - kMarker);
            middle = (lo + hi) / 2.0;
        }
        const Point center = run.axis == 0 ? Point{run.at, middle} : Point{middle, run.at};
        out.label_rects.push_back({center.x - label.w / 2.0, center.y - label.h / 2.0, label.w, label.h});
    }
    out.width = axis_[0].start.back();
    out.height = axis_[1].start.back();
    return out;
}

} // namespace

OrthoResult layout_ortho(const OrthoGraph& graph) {
    if (graph.boxes.empty() && graph.frames.empty()) return {};
    return Ortho(graph).run();
}

namespace {

/// Where a line from `from` through `toward` first meets the closed polygon.
std::optional<Point> first_meeting(Point from, Point toward, const std::vector<Point>& outline) {
    const double dx = toward.x - from.x, dy = toward.y - from.y;
    double nearest = 0.0;
    bool found = false;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Point a = outline[i], b = outline[(i + 1) % outline.size()];
        const double ex = b.x - a.x, ey = b.y - a.y;
        const double cross = dx * ey - dy * ex;
        if (std::abs(cross) < 1e-9) continue;
        const double t = ((a.x - from.x) * ey - (a.y - from.y) * ex) / cross;
        const double u = ((a.x - from.x) * dy - (a.y - from.y) * dx) / cross;
        if (t < -1e-6 || u < -1e-9 || u > 1.0 + 1e-9 || (found && t >= nearest)) continue;
        nearest = t;
        found = true;
    }
    if (!found) return std::nullopt;
    // Exactly level or upright where the line is.
    return Point{dx == 0.0 ? from.x : from.x + nearest * dx, dy == 0.0 ? from.y : from.y + nearest * dy};
}

/// Do two pieces of lines cross or touch?
bool pieces_meet(Point a, Point b, Point c, Point d) {
    if (std::max(a.x, b.x) < std::min(c.x, d.x) || std::max(c.x, d.x) < std::min(a.x, b.x) ||
        std::max(a.y, b.y) < std::min(c.y, d.y) || std::max(c.y, d.y) < std::min(a.y, b.y))
        return false;
    const auto side = [](Point p, Point q, Point r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
    return side(a, b, c) * side(a, b, d) <= 0.0 && side(c, d, a) * side(c, d, b) <= 0.0;
}

/// How a line comes in to a shape. `far` counts from the middle of the shape
/// towards where the line comes from, `off` away from its axis, to either side.
struct Approach {
    Approach(const std::vector<Point>& route, const ShapeEnd& end) : shape(&end) {
        tip = end.at_front ? route.front() : route.back();
        const Point before = end.at_front ? route[1] : route[route.size() - 2];
        upright = tip.x == before.x;
        ahead = upright ? (tip.y >= before.y ? 1.0 : -1.0) : (tip.x >= before.x ? 1.0 : -1.0);
        for (const Point p : end.outline) {
            reach = std::max(reach, std::abs(far_of(p)));
            breadth = std::max(breadth, std::abs(off_of(p)));
        }
        box = far_of(tip);
        off = off_of(tip);
        // The lines of each side of a shape keep to the sector between its
        // middle and its corners, so that those of two sides cannot meet.
        // `corner` is how far aside the outline leaves the sector; up to
        // `inner` a line goes on straight. That is half of it, or more where
        // the shape begins at once, but not so close to the corner that it
        // meets the lines of the next side.
        constexpr double kDeep = kMargin - 2.0, kApart = 4.0;
        const auto sector = [&](double hand) {
            double corner = 0.0, broad = 0.0;
            if (const auto diagonal = first_meeting(point(reach, hand * breadth), end.center, end.outline))
                corner = std::abs(off_of(*diagonal));
            if (const auto level = first_meeting(point(reach - kDeep, hand * (breadth + 1.0)),
                                                 point(reach - kDeep, hand * breadth), end.outline))
                broad = hand * off_of(*level);
            const double inner = std::max(corner / 2.0, std::min({broad, breadth - kDeep, corner - kApart}));
            return std::pair(corner, inner);
        };
        const auto [low_corner, low_inner] = sector(-1.0);
        const auto [high_corner, high_inner] = sector(1.0);
        low = -std::max(low_inner, low_corner - 1.0);
        high = std::max(high_inner, high_corner - 1.0);
        // The farther out a line comes in, the farther out it arrives.
        const double corner = off < 0.0 ? low_corner : high_corner, inner = off < 0.0 ? low_inner : high_inner;
        const double aside = std::abs(off);
        arrives = aside <= inner ? off : std::copysign(corner - (corner - inner) * inner / aside, off);
    }

    double far_of(Point p) const { return -ahead * (upright ? p.y - shape->center.y : p.x - shape->center.x); }
    double off_of(Point p) const { return upright ? p.x - shape->center.x : p.y - shape->center.y; }
    Point point(double far, double aside) const {
        const Point c = shape->center;
        return upright ? Point{c.x + aside, c.y - ahead * far} : Point{c.x - ahead * far, c.y + aside};
    }
    /// On the line itself, to the last digit: what is level stays level.
    Point in_line(double far) const {
        const Point p = point(far, off);
        return upright ? Point{tip.x, p.y} : Point{p.x, tip.y};
    }
    /// The side of the shape it comes to: 0 to 3.
    int side() const { return (upright ? 2 : 0) + (ahead > 0.0 ? 1 : 0); }

    std::optional<Point> hit(double at) const {
        const double start = std::max(reach, box) + 1.0;
        return first_meeting(point(start, at), point(start - 1.0, at), shape->outline);
    }

    /// Where a line that comes from as far as `from` turns towards the shape,
    /// to meet it at `aimed`. Just before it, but early enough that the bend
    /// stays clear of the line beside it, and that the arrowhead does not cover
    /// all of the last piece: if need be up to kInFront before the box, where
    /// nothing else passes (kMargin). It turns behind one of the `labels` that
    /// stands beside it, though, where the slanted piece would run into the
    /// space around the text and be interrupted there.
    Point turn(double from, Point aimed, const std::vector<RectF>& labels) const {
        constexpr double kBefore = 24.0, kInFront = kMargin - 4.0, kSlant = 21.0, kGap = 3.5;
        const double stop = std::max(reach, breadth > 0.0 ? std::abs(off) * reach / breadth : 0.0) + kBefore;
        const double late = std::min({from, box, stop});
        double far = std::min({from, stop, std::max(box, std::min(box + kInFront, far_of(aimed) + kSlant))});
        for (const RectF& label : labels) {
            const Point bend = in_line(far);
            const auto [x0, x1] = std::minmax(bend.x, aimed.x);
            const auto [y0, y1] = std::minmax(bend.y, aimed.y);
            if (x1 < label.x - kGap || x0 > label.x + label.w + kGap || y1 < label.y - kGap ||
                y0 > label.y + label.h + kGap)
                continue;
            const std::vector<std::vector<Point>> left = split_route({bend, aimed}, {label}, kGap);
            if (left.size() == 1 && left[0].front().x == bend.x && left[0].front().y == bend.y &&
                left[0].back().x == aimed.x && left[0].back().y == aimed.y)
                continue;
            const double behind = std::min(far_of({label.x, label.y}), far_of({label.x + label.w, label.y + label.h}));
            far = std::clamp(behind - kGap, late, far);
        }
        return in_line(far);
    }

    /// Lead the end of `route` on to the shape, to arrive at `at`.
    void finish(std::vector<Point>& route, double at, const std::vector<RectF>& labels) const {
        if (shape->at_front) std::reverse(route.begin(), route.end());
        const Point before = route[route.size() - 2];
        const std::optional<Point> aimed = hit(at);
        if (aimed && at == off) {
            route.back() = in_line(far_of(*aimed));
        } else if (aimed) {
            const Point bend = turn(far_of(before), *aimed, labels);
            route.back() = bend;
            if (bend.x == before.x && bend.y == before.y) route.pop_back();
            route.push_back(*aimed);
        }
        if (shape->at_front) std::reverse(route.begin(), route.end());
    }

    const ShapeEnd* shape;
    Point tip;
    bool upright = false;
    double ahead = 1.0;
    double reach = 0.0, breadth = 0.0;  ///< half the size of the shape, along the line and across
    double box = 0.0, off = 0.0;        ///< where the line meets the box
    double low = 0.0, high = 0.0;       ///< between them a line of this side may arrive
    double arrives = 0.0;               ///< where it does when it is alone
};

/// `wish`, ascending, moved until neighbours are `gap` apart, all of them from
/// `low` to `high`; closer together where there is no room for that.
std::vector<double> kept_apart(const std::vector<double>& wish, double low, double high, double gap) {
    const std::size_t n = wish.size();
    if (n < 2) return wish;
    gap = std::min(gap, (high - low) / static_cast<double>(n - 1));
    const auto up = [&](std::vector<double> v) {
        v[0] = std::max(v[0], low);
        for (std::size_t i = 1; i < n; ++i) v[i] = std::max(v[i], v[i - 1] + gap);
        return v;
    };
    const auto down = [&](std::vector<double> v) {
        v[n - 1] = std::min(v[n - 1], high);
        for (std::size_t i = n - 1; i-- > 0;) v[i] = std::min(v[i], v[i + 1] - gap);
        return v;
    };
    // Each order favours one end; half way between, neither is.
    std::vector<double> a = down(up(wish));
    const std::vector<double> b = up(down(wish));
    for (std::size_t i = 0; i < n; ++i) a[i] = (a[i] + b[i]) / 2.0;
    return a;
}

} // namespace

void meet_outlines(std::vector<std::vector<Point>>& routes, const std::vector<ShapeEnd>& ends,
                   const std::vector<RectF>& labels) {
    constexpr double kHeads = 10.0;  // two arrowheads beside each other
    std::vector<Approach> lines;
    std::map<std::pair<int, int>, std::vector<std::size_t>> sides;
    for (const ShapeEnd& end : ends) {
        const std::vector<Point>& route = routes[end.route];
        if (route.size() < 2 || end.outline.empty()) continue;
        lines.emplace_back(route, end);
        sides[{end.shape, lines.back().side()}].push_back(lines.size() - 1);
    }
    for (auto& side : sides) {
        std::vector<std::size_t>& members = side.second;
        std::stable_sort(members.begin(), members.end(),
                         [&](std::size_t a, std::size_t b) { return lines[a].off < lines[b].off; });
        std::vector<double> wish;
        bool close = false;
        for (const std::size_t m : members) {
            close = close || (!wish.empty() && lines[m].arrives - wish.back() < kHeads);
            wish.push_back(lines[m].arrives);
        }
        if (!close) continue;
        const Approach& any = lines[members.front()];
        const std::vector<double> apart = kept_apart(wish, any.low, any.high, kHeads);
        // Far more lines than the shape is wide: closer together, but not
        // across one another.
        const auto last_piece = [&](std::size_t i) {
            const Approach& line = lines[members[i]];
            const Point to = line.hit(apart[i]).value_or(line.tip);
            return std::pair(line.turn(std::numeric_limits<double>::max(), to, labels), to);
        };
        bool cross = false;
        for (std::size_t i = 1; i < members.size() && !cross; ++i) {
            const auto [a, b] = last_piece(i - 1);
            const auto [c, d] = last_piece(i);
            cross = pieces_meet(a, b, c, d);
        }
        if (cross) continue;
        for (std::size_t i = 0; i < members.size(); ++i) lines[members[i]].arrives = apart[i];
    }
    for (const Approach& line : lines) line.finish(routes[line.shape->route], line.arrives, labels);
}

bool runs_through(const std::vector<Point>& route, const RectF& rect, double clearance) {
    for (std::size_t i = 1; i < route.size(); ++i) {
        const auto [x0, x1] = std::minmax(route[i - 1].x, route[i].x);
        const auto [y0, y1] = std::minmax(route[i - 1].y, route[i].y);
        if (x1 > rect.x - clearance && x0 < rect.x + rect.w + clearance && y1 > rect.y - clearance &&
            y0 < rect.y + rect.h + clearance)
            return true;
    }
    return false;
}

std::vector<std::vector<RectF>> line_jumps(const std::vector<std::vector<Point>>& routes, bool* too_many) {
    constexpr double kClear = 1.0;
    // From an interruption to the end of the line: half of what it takes away,
    // the arrowhead and 12 px of line.
    constexpr double kStillSeen = 26.0;
    // The length of every route up to each of its points.
    std::vector<std::vector<double>> along(routes.size());
    for (std::size_t r = 0; r < routes.size(); ++r) {
        double length = 0.0;
        for (std::size_t i = 0; i < routes[r].size(); ++i) {
            const Point p = routes[r][i > 0 ? i - 1 : 0], q = routes[r][i];
            length += std::abs(q.x - p.x) + std::abs(q.y - p.y);
            along[r].push_back(length);
        }
    }
    // Nor does it hide a bend towards a round shape: behind the interruption
    // the line would go on in another direction.
    constexpr double kClearOfBend = 7.0;
    const auto slanted = [&](std::size_t r, std::size_t i) {
        return i + 1 < routes[r].size() && routes[r][i].x != routes[r][i + 1].x && routes[r][i].y != routes[r][i + 1].y;
    };
    const auto may_give_way = [&](std::size_t r, std::size_t i, double from_point) {
        const double at = along[r][i] + from_point;
        if (from_point < kClearOfBend && i > 0 && slanted(r, i - 1)) return false;
        if (along[r][i + 1] - at < kClearOfBend && slanted(r, i + 1)) return false;
        return at >= kStillSeen && along[r].back() - at >= kStillSeen;
    };
    struct Upright {
        double x, lo, hi;
        std::size_t route, piece;
    };
    std::vector<Upright> uprights;
    for (std::size_t r = 0; r < routes.size(); ++r)
        for (std::size_t i = 0; i + 1 < routes[r].size(); ++i) {
            const Point p = routes[r][i], q = routes[r][i + 1];
            if (p.x == q.x && p.y != q.y) uprights.push_back({p.x, std::min(p.y, q.y), std::max(p.y, q.y), r, i});
        }
    std::sort(uprights.begin(), uprights.end(), [](const Upright& a, const Upright& b) {
        return std::pair(a.x, a.route) < std::pair(b.x, b.route);
    });
    std::vector<std::vector<RectF>> jumps(routes.size());
    std::size_t crossings = 0;
    for (std::size_t r = 0; r < routes.size(); ++r)
        for (std::size_t i = 0; i + 1 < routes[r].size(); ++i) {
            const Point p = routes[r][i], q = routes[r][i + 1];
            if (p.y != q.y || p.x == q.x) continue;
            const double lo = std::min(p.x, q.x) + kClear, hi = std::max(p.x, q.x) - kClear;
            auto it = std::lower_bound(uprights.begin(), uprights.end(), lo,
                                       [](const Upright& u, double x) { return u.x < x; });
            for (; it != uprights.end() && it->x <= hi; ++it) {
                if (it->lo + kClear >= p.y || it->hi - kClear <= p.y) continue;
                if (++crossings > kMostCrossings) {
                    if (too_many != nullptr) *too_many = true;
                    return std::vector<std::vector<RectF>>(routes.size());
                }
                const RectF at{it->x - 1.0, p.y - 1.0, 2.0, 2.0};
                if (may_give_way(r, i, std::abs(it->x - p.x)))
                    jumps[r].push_back(at);
                else if (may_give_way(it->route, it->piece, std::abs(p.y - routes[it->route][it->piece].y)))
                    jumps[it->route].push_back(at);
            }
        }
    return jumps;
}

std::vector<std::vector<RectF>> line_jumps(const std::vector<std::vector<Point>>& routes,
                                           const RenderOptions& options, std::string_view type) {
    bool too_many = false;
    std::vector<std::vector<RectF>> jumps = line_jumps(routes, &too_many);
    if (too_many)
        diagnose(options, cworks::Diagnostic::Severity::Warning,
                 std::string(type) + ": the connections cross each other more than " +
                     std::to_string(kMostCrossings) +
                     " times, so they are drawn without the gaps that show which one passes over another");
    return jumps;
}

} // namespace cdiagram::detail
