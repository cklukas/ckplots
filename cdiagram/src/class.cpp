// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Class diagram (`classDiagram`): the boxes with their compartments, the rings
// of interfaces, and the notes. What they are joined by, and the frames of the
// namespaces, is drawn by box_graph.cpp.

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "box_graph.hpp"
#include "builders.hpp"
#include "canvas.hpp"
#include "class_model.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

constexpr double kPadX = 10.0;
constexpr double kRingRadius = 7.0;  ///< of an interface
constexpr double kRingGap = 4.0;     ///< between the ring and its name
constexpr double kNotePad = 8.0;
constexpr double kNameWrap = 260.0;
constexpr double kMemberWrap = 420.0;
constexpr double kLabelWrap = 200.0;
constexpr double kEndLabelWrap = 120.0;

/// A class as its texts, measured.
struct ClassBox {
    StyleProps style;
    std::vector<Label> head;  ///< annotations, then the name
    std::vector<Label> attributes;
    std::vector<Label> methods;
    bool compartments = true;
    DagNodeSize size{};
};

double height_of(const std::vector<Label>& labels) {
    double height = 0.0;
    for (const Label& label : labels) height += label.height();
    return height;
}

class ClassDrawing {
public:
    ClassDrawing(const Document& source, const RenderOptions& options)
        : options_(options), matter_(source, options, "class"),
          model_(uml::parse(source, options, matter_.boolean("hierarchicalNamespaces").value_or(true))),
          type_(source.type_name()), colors_(style_for(options)), font_(options.theme.base_font()),
          bold_(font_.with_weight(cplot::FontWeight::Bold)) {}

    cplot::Scene draw() {
        const bool hide_empty = matter_.boolean("hideEmptyMembersBox").value_or(false);
        pad_y_ = spacing(matter_, "padding", 5.0, options_, type_);
        BoxGraph graph;
        // Boxes of the graph in this order: classes, interfaces, notes.
        for (const uml::Class& one : model_.classes) {
            boxes_.push_back(measure(one, hide_empty));
            graph.boxes.push_back({one.name, {}, boxes_.back().size, one.space, one.line});
        }
        for (const uml::Interface& one : model_.interfaces) {
            rings_.push_back(Label(literal_label(uml::with_generics(one.name, "<", ">")), {font_}));
            graph.boxes.push_back({one.name, "interface", ring_size(rings_.back()), one.space, one.line});
        }
        for (const uml::Note& note : model_.notes) {
            notes_.push_back(make_label(note.text, site(note.line), {font_, kLabelWrap}));
            const Label& text = notes_.back();
            graph.boxes.push_back({"note" + std::to_string(notes_.size() - 1), "note",
                                   {text.width() + 2.0 * kNotePad, text.height() + 2.0 * kNotePad},
                                   note.target < 0 ? note.space
                                                   : model_.classes[static_cast<std::size_t>(note.target)].space,
                                   note.line});
        }
        join(graph);
        for (const uml::Namespace& space : model_.spaces) {
            BoxGraph::Frame frame;
            frame.key = space.path;
            frame.parent = space.parent;
            frame.style = model_.space_styles.resolve(space.path, false);
            frame.title = FrameTitle(parse_label(space.label.value_or(space.name), site(space.line)),
                                     {styled_font(frame.style, font_)});
            frame.line = space.line;
            graph.frames.push_back(std::move(frame));
        }

        BoxGraphStyle style;
        style.dir = model_.dir;
        style.margin = spacing(matter_, "diagramPadding", style.margin, options_, type_);
        style.node_sep = spacing(matter_, "nodeSpacing", style.node_sep, options_, type_);
        style.rank_sep = spacing(matter_, "rankSpacing", style.rank_sep, options_, type_);
        BoxGraphDrawing drawing(std::move(graph), style, options_, type_);
        for (std::size_t i = 0; i < boxes_.size(); ++i)
            draw_class(drawing.canvas, model_.classes[i], boxes_[i], drawing.box(i));
        for (std::size_t i = 0; i < rings_.size(); ++i)
            draw_interface(drawing.canvas, i, drawing.box(boxes_.size() + i));
        for (std::size_t i = 0; i < notes_.size(); ++i)
            draw_note(drawing.canvas, i, drawing.box(boxes_.size() + rings_.size() + i));
        return drawing.canvas.bake();
    }

private:
    LabelSite site(std::size_t line) const { return {&options_, type_, line}; }

    ClassBox measure(const uml::Class& one, bool hide_empty) const {
        ClassBox box;
        box.style = model_.styles.resolve(one.name);
        const Font font = styled_font(box.style, font_);
        for (const std::string& annotation : one.annotations)
            box.head.push_back(make_label("«" + annotation + "»", site(one.line), {font, kNameWrap}, kFreeText));
        const LabelStyle name_style{styled_font(box.style, bold_), kNameWrap};
        if (one.label) {
            box.head.push_back(make_label(*one.label, site(one.line), name_style));
        } else {
            std::string name = one.name;
            if (!one.generic.empty()) name += "<" + uml::with_generics(one.generic, "<", ">") + ">";
            box.head.push_back(Label(literal_label(name), name_style));
        }
        const auto members = [&](const std::vector<uml::Member>& from, std::vector<Label>& to) {
            for (const uml::Member& member : from) {
                RichText text = parse_label(member.text, site(member.line), kFreeText);
                for (RichLine& line : text.lines)
                    for (TextRun& run : line) {
                        run.style.underline = run.style.underline || member.is_static;
                        run.style.italic = run.style.italic || member.is_abstract;
                    }
                to.push_back(Label(text, {font, kMemberWrap}));
            }
        };
        members(one.attributes, box.attributes);
        members(one.methods, box.methods);
        box.compartments = !hide_empty || !box.attributes.empty() || !box.methods.empty();
        for (const std::vector<Label>* part : {&box.head, &box.attributes, &box.methods})
            for (const Label& label : *part) box.size.w = std::max(box.size.w, label.width());
        box.size.w += 2.0 * kPadX;
        box.size.h = height_of(box.head) + 2.0 * pad_y_ + 2.0;
        if (box.compartments)
            box.size.h += height_of(box.attributes) + height_of(box.methods) + 4.0 * pad_y_;
        return box;
    }

    bool upright() const { return model_.dir == FlowDir::Down || model_.dir == FlowDir::Up; }

    /// The ring touches the middle of the side its line comes from, and the
    /// name stands behind it, in the direction of the line.
    DagNodeSize ring_size(const Label& name) const {
        const double ring = 2.0 * kRingRadius;
        if (upright()) return {std::max(ring, name.width()), ring + kRingGap + name.height()};
        return {ring + kRingGap + name.width(), std::max(ring, name.height())};
    }

    void join(BoxGraph& graph) const {
        const auto end_of = [&](const uml::End& end) {
            return DagEnd(static_cast<int>(end.index + (end.is_interface ? model_.classes.size() : 0)));
        };
        const auto small = [&](const std::string& text, std::size_t line) {
            return make_label(text, site(line), {font_, kEndLabelWrap});
        };
        for (std::size_t k = 0; k < model_.relations.size(); ++k) {
            const uml::Relation& one = model_.relations[k];
            BoxGraph::Relation relation;
            relation.key = "#" + std::to_string(k);
            relation.from = end_of(one.from);
            relation.to = end_of(one.to);
            relation.from_mark = one.from_mark;
            relation.to_mark = one.to_mark;
            if (one.dashed) relation.dash = cplot::DashPattern{{5.0, 3.0}};
            relation.label = make_label(one.label, site(one.line), {font_, kLabelWrap});
            relation.from_label = small(one.from_label, one.line);
            relation.to_label = small(one.to_label, one.line);
            relation.line = one.line;
            graph.relations.push_back(std::move(relation));
        }
        const std::size_t first_note = model_.classes.size() + model_.interfaces.size();
        for (std::size_t i = 0; i < model_.notes.size(); ++i) {
            if (model_.notes[i].target < 0) continue;
            BoxGraph::Relation tie;
            tie.key = "note" + std::to_string(i);
            tie.kind = "note";
            tie.from = DagEnd(static_cast<int>(first_note + i));
            tie.to = DagEnd(model_.notes[i].target);
            tie.dash = cplot::DashPattern{{2.0, 3.0}};
            tie.line = model_.notes[i].line;
            graph.relations.push_back(std::move(tie));
        }
    }

    void draw_class(Canvas& canvas, const uml::Class& one, const ClassBox& box, const RectF& at) const {
        const StyleProps& props = box.style;
        ShapeStyle outline;
        outline.fill = props.fill.value_or(colors_.entity_fill);
        outline.stroke = props.stroke.value_or(colors_.node_stroke);
        outline.stroke_width = props.stroke_width.value_or(1.0);
        if (props.dash) outline.dash = *props.dash;
        canvas.rect(at, outline);
        if (options_.regions != nullptr) options_.regions->push_back({one.name, 0 /* HitRole::Node */, at});
        if (const auto it = model_.links.find(one.name); it != model_.links.end())
            canvas.add_link(at, it->second.href, it->second.title, it->second.target);

        const Color ink = text_color(props, colors_.text, colors_);
        // What the box is higher than its text goes to its last part.
        double y = at.y + pad_y_ + 1.0;
        if (!box.compartments) y += (at.h - box.size.h) / 2.0;
        for (const Label& label : box.head) {
            label.draw(canvas, {at.x + at.w / 2.0, y}, ink, HAlign::Center, VAlign::Top);
            y += label.height();
        }
        if (!box.compartments) return;
        y += pad_y_ + 1.0;
        ShapeStyle divider;
        divider.stroke = outline.stroke;
        divider.stroke_width = std::min(outline.stroke_width, 1.5);
        for (const std::vector<Label>* part : {&box.attributes, &box.methods}) {
            canvas.line({at.x, y}, {at.x + at.w, y}, divider);
            y += pad_y_;
            for (const Label& label : *part) {
                label.draw(canvas, {at.x + kPadX, y}, ink, HAlign::Left, VAlign::Top);
                y += label.height();
            }
            y += pad_y_;
        }
    }

    void draw_interface(Canvas& canvas, std::size_t i, const RectF& at) const {
        const uml::Interface& one = model_.interfaces[i];
        if (options_.regions != nullptr) {
            DrawnRegion region{one.name, 0 /* HitRole::Node */, at};
            region.object_kind = "interface";
            options_.regions->push_back(std::move(region));
        }
        // Where its line comes from: an interface has one line only, so its
        // place before or after the class is the one the relation says.
        const bool backwards = model_.dir == FlowDir::Up || model_.dir == FlowDir::Left;
        const bool line_behind = one.is_from != backwards;
        const double r = kRingRadius;
        Point ring{at.x + at.w / 2.0, at.y + at.h / 2.0};
        if (upright()) ring.y = line_behind ? at.y + at.h - r : at.y + r;
        else ring.x = line_behind ? at.x + at.w - r : at.x + r;
        ShapeStyle style;
        style.stroke = colors_.entity_stroke;
        style.stroke_width = 1.3;
        canvas.circle(ring, r, style);
        const Label& name = rings_[i];
        if (upright()) {
            name.draw(canvas, {ring.x, line_behind ? at.y : at.y + at.h}, colors_.text, HAlign::Center,
                      line_behind ? VAlign::Top : VAlign::Bottom);
        } else {
            name.draw(canvas, {line_behind ? at.x : at.x + at.w, ring.y}, colors_.text,
                      line_behind ? HAlign::Left : HAlign::Right, VAlign::Middle);
        }
    }

    void draw_note(Canvas& canvas, std::size_t i, const RectF& at) const {
        if (options_.regions != nullptr) {
            DrawnRegion region{"note" + std::to_string(i), 0 /* HitRole::Node */, at};
            region.object_kind = "note";
            region.line = model_.notes[i].line;
            options_.regions->push_back(std::move(region));
        }
        ShapeStyle paper;
        paper.fill = colors_.note_fill;
        paper.stroke = colors_.note_stroke;
        paper.stroke_width = 1.0;
        canvas.rect(at, paper);
        notes_[i].draw(canvas, {at.x + kNotePad, at.y + at.h / 2.0}, text_on(colors_.note_fill, colors_),
                       HAlign::Left, VAlign::Middle);
    }

    const RenderOptions& options_;
    FrontMatter matter_;
    uml::Model model_;
    std::string type_;
    DiagramStyle colors_;
    Font font_;
    Font bold_;
    double pad_y_ = 5.0;
    std::vector<ClassBox> boxes_;
    std::vector<Label> rings_;
    std::vector<Label> notes_;
};

} // namespace

cplot::Scene build_class(const Document& source, const RenderOptions& options) {
    return ClassDrawing(source, options).draw();
}

} // namespace cdiagram::detail
