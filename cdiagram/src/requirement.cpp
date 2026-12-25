// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Requirement diagram (`requirementDiagram`): SysML requirements and
// elements with their fields and typed relationships, laid out with the
// layered engine.

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <cworks/app_error.hpp>
#include <cworks/text.hpp>

#include "builders.hpp"
#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "dag_layout.hpp"
#include "diagnostics.hpp"
#include "label.hpp"
#include "links.hpp"
#include "source.hpp"
#include "style.hpp"
#include "styleprops.hpp"

namespace cdiagram::detail {

namespace {

constexpr const char* kType = "requirementDiagram";
constexpr double kWrapWidth = 220.0; ///< of a name or a field

struct Field {
    std::string text; ///< `Risk: High`, source text of a label
    std::size_t line = 0;
};

struct Node {
    std::string name;
    std::string stereotype; ///< empty while the node was only referred to
    std::vector<Field> fields;
    std::size_t line = 0;   ///< where it was first named
};

struct Relation {
    std::size_t from = 0;
    std::size_t to = 0;
    std::string type;
    std::size_t line = 0;
};

struct Model {
    std::vector<Node> nodes;
    std::vector<Relation> relations;
    StyleSheet styles;  ///< classDef / class / ::: / style
    LinkTable links;    ///< requirement/element name -> hyperlink (click …)
    FlowDir direction = FlowDir::Down;
};

/// The kinds of box and how each is titled.
constexpr std::pair<std::string_view, std::string_view> kKinds[] = {
    {"requirement", "Requirement"},
    {"functionalRequirement", "Functional Requirement"},
    {"interfaceRequirement", "Interface Requirement"},
    {"performanceRequirement", "Performance Requirement"},
    {"physicalRequirement", "Physical Requirement"},
    {"designConstraint", "Design Constraint"},
    {"element", "Element"}};

/// True when `word` is one of the seven SysML relationships Mermaid defines.
/// Requiring one keeps a stray line that merely contains ` - ` from making up
/// boxes.
bool is_relation(std::string_view word) {
    static constexpr std::string_view kWords[] = {"contains", "copies",  "derives", "satisfies",
                                                  "verifies", "refines", "traces"};
    return std::find(std::begin(kWords), std::end(kWords), word) != std::end(kWords);
}

/// Position of `what` outside of double quotes, or npos.
std::size_t find_unquoted(std::string_view text, std::string_view what, std::size_t from = 0) {
    bool quoted = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '"') quoted = !quoted;
        if (!quoted && i >= from && text.compare(i, what.size(), what) == 0) return i;
    }
    return std::string_view::npos;
}

/// Names and fields are Markdown in this diagram without being marked as such.
std::string markdown(const std::string& text) { return "`" + text + "`"; }

class Reader {
public:
    explicit Reader(const RenderOptions& options) : options_(options) {}

    Model read(const Document& source) {
        static const std::vector<std::string> kKnown = {
            "requirement", "functionalRequirement", "interfaceRequirement",
            "performanceRequirement", "physicalRequirement", "designConstraint", "element",
            "direction", "classDef", "class", "style", "click"};
        for_each_statement(source, options_, kKnown,
                           [&](const SourceLine& line) { return statement(line); });
        if (block_)
            warn(model_.nodes[*block_].line,
                 "the '{' of '" + excerpt(model_.nodes[*block_].name) + "' is never closed");
        if (model_.nodes.empty())
            throw Error(cworks::validation_failed("requirementDiagram: no requirements"));
        model_.styles.report_undefined(options_, kType);
        for (const Node& node : model_.nodes)
            if (node.stereotype.empty())
                warn(node.line, "'" + excerpt(node.name) +
                                    "' is no requirement or element of this diagram "
                                    "(drawn as an empty box)");
        return std::move(model_);
    }

private:
    void warn(std::size_t line, const std::string& message) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning, at_line(kType, line, message));
    }

    std::size_t node(const std::string& written, std::size_t line) {
        const std::string name = unquote(cworks::trim(written));
        const auto [found, added] = index_.emplace(name, model_.nodes.size());
        if (added) model_.nodes.push_back({name, "", {}, line});
        return found->second;
    }

    bool statement(const SourceLine& line) {
        const std::string& text = line.text;
        if (block_) {
            fields(text, line.number);
            return true;
        }
        if (read_click_statement(line, options_, kType, model_.links)) return true;
        if (starts_word(text, "direction")) {
            const std::string where = cworks::trim(text.substr(9));
            once_(options_, kType, line.number, "direction");
            if (where == "TB" || where == "TD") model_.direction = FlowDir::Down;
            else if (where == "BT") model_.direction = FlowDir::Up;
            else if (where == "LR") model_.direction = FlowDir::Right;
            else if (where == "RL") model_.direction = FlowDir::Left;
            else diagnose_unsupported(options_, kType, line.number, "direction " + where,
                                      "expects TB, BT, LR or RL");
            return true;
        }
        if (parse_style_statement(text, model_.styles, options_, kType, line.number)) return true;
        return definition(line) || relation(line) || annotation(line);
    }

    /// `<kind> <name>[:::class] {`, with fields on the same line or on those
    /// that follow.
    bool definition(const SourceLine& line) {
        const std::size_t brace = find_unquoted(line.text, "{");
        if (brace == std::string::npos) return false;
        const std::string head = cworks::trim(line.text.substr(0, brace));
        const std::size_t space = head.find_first_of(" \t");
        if (space == std::string::npos) return false;
        const std::string word = head.substr(0, space);
        const auto kind = std::find_if(std::begin(kKinds), std::end(kKinds),
                                       [&](const auto& known) { return known.first == word; });
        if (kind == std::end(kKinds)) return false;
        const std::size_t index = name_with_classes(head.substr(space), line.number);
        Node& defined = model_.nodes[index];
        if (!defined.stereotype.empty())
            warn(line.number, "'" + excerpt(defined.name) + "' is defined twice; the fields add up");
        defined.stereotype = kind->second;
        block_ = index;
        fields(line.text.substr(brace + 1), line.number);
        return true;
    }

    /// `name:::class`, alone on its line.
    bool annotation(const SourceLine& line) {
        if (find_unquoted(line.text, ":::") == std::string::npos ||
            line.text.find_first_of("{}<>") != std::string::npos)
            return false;
        name_with_classes(line.text, line.number);
        return true;
    }

    std::size_t name_with_classes(const std::string& text, std::size_t line) {
        const std::size_t mark = find_unquoted(text, ":::");
        const std::size_t index = node(text.substr(0, mark), line);
        if (mark != std::string::npos)
            assign_annotations(model_.nodes[index].name + text.substr(mark), model_.styles, line);
        return index;
    }

    /// The fields in one line of a block, and the brace that closes it.
    void fields(const std::string& text, std::size_t line) {
        const std::size_t close = find_unquoted(text, "}");
        const std::string one = cworks::trim(text.substr(0, close));
        if (!one.empty()) field(one, line);
        if (close == std::string::npos) return;
        block_.reset();
        if (const std::string rest = cworks::trim(text.substr(close + 1)); !rest.empty())
            warn(line, "'" + excerpt(rest) + "' after the closing brace is not read");
    }

    void field(const std::string& text, std::size_t line) {
        struct Key {
            std::string_view key, title;
            std::initializer_list<std::string_view> values;
        };
        static const Key kKeys[] = {
            {"id", "ID", {}},
            {"text", "Text", {}},
            {"risk", "Risk", {"low", "medium", "high"}},
            {"verifymethod", "Verification", {"analysis", "inspection", "test", "demonstration"}},
            {"type", "Type", {}},
            {"docref", "Doc Ref", {}}};
        const std::size_t colon = text.find(':');
        const std::string key = lowercase(cworks::trim(text.substr(0, colon)));
        const auto known = std::find_if(std::begin(kKeys), std::end(kKeys),
                                        [&](const Key& one) { return one.key == key; });
        if (colon == std::string::npos || known == std::end(kKeys)) {
            diagnose_unrecognized(options_, kType, line, text,
                                  {"id", "text", "risk", "verifymethod", "type", "docref"});
            return;
        }
        const std::string value = unquote(cworks::trim(text.substr(colon + 1)));
        const std::string lower = lowercase(value);
        if (known->values.size() != 0 &&
            std::find(known->values.begin(), known->values.end(), lower) == known->values.end())
            warn(line, "'" + excerpt(value) + "' is no value that " + key + " has in SysML");
        if (value.empty()) return;
        model_.nodes[*block_].fields.push_back({std::string(known->title) + ": " + value, line});
    }

    /// `a - type -> b` or `b <- type - a`.
    bool relation(const SourceLine& line) {
        const std::string& text = line.text;
        std::string from, to, type;
        if (const std::size_t back = find_unquoted(text, "<-"); back != std::string::npos) {
            const std::size_t dash = find_unquoted(text, "-", back + 2);
            if (dash == std::string::npos) return false;
            to = text.substr(0, back);
            type = text.substr(back + 2, dash - back - 2);
            from = text.substr(dash + 1);
        } else {
            // The word before the arrow names the relation; the name before
            // it may hold dashes of its own.
            std::size_t head = find_unquoted(text, "->");
            std::size_t after = head + 2;
            if (head == std::string::npos) {
                head = text.rfind(" - ");
                after = head + 3;
            }
            if (head == std::string::npos || head == 0) return false;
            const std::string left = text.substr(0, head);
            const std::size_t dash = left.rfind('-');
            if (dash == std::string::npos) return false;
            from = left.substr(0, dash);
            type = left.substr(dash + 1);
            to = text.substr(after);
        }
        type = cworks::trim(type);
        if (cworks::trim(from).empty() || cworks::trim(to).empty() || !is_relation(type))
            return false;
        const std::size_t a = node(from, line.number);
        const std::size_t b = node(to, line.number);
        model_.relations.push_back({a, b, type, line.number});
        return true;
    }

    const RenderOptions& options_;
    Model model_;
    std::map<std::string, std::size_t, std::less<>> index_;
    OncePerDiagram once_;
    std::optional<std::size_t> block_; ///< the node whose braces are open
};

/// A box measured: its titles, and its fields under a line.
struct Box {
    Label stereotype;
    Label name;
    std::vector<Label> fields;
    double head_h = 0.0;
    DagNodeSize size;
};

} // namespace

cplot::Scene build_requirement(const Document& source, const RenderOptions& options) {
    const DiagramStyle sty = style_for(options);
    const Model model = Reader(options).read(source);
    const Font font = options.theme.base_font();
    const Font name_font = font.with_weight(cplot::FontWeight::Bold);
    const Font small = font.with_size(font.size - 1.0);
    constexpr double kPad = 12.0;

    std::vector<Box> boxes;
    std::vector<DagNodeSize> sizes;
    for (const Node& node : model.nodes) {
        const LabelSite site{&options, kType, node.line};
        Box box;
        if (!node.stereotype.empty())
            box.stereotype = Label(literal_label("\xC2\xAB" + node.stereotype + "\xC2\xBB"), {small});
        box.name = make_label(markdown(node.name), site, {name_font, kWrapWidth});
        double w = std::max(box.stereotype.width(), box.name.width());
        box.head_h = box.stereotype.height() + box.name.height() + 12.0;
        double h = box.head_h;
        for (const Field& field : node.fields) {
            box.fields.push_back(
                make_label(markdown(field.text), {&options, kType, field.line},
                           {small, kWrapWidth}));
            w = std::max(w, box.fields.back().width());
            h += box.fields.back().height();
        }
        if (!box.fields.empty()) h += 12.0;
        box.size = {w + 2.0 * kPad, h};
        sizes.push_back(box.size);
        boxes.push_back(std::move(box));
    }
    const auto relation_label = [](const Relation& r) { return "\xC2\xAB" + r.type + "\xC2\xBB"; };
    std::vector<DagEdge> edges;
    for (const Relation& r : model.relations) {
        DagEdge edge{static_cast<int>(r.from), static_cast<int>(r.to)};
        edge.line = r.line;
        edge.label = {text_width(relation_label(r), small), small.size * 1.35};
        edges.push_back(edge);
    }

    DagParams params;
    params.dir = model.direction;
    params.type = kType;
    DagGraph graph{sizes, edges, {}, {}};
    for (const Node& node : model.nodes) graph.node_lines.push_back(node.line);
    DagResult layout = layout_dag(graph, params);
    // A box at which many relations end is as long as they need.
    if (const std::vector<DagNodeSize> missing = missing_room(graph, params, layout); !missing.empty()) {
        for (std::size_t i = 0; i < missing.size(); ++i) {
            boxes[i].size = {sizes[i].w + missing[i].w, sizes[i].h + missing[i].h};
            graph.nodes[i] = sizes[i] = boxes[i].size;
        }
        layout = {};  // its lines can be megabytes
        layout = layout_dag(graph, params);
    }

    const double margin = 24.0;
    Canvas canvas;
    canvas.background = sty.page;
    canvas.width = layout.width + 2.0 * margin;
    canvas.height = layout.height + 2.0 * margin;
    const auto shift = [&](Point p) { return Point{p.x + margin, p.y + margin}; };
    const auto shift_rect = [&](RectF r) { return RectF{r.x + margin, r.y + margin, r.w, r.h}; };
    const Color line_color = sty.entity_stroke;

    for (std::size_t k = 0; k < model.relations.size(); ++k) {
        const Relation& r = model.relations[k];
        std::vector<Point> route = std::move(layout.routes[k]);
        if (route.size() < 2) continue;
        for (Point& p : route) p = shift(p);
        route = clip_route(std::move(route), shift(layout.centers[r.from]), sizes[r.from].w,
                           sizes[r.from].h, shift(layout.centers[r.to]), sizes[r.to].w,
                           sizes[r.to].h);
        const RectF label_rect = shift_rect(layout.label_rects[k]);
        if (options.regions != nullptr) {
            double x0 = route.front().x, x1 = x0, y0 = route.front().y, y1 = y0;
            for (const Point& p : route) {
                x0 = std::min(x0, p.x);
                x1 = std::max(x1, p.x);
                y0 = std::min(y0, p.y);
                y1 = std::max(y1, p.y);
            }
            constexpr double kGrip = 5.0; // a thin line is hard to point at
            DrawnRegion region{"#" + std::to_string(k), 1 /* HitRole::Edge */,
                               RectF{x0 - kGrip, y0 - kGrip, x1 - x0 + 2.0 * kGrip,
                                     y1 - y0 + 2.0 * kGrip}};
            region.path = route;
            region.line = r.line;
            options.regions->push_back(std::move(region));
        }
        ShapeStyle line;
        line.stroke = line_color;
        line.stroke_width = 1.3;
        const Point tip = route.back();
        const Point before = route[route.size() - 2];
        if (r.type == "contains") {
            // SysML's containment: a solid line from a circled cross at the
            // whole; every other relation is a dashed arrow.
            constexpr double kRadius = 6.0;
            std::vector<Point> reversed(route.rbegin(), route.rend());
            const Point at = retract_end(reversed, kRadius).back();
            canvas.polyline_around(retract_end(route, 8.0), {label_rect}, line);
            ShapeStyle circle = line;
            circle.fill = sty.label_mask;
            canvas.circle(at, kRadius, circle);
            canvas.line({at.x - kRadius, at.y}, {at.x + kRadius, at.y}, line);
            canvas.line({at.x, at.y - kRadius}, {at.x, at.y + kRadius}, line);
        } else {
            line.dash = cplot::DashPattern{{5.0, 3.0}};
            canvas.polyline_around(retract_end(route, 8.0), {label_rect}, line);
        }
        canvas.arrow_head(tip, before, 9.0, 8.0, line_color);
        canvas.text_in(label_rect, relation_label(r), small, sty.muted);
    }

    for (std::size_t i = 0; i < model.nodes.size(); ++i) {
        const Node& node = model.nodes[i];
        const Box& box = boxes[i];
        const Point c = shift(layout.centers[i]);
        const RectF frame{c.x - box.size.w / 2.0, c.y - box.size.h / 2.0, box.size.w, box.size.h};
        const StyleProps props = model.styles.resolve(node.name);
        ShapeStyle body;
        body.fill = props.fill.value_or(sty.entity_fill);
        body.stroke = props.stroke.value_or(sty.node_stroke);
        body.stroke_width = props.stroke_width.value_or(1.0);
        if (props.dash) body.dash = *props.dash;
        canvas.rect(frame, body);
        // The author's text colour, or one that reads well on the author's fill.
        const Color text = props.text.value_or(props.fill ? text_on(*props.fill, sty) : sty.text);
        const Color quiet = props.text || props.fill ? text : sty.muted;
        if (options.regions != nullptr)
            options.regions->push_back({node.name, 0 /* HitRole::Node */, frame});
        if (const LinkDirective* link = find_link(model.links, {node.name}))
            canvas.add_link(frame, link->href, link->title, link->target);
        double y = frame.y + 6.0;
        box.stereotype.draw(canvas, {c.x, y}, quiet, HAlign::Center, VAlign::Top);
        y += box.stereotype.height();
        box.name.draw(canvas, {c.x, y}, text, HAlign::Center, VAlign::Top);
        if (box.fields.empty()) continue;
        y = frame.y + box.head_h;
        ShapeStyle rule;
        rule.stroke = *body.stroke;
        rule.stroke_width = 1.0;
        canvas.line({frame.x, y}, {frame.x + frame.w, y}, rule);
        y += 6.0;
        for (const Label& field : box.fields) {
            field.draw(canvas, {frame.x + kPad, y}, text, HAlign::Left, VAlign::Top);
            y += field.height();
        }
    }
    return canvas.bake();
}

} // namespace cdiagram::detail
