// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Mindmap (`mindmap`): a tree of ideas written by indentation, drawn from
// left to right and coloured by the branches of its root. A tree needs no
// general graph layout: every node stands in the middle of what it leads to.
// Deterministic, linear in the number of nodes, and without recursion, so
// depth costs nothing.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <ckplots/math.hpp>
#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "links.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

constexpr const char* kType = "mindmap";

enum class Shape { Round, Circle, Rect, Hexagon, Cloud, Bang };

struct Node {
    std::string id;
    std::string text; ///< source text of the label
    Shape shape = Shape::Round;
    int parent = -1;
    std::size_t depth = 0;
    std::size_t branch = 0; ///< which of the root's subtrees; meaningless for the root
    std::size_t line = 0;
};

struct Mindmap {
    std::vector<Node> nodes; ///< parents before their children
    LinkTable links;         ///< node id or label -> hyperlink (click …)
};

/// `id((label))`, `id[label]`, `id(label)`, `id{{label}}`, `id)label(`,
/// `id))label((` or just the label.
void read_shape(const std::string& text, Node& node) {
    struct Delimiters {
        std::string_view open, close;
        Shape shape;
    };
    // The longer ones first: every `((` begins with a `(`.
    static constexpr Delimiters kShapes[] = {
        {"((", "))", Shape::Circle},  {"{{", "}}", Shape::Hexagon}, {"))", "((", Shape::Bang},
        {"[", "]", Shape::Rect},      {"(", ")", Shape::Round},     {")", "(", Shape::Cloud}};
    const std::size_t first = text.find_first_of("([{)");
    if (first != std::string::npos)
        for (const Delimiters& shape : kShapes) {
            if (text.compare(first, shape.open.size(), shape.open) != 0 ||
                !text.ends_with(shape.close) ||
                text.size() < first + shape.open.size() + shape.close.size())
                continue;
            node.id = cworks::trim(text.substr(0, first));
            node.text = cworks::trim(text.substr(
                first + shape.open.size(),
                text.size() - first - shape.open.size() - shape.close.size()));
            node.shape = shape.shape;
            return;
        }
    node.id = node.text = text;
}

Mindmap parse_mindmap(const Document& source, const RenderOptions& options) {
    static const std::vector<std::string> kKnown = {"::icon", ":::", "click"};
    Mindmap out;
    std::vector<std::pair<std::size_t, int>> path; ///< indent and index, root to last node
    std::size_t branches = 0;
    for_each_statement(source, options, kKnown, [&](const SourceLine& line) {
        if (read_click_statement(line, options, kType, out.links)) return true;
        std::string text = line.text;
        // Decorations of the node above. They must not become nodes: neither
        // the page's icon fonts nor its style sheet exist here.
        if (text.starts_with("::icon")) {
            diagnose_unsupported(options, kType, line.number, "::icon",
                                 "a picture has no icon font to take it from");
            return true;
        }
        if (const std::size_t mark = text.find(":::"); mark != std::string::npos &&
            text.find_first_of("])}(", mark) == std::string::npos) {
            diagnose_unsupported(options, kType, line.number, cworks::trim(text.substr(mark)),
                                 "its class is defined by the page, not by the diagram");
            text = cworks::trim(text.substr(0, mark));
            if (text.empty()) return true;
        }
        if (text.front() == ':') return false;
        Node node;
        read_shape(text, node);
        node.line = line.number;
        while (!path.empty() && path.back().first >= line.indent) path.pop_back();
        node.parent = path.empty() ? -1 : path.back().second;
        node.depth = path.size();
        // Which node this one belongs to is for the author to say. Until then
        // it begins a tree of its own, so that nothing of the map is missing.
        if (node.parent < 0 && !out.nodes.empty())
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     at_line(kType, line.number,
                             "a mindmap has one root, and '" + excerpt(node.text) +
                                 "' is not indented under '" + excerpt(out.nodes.front().text) +
                                 "' (drawn as a tree of its own; Mermaid refuses it)"));
        if (node.depth == 1)
            node.branch = branches++;
        else if (node.depth > 1)
            node.branch = out.nodes[static_cast<std::size_t>(node.parent)].branch;
        path.push_back({line.indent, static_cast<int>(out.nodes.size())});
        out.nodes.push_back(std::move(node));
        return true;
    });
    if (out.nodes.empty()) throw Error(cworks::validation_failed("mindmap: no nodes"));
    return out;
}

struct Box {
    double w = 0.0;
    double h = 0.0;
    Point center;
};

/// The room a node of this shape needs around its text.
Box size_of(Shape shape, const Label& label) {
    const double w = label.width(), h = label.height();
    switch (shape) {
    case Shape::Circle: {
        // Up to a multiple of 1/4 px, so that no rounding of the square root
        // can move a coordinate.
        const double across = std::ceil(ckplots::math::hypot(w, h) * 4.0) / 4.0 + 14.0;
        return {across, across, {}};
    }
    // The text lies inside the ellipse that the bumps or spikes stand on.
    case Shape::Cloud:
    case Shape::Bang: return {w * 1.5 + 16.0, h * 2.0 + 16.0, {}};
    case Shape::Hexagon: return {w + 40.0, h + 14.0, {}};
    case Shape::Round:
    case Shape::Rect: break;
    }
    return {w + 24.0, h + 14.0, {}};
}

/// The point of the ellipse inscribed in `box`, made smaller by `scale`, at an
/// angle clockwise from the right.
Point on_ellipse(const RectF& box, double degrees, double scale) {
    double sine = 0.0, cosine = 0.0;
    ckplots::math::sincos_deg(degrees, sine, cosine);
    return {box.x + box.w / 2.0 + cosine * box.w / 2.0 * scale,
            box.y + box.h / 2.0 + sine * box.h / 2.0 * scale};
}

/// A cloud: bumps that reach the ellipse inscribed in `box` from inside. One of
/// them does so exactly at the left and one at the right, where the branches
/// arrive.
cplot::PathItem cloud(const RectF& box, const ShapeStyle& style) {
    constexpr int kCount = 12;
    constexpr double kStep = 360.0 / kCount;
    constexpr double kInner = 0.84;
    cplot::PathItem path;
    path.style = style;
    cplot::SubPath outline;
    outline.start = on_ellipse(box, -kStep / 2.0, kInner);
    for (int i = 0; i < kCount; ++i) {
        const Point a = on_ellipse(box, kStep * (i - 0.5), kInner);
        const Point b = i + 1 == kCount ? outline.start : on_ellipse(box, kStep * (i + 0.5), kInner);
        const Point top = on_ellipse(box, kStep * i, 1.0);
        // A cubic with both control points moved by d passes d·3/4 from the
        // middle of its chord.
        const Point d{(top.x - (a.x + b.x) / 2.0) * 4.0 / 3.0,
                      (top.y - (a.y + b.y) / 2.0) * 4.0 / 3.0};
        cplot::PathSegment segment;
        segment.curve = true;
        segment.c1 = {a.x + d.x, a.y + d.y};
        segment.c2 = {b.x + d.x, b.y + d.y};
        segment.to = b;
        outline.segments.push_back(segment);
    }
    outline.closed = true;
    path.subpaths.push_back(std::move(outline));
    return path;
}

/// A bang: a star whose tips lie on the same ellipse, two of them at the left
/// and at the right.
std::vector<Point> bang(const RectF& box) {
    constexpr int kTips = 16;
    constexpr double kStep = 360.0 / kTips;
    std::vector<Point> out;
    for (int i = 0; i < kTips; ++i) {
        out.push_back(on_ellipse(box, kStep * i, 1.0));
        out.push_back(on_ellipse(box, kStep * (i + 0.5), 0.8));
    }
    return out;
}

void draw_shape(Canvas& canvas, Shape shape, const Box& box, const ShapeStyle& style) {
    const RectF rect{box.center.x - box.w / 2.0, box.center.y - box.h / 2.0, box.w, box.h};
    switch (shape) {
    case Shape::Circle: canvas.circle(box.center, box.w / 2.0, style); return;
    case Shape::Rect: canvas.rect(rect, style); return;
    case Shape::Hexagon: {
        const double k = std::min(14.0, box.h / 2.0);
        const double right = rect.x + rect.w, bottom = rect.y + rect.h;
        canvas.polygon({{rect.x + k, rect.y}, {right - k, rect.y}, {right, box.center.y},
                        {right - k, bottom}, {rect.x + k, bottom}, {rect.x, box.center.y}},
                       style);
        return;
    }
    case Shape::Cloud: canvas.path(cloud(rect, style)); return;
    case Shape::Bang: canvas.polygon(bang(rect), style); return;
    case Shape::Round: canvas.rounded_rect(rect, std::min(box.h / 2.0, 20.0), style); return;
    }
}

/// Place the nodes: each to the right of its parent, in the middle of the
/// stack of its own subtrees. Every subtree has a stretch of the height to
/// itself, so nothing in it can meet a node of another. Returns the size of
/// the whole.
Box place(const std::vector<Node>& nodes, std::vector<Box>& boxes) {
    constexpr double kGap = 46.0;
    constexpr double kRowGap = 14.0;
    std::vector<double> stack(nodes.size(), 0.0); ///< height of a node's children together
    // Children come after their parent, so from the end every node finds the
    // heights of its own ones added up.
    const auto height = [&](std::size_t i) { return std::max(boxes[i].h, stack[i] - kRowGap); };
    for (std::size_t i = nodes.size(); i-- > 0;)
        if (nodes[i].parent >= 0)
            stack[static_cast<std::size_t>(nodes[i].parent)] += height(i) + kRowGap;

    std::vector<double> next(nodes.size(), 0.0); ///< where the next child's space begins
    double roots = 0.0, right = 0.0;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const bool root = nodes[i].parent < 0;
        const std::size_t parent = root ? 0 : static_cast<std::size_t>(nodes[i].parent);
        double& top = root ? roots : next[parent];
        const double left = root ? 0.0 : boxes[parent].center.x + boxes[parent].w / 2.0 + kGap;
        const double h = height(i);
        const double middle = top + h / 2.0;
        boxes[i].center = {left + boxes[i].w / 2.0, middle};
        right = std::max(right, left + boxes[i].w);
        next[i] = middle - (stack[i] - kRowGap) / 2.0;
        top += h + kRowGap;
    }
    return {right, roots - kRowGap, {}};
}

} // namespace

cplot::Scene build_mindmap(const Document& source, const RenderOptions& options) {
    const DiagramStyle sty = style_for(options);
    const FrontMatter matter(source, options, kType);
    const Mindmap map = parse_mindmap(source, options);
    const std::vector<Node>& nodes = map.nodes;
    const Font font = options.theme.base_font();
    const double wrap = matter.wrap_width("maxNodeWidth", 200.0);
    bool by_depth = false;
    if (const std::optional<std::string> color_by = matter.text("colorBy")) {
        by_depth = *color_by == "depth";
        if (!by_depth && *color_by != "branch")
            diagnose_unsupported(options, kType, 1, "colorBy: " + *color_by,
                                 "expects branch or depth");
    }

    std::vector<Label> labels;
    std::vector<Box> boxes;
    for (const Node& node : nodes) {
        labels.push_back(make_label(node.text, {&options, kType, node.line},
                                    {node.depth == 0 ? font.with_weight(cplot::FontWeight::Bold)
                                                     : font,
                                     wrap, LongWords::Keep, 0.0}));
        boxes.push_back(size_of(node.shape, labels.back()));
    }
    const Box size = place(nodes, boxes);

    const double margin = 22.0;
    Canvas canvas;
    canvas.background = sty.page;
    canvas.width = size.w + 2.0 * margin;
    canvas.height = size.h + 2.0 * margin;
    for (Box& box : boxes) box.center = {box.center.x + margin, box.center.y + margin};

    const auto color_of = [&](const Node& node) {
        if (node.depth == 0) return sty.node_stroke;
        return sty.series(by_depth ? node.depth - 1 : node.branch);
    };

    // The branches, behind the nodes: from the right side of the parent to the
    // left side of the child, which every shape reaches exactly.
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].parent < 0) continue;
        const Box& from = boxes[static_cast<std::size_t>(nodes[i].parent)];
        const Point a{from.center.x + from.w / 2.0, from.center.y};
        const Point b{boxes[i].center.x - boxes[i].w / 2.0, boxes[i].center.y};
        cplot::PathItem branch;
        branch.style.stroke = color_of(nodes[i]);
        branch.style.stroke_width = 1.6;
        branch.style.cap = cplot::LineCap::Round;
        cplot::SubPath line;
        line.start = a;
        cplot::PathSegment segment;
        // Level where it leaves and where it arrives.
        const double middle = b.x - (b.x - a.x) / 2.0;
        segment.curve = a.y != b.y;
        segment.c1 = {middle, a.y};
        segment.c2 = {middle, b.y};
        segment.to = b;
        line.segments.push_back(segment);
        branch.subpaths.push_back(std::move(line));
        canvas.path(std::move(branch));
    }

    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const Node& node = nodes[i];
        const Box& box = boxes[i];
        const Color color = color_of(node);
        ShapeStyle style;
        style.fill = color.with_alpha(node.depth == 0 ? 0.28 : 0.14);
        style.stroke = color;
        style.stroke_width = node.depth == 0 ? 1.8 : 1.2;
        style.join = cplot::LineJoin::Round;
        const RectF bounds{box.center.x - box.w / 2.0, box.center.y - box.h / 2.0, box.w, box.h};
        // Where this node was drawn, so it can be selected. The box is the
        // hit area for every shape, including the circle: a reader aiming at
        // a node means the node, not the difference between its silhouette
        // and the rectangle around it.
        if (options.regions != nullptr)
            options.regions->push_back({"#" + std::to_string(i), 0 /* HitRole::Node */, bounds,
                                        {}, {}, {}, node.line});
        draw_shape(canvas, node.shape, box, style);
        labels[i].draw(canvas, box.center, sty.text);
        if (const LinkDirective* link = find_link(map.links, {node.id, node.text, labels[i].text()}))
            canvas.add_link(bounds, link->href, link->title, link->target);
    }
    return canvas.bake();
}

} // namespace cdiagram::detail
