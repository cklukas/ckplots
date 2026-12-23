// ckplots cdiagram — lines that come into a frame, and the title that stands there
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The title of a frame stands at its top, and so do the lines that come in from
// above. Each case states what a reader needs of the two: a line that can be
// followed from end to end, and a title that belongs to its frame. The first
// half asks the layout for its numbers, the second looks at finished drawings
// of all types that have frames.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <cworks/microtest.hpp>

#include "canvas.hpp"
#include "dag_layout.hpp"
#include "scene_overlap.hpp"
#include "scene_probe.hpp"
#include "title_place.hpp"

using cdiagram::detail::DagCluster;
using cdiagram::detail::DagEdge;
using cdiagram::detail::DagEnd;
using cdiagram::detail::DagGraph;
using cdiagram::detail::DagNodeSize;
using cdiagram::detail::DagParams;
using cdiagram::detail::DagResult;
using cdiagram::detail::FlowDir;
using cdiagram::detail::layout_dag;
using cdiagram::detail::place_title;
using cdiagram::detail::Stretch;
using cdiagram::detail::TitleSpot;
using cplot::Point;
using cplot::RectF;

namespace {

constexpr FlowDir kDirections[] = {FlowDir::Down, FlowDir::Up, FlowDir::Right, FlowDir::Left};
const DagNodeSize kBox{100.0, 30.0};
constexpr double kAbove = 4.0, kBelow = 10.0, kPad = 12.0;

/// A frame whose title is as large as one of `ways`.
DagCluster titled(std::vector<DagNodeSize> ways, int parent = -1) {
    DagCluster cluster;
    cluster.parent = parent;
    cluster.margin = {kPad, kPad, kPad, kPad};
    cluster.title.ways = std::move(ways);
    cluster.title.above = kAbove;
    cluster.title.below = kBelow;
    cluster.title.pad = kPad;
    for (const DagNodeSize& way : cluster.title.ways)
        cluster.min_width = cluster.min_width == 0.0 ? way.w + 2.0 * kPad
                                                     : std::min(cluster.min_width, way.w + 2.0 * kPad);
    return cluster;
}

DagResult laid_out(const DagGraph& graph, FlowDir dir) {
    DagParams params;
    params.dir = dir;
    return layout_dag(graph, params);
}

RectF box_of(const DagResult& result, const DagGraph& graph, int node) {
    const DagNodeSize& size = graph.nodes[static_cast<std::size_t>(node)];
    const Point c = result.centers[static_cast<std::size_t>(node)];
    return {c.x - size.w / 2.0, c.y - size.h / 2.0, size.w, size.h};
}

/// Where the line is at the height `y`, coming from above or below.
std::vector<double> at_height(const std::vector<Point>& route, double y) {
    std::vector<double> out;
    for (std::size_t i = 0; i + 1 < route.size(); ++i) {
        const Point p = route[i], q = route[i + 1];
        if ((p.y < y) == (q.y < y)) continue;
        out.push_back(p.x + (q.x - p.x) * (y - p.y) / (q.y - p.y));
    }
    return out;
}

/// Does the line come nearer to the title than a reader could tell them apart?
bool meets(const std::vector<Point>& route, const RectF& title, double gap = 5.0) {
    const RectF around{title.x - gap, title.y, title.w + 2.0 * gap, title.h};
    for (std::size_t i = 0; i + 1 < route.size(); ++i)
        if (cdiagram_test::overlap_detail::runs_through(route[i], route[i + 1], around)) return true;
    return false;
}

void check_titles_in_frames(const DagGraph& graph, const DagResult& result) {
    for (std::size_t c = 0; c < graph.clusters.size(); ++c) {
        const RectF& frame = result.cluster_rects[c];
        const RectF& title = result.title_rects[c];
        REQUIRE(result.title_ways[c] >= 0);
        const DagNodeSize& way = graph.clusters[c].title.ways[static_cast<std::size_t>(result.title_ways[c])];
        CHECK_APPROX_EPS(title.w, way.w, 1e-6);
        CHECK_APPROX_EPS(title.h, way.h, 1e-6);
        CHECK_APPROX_EPS(title.y, frame.y + kAbove, 1e-6);
        CHECK(title.x >= frame.x + kPad - 1e-6);
        CHECK(title.x + title.w <= frame.x + frame.w - kPad + 1e-6);
        for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
            const RectF box = box_of(result, graph, static_cast<int>(i));
            CHECK(!cdiagram_test::overlap_detail::meet(box, title, 1e-6));
            if (graph.node_cluster[i] == static_cast<int>(c)) CHECK(box.y >= title.y + title.h + kBelow - 1e-6);
        }
    }
}

} // namespace

TEST_CASE("a title stands at the left, or beside the lines, or in the way of the fewest") {
    const auto spot = [](std::vector<double> lengths, const std::vector<Stretch>& lines) {
        return place_title(lengths, lines, 10.0, 210.0);
    };
    // As few lines of text as fit.
    CHECK_EQ(spot({150.0, 80.0}, {}).way, 0);
    CHECK_EQ(spot({250.0, 130.0, 90.0}, {}).way, 1);
    CHECK_EQ(spot({150.0, 80.0}, {}).at, 10.0);
    // Clear of the lines, as far left as they allow.
    CHECK_EQ(spot({80.0}, {{150.0, 150.0}}).at, 10.0);
    CHECK_EQ(spot({80.0}, {{40.0, 40.0}}).at, 46.0);
    CHECK_EQ(spot({80.0}, {{40.0, 40.0}, {120.0, 124.0}}).at, 130.0);
    CHECK(!spot({80.0}, {{40.0, 40.0}, {120.0, 124.0}}).crossed);
    // One line of text more keeps it clear, two are not worth it.
    const TitleSpot narrower = spot({150.0, 80.0}, {{110.0, 110.0}});
    CHECK_EQ(narrower.way, 1);
    CHECK(!narrower.crossed);
    const TitleSpot stays = spot({180.0, 150.0, 80.0}, {{110.0, 110.0}});
    CHECK_EQ(stays.way, 0);
    CHECK(stays.crossed);
    // No room at all: in the way of one of the three rather than of two.
    const TitleSpot fewest = spot({100.0}, {{60.0, 60.0}, {90.0, 90.0}, {180.0, 180.0}});
    CHECK(fewest.crossed);
    CHECK_EQ(fewest.at, 66.0);
    // A strip too short for every length: the shortest, at its beginning.
    CHECK_EQ(spot({400.0, 300.0}, {}).way, 1);
    CHECK_EQ(place_title({}, {}, 0.0, 10.0).way, -1);
}

TEST_CASE("a line crosses the top of a frame in line with where it goes") {
    // From far beside, so that it has to bend on its way.
    for (const FlowDir dir : {FlowDir::Down, FlowDir::Up}) {
        DagGraph graph;
        graph.nodes = {kBox, kBox, kBox, kBox, kBox, kBox};
        graph.clusters = {titled({{90.0, 16.0}})};
        graph.node_cluster = {-1, -1, -1, -1, 0, -1};
        graph.edges = {{0, 4}, {1, 4}, {2, 4}, {3, 4}, {4, 5}};
        const DagResult result = laid_out(graph, dir);
        check_titles_in_frames(graph, result);
        const RectF frame = result.cluster_rects[0], box = box_of(result, graph, 4);
        for (std::size_t k = 0; k < graph.edges.size(); ++k) {
            const bool above = dir == FlowDir::Down ? k < 4 : k == 4;
            const double border = above ? frame.y : frame.y + frame.h;
            const double node = above ? box.y : box.y + box.h;
            const std::vector<double> in = at_height(result.routes[k], border);
            const std::vector<double> on = at_height(result.routes[k], node);
            REQUIRE(in.size() == 1 && on.size() == 1);
            CHECK_APPROX_EPS(in[0], on[0], 1e-6);
            CHECK_APPROX_EPS(at_height(result.routes[k], (border + node) / 2.0).at(0), on[0], 1e-6);
        }
    }
}

TEST_CASE("a title in a wide frame leaves the lines that come in their way") {
    for (const FlowDir dir : kDirections) {
        DagGraph graph;
        graph.nodes = std::vector<DagNodeSize>(5, kBox);
        graph.clusters = {titled({{90.0, 16.0}})};
        graph.node_cluster = {-1, 0, 0, 0, -1};
        graph.edges = {{0, 1}, {0, 2}, {0, 3}, {1, 4}, {2, 4}, {3, 4}};
        const DagResult result = laid_out(graph, dir);
        check_titles_in_frames(graph, result);
        for (const std::vector<Point>& route : result.routes) CHECK(!meets(route, result.title_rects[0]));
        // Nothing is in the way, so the frame is no deeper than it has to be.
        double top = 1e300;
        for (int i = 1; i <= 3; ++i) top = std::min(top, box_of(result, graph, i).y);
        CHECK_APPROX_EPS(top, result.title_rects[0].y + 16.0 + kBelow, 1e-6);
    }
}

TEST_CASE("a title as wide as its frame leaves room to see the line go on") {
    for (const FlowDir dir : {FlowDir::Down, FlowDir::Up}) {
        for (const double height : {16.0, 50.0}) {
            DagGraph graph;
            graph.nodes = {kBox, kBox, kBox};
            graph.clusters = {titled({{140.0, height}})};
            graph.node_cluster = {-1, 0, -1};
            graph.edges = {{0, 1}, {1, 2}};
            const DagResult result = laid_out(graph, dir);
            check_titles_in_frames(graph, result);
            const RectF title = result.title_rects[0];
            CHECK(meets(result.routes[dir == FlowDir::Down ? 0 : 1], title));
            // 12 px of line, 3 of distance to the title, 10 of arrowhead.
            CHECK_APPROX_EPS(box_of(result, graph, 1).y - title.y - title.h, 25.0, 1e-6);

            // Without the line there is no reason for it…
            graph.edges.erase(graph.edges.begin() + (dir == FlowDir::Down ? 0 : 1));
            const DagResult free = laid_out(graph, dir);
            CHECK_APPROX_EPS(box_of(free, graph, 1).y - free.title_rects[0].y - height, kBelow, 1e-6);

            // …and a longer mark needs more.
            graph.edges = {{0, 1}, {1, 2}};
            graph.edges[0].to_mark = graph.edges[1].from_mark = 30.0;
            const DagResult marked = laid_out(graph, dir);
            CHECK_APPROX_EPS(box_of(marked, graph, 1).y - marked.title_rects[0].y - height, 45.0, 1e-6);
        }
    }
}

TEST_CASE("a line passes the titles of frames in frames one after the other") {
    for (const FlowDir dir : {FlowDir::Down, FlowDir::Up}) {
        DagGraph graph;
        graph.nodes = {kBox, kBox, kBox};
        graph.clusters = {titled({{160.0, 16.0}}), titled({{130.0, 33.0}}, 0)};
        graph.node_cluster = {-1, 1, -1};
        graph.edges = {{0, 1}, {1, 2}};
        const DagResult result = laid_out(graph, dir);
        check_titles_in_frames(graph, result);
        const RectF outer = result.title_rects[0], inner = result.title_rects[1];
        const std::vector<Point>& route = result.routes[dir == FlowDir::Down ? 0 : 1];
        const double x = box_of(result, graph, 1).x + kBox.w / 2.0;
        for (const double y : {outer.y - 2.0, outer.y + outer.h + 2.0, inner.y - 2.0, inner.y + inner.h + 2.0}) {
            REQUIRE(at_height(route, y).size() == 1);
            CHECK_APPROX_EPS(at_height(route, y)[0], x, 1e-6);
        }
        CHECK(inner.y - outer.y - outer.h >= 15.0 - 1e-6);
        CHECK_APPROX_EPS(box_of(result, graph, 1).y - inner.y - inner.h, 25.0, 1e-6);
    }
}

TEST_CASE("a line that ends on a frame inside a frame is seen to do so") {
    for (const FlowDir dir : {FlowDir::Down, FlowDir::Up}) {
        DagGraph graph;
        graph.nodes = {kBox, kBox, kBox};
        graph.clusters = {titled({{160.0, 16.0}}), titled({{130.0, 16.0}}, 0)};
        graph.node_cluster = {-1, 1, -1};
        graph.edges = {{0, DagEnd::on_cluster(1)}, {DagEnd::on_cluster(1), 2}};
        const DagResult result = laid_out(graph, dir);
        check_titles_in_frames(graph, result);
        // The frame it ends on begins as far below the title of the outer one
        // as a node would have to.
        CHECK_APPROX_EPS(result.cluster_rects[1].y - result.title_rects[0].y - 16.0, 25.0, 1e-6);
        const std::vector<Point>& route = result.routes[dir == FlowDir::Down ? 0 : 1];
        const Point end = dir == FlowDir::Down ? route.back() : route.front();
        CHECK_APPROX_EPS(end.y, result.cluster_rects[1].y, 1e-6);
        CHECK_APPROX_EPS(at_height(route, result.cluster_rects[0].y + 1.0).at(0), end.x, 1e-6);
    }
}

TEST_CASE("a title gets one line of text more to leave a line its way") {
    DagGraph graph;
    graph.nodes = {{40.0, 30.0}, {300.0, 30.0}, {40.0, 30.0}};
    graph.clusters = {titled({{200.0, 16.0}, {110.0, 32.0}})};
    graph.node_cluster = {-1, 0, -1};
    graph.edges = {{0, 1}};
    const DagResult result = laid_out(graph, FlowDir::Down);
    check_titles_in_frames(graph, result);
    CHECK_EQ(result.title_ways[0], 1);
    CHECK(!meets(result.routes[0], result.title_rects[0]));
    graph.edges = {{1, 2}};  // no line there: one line of text
    CHECK_EQ(laid_out(graph, FlowDir::Down).title_ways[0], 0);
}

TEST_CASE("a title keeps clear of the line drawn on from a gate") {
    for (const bool own_direction : {false, true}) {
        DagGraph graph;
        graph.nodes = {{8.0, 2.0}, {240.0, 30.0}};
        graph.clusters = {titled({{200.0, 16.0}, {105.0, 32.0}})};
        graph.node_cluster = {0, 0};
        graph.edges = {{0, 1}};
        graph.gates = {0};
        if (own_direction) graph.clusters[0].dir = FlowDir::Down;
        const DagResult result = laid_out(graph, own_direction ? FlowDir::Right : FlowDir::Down);
        const Point gate = result.centers[0];
        const RectF title = result.title_rects[0];
        CHECK_EQ(result.title_ways[0], 1);
        CHECK(!meets({gate, {gate.x, result.cluster_rects[0].y}}, title));
        graph.gates.clear();
        CHECK_EQ(laid_out(graph, own_direction ? FlowDir::Right : FlowDir::Down).title_ways[0], 0);
    }
}

TEST_CASE("a line that comes in between two ranks is straight where the title may interrupt it") {
    // The flow goes across the page, so the title stands along it, and a line
    // to the second node of the frame comes in from above.
    for (const FlowDir dir : {FlowDir::Right, FlowDir::Left}) {
        DagGraph graph;
        graph.nodes = std::vector<DagNodeSize>(6, kBox);
        graph.clusters = {titled({{280.0, 16.0}})};
        graph.node_cluster = {-1, -1, -1, 0, 0, 0};
        graph.edges = {{0, 1}, {1, 2}, {3, 4}, {4, 5}, {0, 4}, {1, 5}, {2, 5}};
        const DagResult result = laid_out(graph, dir);
        check_titles_in_frames(graph, result);
        const RectF title = result.title_rects[0];
        for (const std::vector<Point>& route : result.routes) {
            const std::vector<double> in = at_height(route, title.y + 0.01),
                                      on = at_height(route, title.y + title.h / 2.0),
                                      out = at_height(route, title.y + title.h - 0.01);
            if (in.empty() || on.empty() || out.empty()) continue;
            CHECK_APPROX_EPS(on[0] - in[0], out[0] - on[0], 1e-3);
        }
    }
}

// -- finished drawings ------------------------------------------------------------

namespace {

/// The structures in which lines used to vanish behind titles: rows of nodes in
/// frames, joined through a frame around a single one.
const char* const kFlowcharts[] = {
    // Four lines into a narrow frame from above, and four out of it below.
    "  subgraph desks[\"Reading desks of the town library (all floors)\"]\n"
    "    north[\"North desk (by the large window)\"]\n    maps[Desk in the map room]\n"
    "    young[Children's corner]\n    quiet[\"Quiet room (top floor)\"]\n  end\n"
    "  subgraph counter[\"Loans, returns & questions at the main counter\"]\n"
    "    open[\"Open loans, waiting list, lost cards, opening hours of the week\"]\n  end\n"
    "  north <--> open\n  maps <--> open\n  young <--> open\n  quiet <--> open\n"
    "  subgraph stacks[\"Closed stacks below the courtyard (lifts + book carts)\"]\n"
    "    s1[\"Stack 1: newspapers and bound journals\"]\n    s2[\"Stack 2: maps, prints and plans\"]\n"
    "    s3[\"Stack 3: novels\"]\n    s4[\"Stack 4: donations that nobody has looked through yet\"]\n  end\n"
    "  open <--> s1\n  open <--> s2\n  open <--> s3\n  open <--> s4\n"
    "  subgraph bindery[\"Repair, binding & new acquisitions\"]\n"
    "    repair[Paper repair and new covers]\n    buy[\"Purchases, exchange with other libraries\"]\n  end\n"
    "  s1 --- repair\n  stacks --- buy\n",
    // A long title over a narrow frame that a line reaches from beside it.
    "  subgraph office[\"Planning office (gardeners, volunteers, school)\"]\n"
    "    plan[\"Plan of the beds (what grows where)\"]\n    book[\"Garden book: sowing, watering, harvest\"]\n  end\n"
    "  plan --> book\n"
    "  subgraph near[\"Part 1: tool shed next to the gate (never locked, no key needed)\"]\n"
    "    shed[\"Spades, rakes, cans, gloves, string and labels\"]\n  end\n  book --> shed\n"
    "  subgraph far[\"Part 2: machines shared with the neighbours (reserve them or ask the caretaker)\"]\n"
    "    mower[\"Mower and shredder (with fuel)\"]\n    press[\"Fruit press for the autumn\"]\n  end\n"
    "  shed <--> mower\n  shed <--> press\n"
    "  subgraph store[\"What must not get lost: seeds of the old varieties (dry and cool)\"]\n"
    "    jars[\"Jars in the cellar, sorted by year\"]\n    bank[\"Copies at the seed bank of the county\"]\n  end\n"
    "  book --> jars\n  mower --> bank\n",
    // Lines from three frames and past one into a fourth.
    "  subgraph stage[\"Stage of the open-air theatre (summer season)\"]\n"
    "    act[Actors]\n    light[\"Lights and sound\"]\n    act --> light\n  end\n"
    "  subgraph crew[\"Workshops behind the stage (wood, cloth, paint)\"]\n"
    "    wood[Carpenters]\n    cloth[Tailors]\n    paint[Painters]\n  end\n"
    "  subgraph stock[\"Stock of the theatre (shared with the school, on loan)\"]\n"
    "    list[\"List of all props\"]\n    room[\"Store room\"]\n    list --> room\n  end\n"
    "  light -->|\"cable plan,\\nsockets\"| wood\n  act -->|\"what is missing\\n(every evening)\"| list\n"
    "  wood --> list\n  cloth --> list\n  paint --> list\n",
    // Frames in frames, each with a line that goes on inside.
    "  subgraph ship[\"The ship and everything on board of it\"]\n"
    "    subgraph bridge[\"The bridge with its two watches\"]\n      wheel[Wheel]\n    end\n"
    "    subgraph hold[\"The hold\"]\n      cargo[Cargo]\n    end\n    wheel --> cargo\n  end\n"
    "  port[Port] --> wheel\n  pilot[Pilot] --> bridge\n  agent[Agent] --> ship\n"
    "  cargo --> quay[Quay]\n  hold --> crane[Crane]\n  port --> cargo\n",
    // As narrow as it gets.
    ("  a --> b\n  subgraph one[A title]\n    b\n  end\n  b --> c\n"
     "  subgraph two[Another title]\n    c\n  end\n  c --> a\n  c --> one\n"),
};

} // namespace

TEST_CASE("every line of a flowchart can be followed into its frames") {
    for (const char* dir : {"TD", "BT", "LR", "RL"})
        for (const char* body : kFlowcharts) CHECK_NO_OVERLAPS(std::string("flowchart ") + dir + "\n" + body);
    // Other corners and marks at the ends.
    for (const char* curve : {"linear", "step", "stepBefore", "stepAfter"})
        for (const char* dir : {"TD", "BT", "LR", "RL"})
            CHECK_NO_OVERLAPS(std::string("---\nconfig:\n  flowchart:\n    curve: ") + curve + "\n---\nflowchart " +
                              dir + "\n" + kFlowcharts[3]);
    CHECK_NO_OVERLAPS("flowchart TD\n  a --o b\n  a --x c\n  d x--x b\n  d o--o c\n"
                      "  subgraph one[A title for both of them]\n    b\n    c\n  end\n  b & c --- e\n");
}

TEST_CASE("every transition can be followed into its composite state") {
    for (const char* dir : {"TB", "BT", "LR", "RL"}) {
        const std::string head = std::string("stateDiagram-v2\n  direction ") + dir + "\n";
        CHECK_NO_OVERLAPS(head +
                          "  state \"Order that waits for its payment\" as waiting {\n"
                          "    [*] --> reminded\n    reminded --> paid : money arrives\n  }\n"
                          "  [*] --> waiting\n  cart --> reminded : checkout\n  paid --> sent\n"
                          "  waiting --> cancelled : by the customer\n  sent --> [*]\n");
        CHECK_NO_OVERLAPS(head +
                          "  state \"The whole machine with its parts\" as machine {\n"
                          "    state \"Motor under the bonnet\" as motor {\n      cold --> warm\n    }\n"
                          "    state \"Belt\" as belt {\n      still\n    }\n    warm --> still : clutch\n  }\n"
                          "  key --> cold : turned\n  hand --> machine\n  still --> stop : button\n");
        CHECK_NO_OVERLAPS(head +
                          "  state \"A state with a long name of its own\" as outer {\n"
                          "    inner --> next\n  }\n  outer --> inner : again\n  next --> outer : done\n"
                          "  start --> inner\n");
    }
}

TEST_CASE("every relation can be followed into its namespace") {
    for (const char* dir : {"TB", "BT", "LR", "RL"}) {
        CHECK_NO_OVERLAPS(std::string("classDiagram\n  direction ") + dir +
                          "\n  namespace AnimalsOfTheFarmAndTheirKeepers {\n    class Cow\n    class Goat\n  }\n"
                          "  namespace Buildings {\n    class Barn\n  }\n"
                          "  Animal <|-- Cow\n  Animal <|-- Goat\n  Cow --> Barn : sleeps in\n"
                          "  Goat ..> Barn\n  Farm *-- Barn\n  Barn \"1\" o-- \"many\" Hay\n");
        CHECK_NO_OVERLAPS(std::string("classDiagram\n  direction ") + dir +
                          "\n  namespace TheOnlyThingInANarrowFrame {\n    class A\n  }\n"
                          "  B <|-- A\n  A *-- C\n  D --o A\n");
    }
}

TEST_CASE("every relationship can be followed into its group") {
    for (const char* dir : {"TB", "BT", "LR", "RL"})
        CHECK_NO_OVERLAPS(std::string("erDiagram\n  direction ") + dir +
                          "\n  subgraph \"What the bakery sells over the counter\"\n    BREAD\n    CAKE\n  end\n"
                          "  subgraph \"Suppliers of the bakery\"\n    MILL\n  end\n"
                          "  SHOP ||--o{ BREAD : bakes\n  SHOP ||--o{ CAKE : bakes\n  BREAD }o--|| MILL : \"flour from\"\n"
                          "  CAKE }|--|| MILL : \"flour from\"\n");
}
