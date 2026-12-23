// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "box_graph.hpp"

#include <algorithm>
#include <utility>

#include <ckplots/math.hpp>

#include "diagnostics.hpp"

namespace cdiagram::detail {

namespace {

constexpr double kLineWidth = 1.3;
constexpr double kFramePad = 12.0;
constexpr double kTitlePad = 4.0;  ///< above and below a frame's title

// The end marks, measured from the outline of the box along the line.
constexpr double kArrow = 9.0;
constexpr double kTriangle = 13.0;
constexpr double kDiamond = 16.0;
constexpr double kFoot = 13.0;      ///< where the toes of a crow's foot meet
constexpr double kHalfWide = 6.5;   ///< half the width of a triangle, foot or bar
constexpr double kRing = 4.0;       ///< its radius
constexpr double kInnerBar = 8.0;

/// How far a mark reaches from the box; the line proper begins there.
double reach(EndMark mark) {
    switch (mark) {
    case EndMark::None: return 0.0;
    case EndMark::Arrow: return kArrow - 1.0;  // just under the head, no gap
    case EndMark::Triangle: return kTriangle;
    case EndMark::DiamondFilled:
    case EndMark::DiamondHollow: return kDiamond;
    case EndMark::OnlyOne: return kFoot;
    case EndMark::ZeroOrOne: return kFoot + 2.0 * kRing;
    case EndMark::OneOrMore: return kFoot + 4.0;
    case EndMark::ZeroOrMore: return kFoot + 2.0 * kRing;
    }
    return 0.0;
}

/// How far the line is straight for it, with a little line to see beyond it.
double straight(EndMark mark) { return mark == EndMark::None ? 0.0 : reach(mark) + 3.0; }

/// Room at a side of a box for each line that ends there, so that their marks
/// stand next to each other.
constexpr double kPerLine = 17.0;

Point unit(Point a, Point b) {
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double len = ckplots::math::hypot(dx, dy);
    return len < 1e-9 ? Point{1.0, 0.0} : Point{dx / len, dy / len};
}

/// Draw `mark` at the outline point `at`; `out` leads away from the box.
void draw_mark(Canvas& canvas, EndMark mark, Point at, Point out, Color color) {
    const auto place = [&](double along, double aside) {
        return Point{at.x + out.x * along - out.y * aside, at.y + out.y * along + out.x * aside};
    };
    ShapeStyle line;
    line.stroke = color;
    line.stroke_width = kLineWidth;
    const auto bar = [&](double along) {
        canvas.line(place(along, -kHalfWide), place(along, kHalfWide), line);
    };
    const auto ring = [&] { canvas.circle(place(kFoot + kRing, 0.0), kRing, line); };
    const auto axis = [&](double to) { canvas.line(at, place(to, 0.0), line); };
    const auto foot = [&] {
        canvas.line(place(kFoot, 0.0), place(0.0, -kHalfWide), line);
        canvas.line(place(kFoot, 0.0), place(0.0, kHalfWide), line);
    };
    switch (mark) {
    case EndMark::None:
        break;
    case EndMark::Arrow:
        canvas.arrow_head(at, place(kArrow, 0.0), kArrow, 8.0, color);
        break;
    case EndMark::Triangle:
        canvas.polygon({at, place(kTriangle, kHalfWide), place(kTriangle, -kHalfWide)}, line);
        break;
    case EndMark::DiamondFilled:
        line.fill = color;
        [[fallthrough]];
    case EndMark::DiamondHollow:
        canvas.polygon({at, place(kDiamond / 2.0, kHalfWide - 1.0), place(kDiamond, 0.0),
                        place(kDiamond / 2.0, 1.0 - kHalfWide)},
                       line);
        break;
    case EndMark::OnlyOne:
        axis(kFoot);
        bar(kInnerBar);
        bar(kFoot - 0.5);
        break;
    case EndMark::ZeroOrOne:
        axis(kFoot);
        bar(kInnerBar);
        ring();
        break;
    case EndMark::OneOrMore:
        axis(kFoot + 4.0);
        foot();
        bar(kFoot + 3.5);
        break;
    case EndMark::ZeroOrMore:
        axis(kFoot);
        foot();
        ring();
        break;
    }
}

/// A frame paints over those around it: three coats of this stay light enough
/// for the title, and deeper frames are told by their line alone.
double frame_tint(int depth) { return depth < 3 ? 0.06 : 0.0; }

bool upright(FlowDir dir) { return dir == FlowDir::Down || dir == FlowDir::Up; }

} // namespace

BoxGraphDrawing::BoxGraphDrawing(BoxGraph graph, const BoxGraphStyle& style,
                                 const RenderOptions& options, std::string_view type)
    : graph_(std::move(graph)), options_(options), type_(type), colors_(style_for(options)),
      margin_(style.margin) {
    DagGraph dag;
    for (const BoxGraph::Relation& relation : graph_.relations) {
        DagEdge edge{relation.from, relation.to};
        edge.label = {relation.label.width(), relation.label.height()};
        edge.from_label = {relation.from_label.width(), relation.from_label.height()};
        edge.to_label = {relation.to_label.width(), relation.to_label.height()};
        edge.from_mark = straight(relation.from_mark);
        edge.to_mark = straight(relation.to_mark);
        dag.edges.push_back(edge);
    }
    for (const BoxGraph::Box& box : graph_.boxes) {
        dag.nodes.push_back(box.size);
        dag.node_cluster.push_back(box.frame);
    }
    for (const BoxGraph::Frame& frame : graph_.frames) {
        DagCluster cluster;
        cluster.parent = frame.parent;
        cluster.dir = frame.dir;
        dag.clusters.push_back(cluster);
    }
    size_frames(dag, style.dir);
    size_for_lines(dag, style.dir);

    DagParams params;
    params.dir = style.dir;
    params.node_sep = style.node_sep;
    params.rank_sep = style.rank_sep;
    layout_ = layout_dag(dag, params);

    canvas.background = colors_.page;
    canvas.width = layout_.width + 2.0 * margin_;
    canvas.height = layout_.height + 2.0 * margin_;
    for (std::vector<RectF>* rects : {&layout_.label_rects, &layout_.from_label_rects,
                                      &layout_.to_label_rects, &layout_.cluster_rects})
        for (RectF& rect : *rects)
            if (rect.w > 0.0) rect = {rect.x + margin_, rect.y + margin_, rect.w, rect.h};
    routes_ = layout_.routes;
    for (std::size_t k = 0; k < routes_.size(); ++k) {
        for (Point& p : routes_[k]) p = {p.x + margin_, p.y + margin_};
        const auto outline = [&](DagEnd end) {
            if (end.is_cluster) return std::vector<Point>{};  // the layout ends it on the frame
            const RectF at = box(static_cast<std::size_t>(end.index));
            return box_outline({at.x + at.w / 2.0, at.y + at.h / 2.0}, at.w, at.h);
        };
        routes_[k] = clip_route(std::move(routes_[k]), outline(graph_.relations[k].from),
                                outline(graph_.relations[k].to));
    }
    draw_frames();
    for (std::size_t k = 0; k < routes_.size(); ++k) draw_relation(k);
}

/// A frame keeps room for its title, and where a line leaves it, for the mark
/// that line has at the box inside: the frame's own line would cross it.
void BoxGraphDrawing::size_frames(DagGraph& dag, FlowDir dir) const {
    const auto around = [&](DagEnd end) {
        return end.is_cluster ? dag.clusters[static_cast<std::size_t>(end.index)].parent
                              : dag.node_cluster[static_cast<std::size_t>(end.index)];
    };
    std::vector<double> marks(dag.clusters.size(), 0.0);
    const auto keep = [&](DagEnd inside, DagEnd other, double mark) {
        const int frame = around(inside);
        if (frame < 0 || mark <= 0.0) return;
        for (int f = around(other); f >= 0; f = dag.clusters[static_cast<std::size_t>(f)].parent)
            if (f == frame) return;  // the line stays in it
        double& room = marks[static_cast<std::size_t>(frame)];
        room = std::max(room, mark);
    };
    for (const DagEdge& edge : dag.edges) {
        keep(edge.from, edge.to, edge.from_mark);
        keep(edge.to, edge.from, edge.to_mark);
    }
    const std::vector<FlowDir> dir_of = cluster_directions(dag, dir);
    for (std::size_t f = 0; f < dag.clusters.size(); ++f) {
        const Label& title = graph_.frames[f].title;
        const double band = title.empty() ? 0.0 : title.height() + 2.0 * kTitlePad;
        const double along = std::max(kFramePad, marks[f]);
        DagInsets& margin = dag.clusters[f].margin;
        if (upright(dir_of[f])) margin = {kFramePad, kFramePad, band + along, along};
        else margin = {along, along, band + kFramePad, kFramePad};
        margin.top = std::max(kFramePad, margin.top - (title.empty() ? 0.0 : kFramePad / 2.0));
        dag.clusters[f].min_width = title.width() + 2.0 * kFramePad;
    }
}

/// The lines at one side of a box stand next to each other, and so do the marks
/// at their ends: a box with many of them is as wide as they are.
void BoxGraphDrawing::size_for_lines(DagGraph& dag, FlowDir dir) {
    struct Lines {
        std::size_t leaving = 0, arriving = 0;
    };
    std::vector<Lines> lines(graph_.boxes.size());
    for (const DagEdge& edge : dag.edges) {
        if (edge.from == edge.to) continue;
        if (!edge.from.is_cluster) ++lines[static_cast<std::size_t>(edge.from.index)].leaving;
        if (!edge.to.is_cluster) ++lines[static_cast<std::size_t>(edge.to.index)].arriving;
    }
    const std::vector<FlowDir> dir_of = cluster_directions(dag, dir);
    const std::vector<double> loops = loop_sides(dag, dir);
    for (std::size_t i = 0; i < dag.nodes.size(); ++i) {
        const int frame = dag.node_cluster[i];
        const FlowDir flow = frame >= 0 ? dir_of[static_cast<std::size_t>(frame)] : dir;
        DagNodeSize& size = dag.nodes[i];
        double& across = upright(flow) ? size.w : size.h;
        double& along = upright(flow) ? size.h : size.w;
        across = std::max(across, kPerLine * static_cast<double>(std::max(lines[i].leaving, lines[i].arriving)));
        along = std::max(along, loops[i]);
        graph_.boxes[i].size = size;
    }
}

RectF BoxGraphDrawing::box(std::size_t i) const {
    const DagNodeSize size = graph_.boxes[i].size;
    const Point center = layout_.centers[i];
    return {center.x + margin_ - size.w / 2.0, center.y + margin_ - size.h / 2.0, size.w, size.h};
}

void BoxGraphDrawing::draw_frames() {
    std::vector<int> depth(graph_.frames.size(), 0);
    // A frame stands behind the one around it, so in their order each paints
    // over its parent.
    for (std::size_t f = 0; f < graph_.frames.size(); ++f) {
        const BoxGraph::Frame& frame = graph_.frames[f];
        if (frame.parent >= 0) depth[f] = depth[static_cast<std::size_t>(frame.parent)] + 1;
        const RectF& rect = layout_.cluster_rects[f];
        if (rect.w <= 0.0 || rect.h <= 0.0) {
            diagnose(options_, cworks::Diagnostic::Severity::Warning,
                     at_line(type_, frame.line, "'" + excerpt(frame.key) + "' is empty and was not drawn"));
            continue;
        }
        if (options_.regions != nullptr)
            options_.regions->push_back({frame.key, 2 /* HitRole::Group */, rect});
        ShapeStyle style;
        style.fill = frame.style.fill.value_or(colors_.grid.with_alpha(frame_tint(depth[f])));
        style.stroke = frame.style.stroke.value_or(colors_.entity_stroke);
        style.stroke_width = frame.style.stroke_width.value_or(1.0);
        if (frame.style.dash) style.dash = *frame.style.dash;
        canvas.rounded_rect(rect, 6.0, style);
        if (frame.title.empty()) continue;
        const RectF band{rect.x + kFramePad, rect.y + kTitlePad, rect.w - 2.0 * kFramePad,
                         frame.title.height()};
        titles_.push_back(title_place(band, frame.title.width(), routes_));
        frame.title.draw(canvas, {titles_.back().x, titles_.back().y},
                         text_color(frame.style, colors_.muted, colors_), HAlign::Left, VAlign::Top);
    }
}

void BoxGraphDrawing::draw_relation(std::size_t k) {
    const BoxGraph::Relation& relation = graph_.relations[k];
    const std::vector<Point>& route = routes_[k];
    if (route.size() < 2) {
        diagnose(options_, cworks::Diagnostic::Severity::Warning,
                 at_line(type_, relation.line,
                         "this relation joins a group with something inside it, or an empty group, "
                         "and was not drawn"));
        return;
    }
    if (options_.regions != nullptr) {
        double x0 = route[0].x, x1 = x0, y0 = route[0].y, y1 = y0;
        for (const Point& p : route) {
            x0 = std::min(x0, p.x);
            x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y);
            y1 = std::max(y1, p.y);
        }
        constexpr double kGrip = 5.0;  // so that a thin line can be hit
        DrawnRegion region{relation.key, 1 /* HitRole::Edge */,
                           RectF{x0 - kGrip, y0 - kGrip, x1 - x0 + 2.0 * kGrip, y1 - y0 + 2.0 * kGrip}};
        region.path = route;
        region.object_kind = relation.kind;
        options_.regions->push_back(std::move(region));
    }
    const Color color = colors_.entity_stroke;
    std::vector<Point> line = retract_end(route, reach(relation.to_mark));
    std::reverse(line.begin(), line.end());
    line = retract_end(std::move(line), reach(relation.from_mark));
    std::reverse(line.begin(), line.end());
    std::vector<RectF> gaps = titles_;
    for (const std::vector<RectF>* rects :
         {&layout_.label_rects, &layout_.from_label_rects, &layout_.to_label_rects})
        gaps.push_back((*rects)[k]);
    ShapeStyle style;
    style.stroke = color;
    style.stroke_width = kLineWidth;
    if (relation.dash) style.dash = *relation.dash;
    canvas.polyline_around(line, gaps, style);
    draw_mark(canvas, relation.from_mark, route.front(), unit(route.front(), route[1]), color);
    draw_mark(canvas, relation.to_mark, route.back(), unit(route.back(), route[route.size() - 2]), color);
    const auto write = [&](const Label& label, const RectF& rect) {
        label.draw(canvas, {rect.x + rect.w / 2.0, rect.y + rect.h / 2.0}, colors_.text);
    };
    write(relation.label, layout_.label_rects[k]);
    write(relation.from_label, layout_.from_label_rects[k]);
    write(relation.to_label, layout_.to_label_rects[k]);
}

double spacing(const FrontMatter& matter, std::string_view key, double fallback,
               const RenderOptions& options, std::string_view type) {
    constexpr double kFarthest = 1000.0;
    const std::optional<double> value = matter.number(key);
    if (!value) return fallback;
    if (*value >= 0.0 && *value <= kFarthest) return *value;
    diagnose(options, cworks::Diagnostic::Severity::Warning,
             std::string(type) + ": the configuration '" + std::string(key) +
                 "' is no distance from 0 to 1000 px (ignored)");
    return fallback;
}

std::optional<FlowDir> parse_direction(std::string_view word) {
    if (word == "TB" || word == "TD") return FlowDir::Down;
    if (word == "BT") return FlowDir::Up;
    if (word == "LR") return FlowDir::Right;
    if (word == "RL") return FlowDir::Left;
    return std::nullopt;
}

Font styled_font(const StyleProps& style, Font usual) {
    if (style.font_size) usual.size = *style.font_size;
    if (style.bold) usual.weight = *style.bold ? cplot::FontWeight::Bold : cplot::FontWeight::Normal;
    if (style.italic) usual.style = *style.italic ? cplot::FontStyle::Italic : cplot::FontStyle::Normal;
    return usual;
}

Color text_color(const StyleProps& style, Color usual, const DiagramStyle& colors) {
    if (style.text) return *style.text;
    return style.fill ? text_on(*style.fill, colors) : usual;
}

} // namespace cdiagram::detail
