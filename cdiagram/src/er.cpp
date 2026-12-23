// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Entity-relationship diagram (`erDiagram`): the entities with their tables of
// attributes. The relations with their crow's feet, and the frames of the
// subgraphs, are drawn by box_graph.cpp.

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

#include <cworks/text.hpp>

#include "box_graph.hpp"
#include "builders.hpp"
#include "canvas.hpp"
#include "class_model.hpp"
#include "diagnostics.hpp"
#include "er_model.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

constexpr double kRowPad = 2.0;     ///< above and below the text of a row
constexpr double kColumnGap = 7.0;  ///< on either side of the line between two columns
constexpr double kNameWrap = 260.0;
constexpr double kLabelWrap = 200.0;
constexpr double kCommentWrap = 220.0;

/// The columns of the table: type, name, keys, comment.
constexpr std::size_t kColumns = 4;
using Row = std::array<Label, kColumns>;

/// An entity as its texts, measured.
struct EntityBox {
    StyleProps style;
    Label title;
    std::vector<Row> rows;
    std::array<double, kColumns> widths{};
    double head = 0.0;  ///< height of the title's band
    DagNodeSize size{};
};

double height_of(const Row& row) {
    double height = 0.0;
    for (const Label& cell : row) height = std::max(height, cell.height());
    return height + 2.0 * kRowPad;
}

class ErDrawing {
public:
    ErDrawing(const Document& source, const RenderOptions& options)
        : options_(options), matter_(source, options, "er"), model_(er::parse(source, options)),
          type_(source.type_name()), colors_(style_for(options)), font_(options.theme.base_font()),
          bold_(font_.with_weight(cplot::FontWeight::Bold)) {}

    cplot::Scene draw() {
        if (const std::optional<double> size = matter_.number("fontSize")) {
            if (*size >= 4.0 && *size <= 72.0) font_.size = *size;
            else
                diagnose(options_, cworks::Diagnostic::Severity::Warning,
                         type_ + ": the configuration 'fontSize' lies between 4 and 72 px (ignored)");
            bold_ = font_.with_weight(cplot::FontWeight::Bold);
        }
        pad_ = spacing(matter_, "entityPadding", 10.0, options_, type_);
        const DagNodeSize smallest{spacing(matter_, "minEntityWidth", 56.0, options_, type_),
                                   spacing(matter_, "minEntityHeight", 0.0, options_, type_)};
        BoxGraph graph;
        for (const er::Entity& entity : model_.entities) {
            boxes_.push_back(measure(entity, smallest));
            graph.boxes.push_back({entity.name, {}, boxes_.back().size, entity.group, entity.line});
        }
        for (std::size_t k = 0; k < model_.relations.size(); ++k) {
            const er::Relation& one = model_.relations[k];
            BoxGraph::Relation relation;
            relation.key = "#" + std::to_string(k);
            relation.from = one.from;
            relation.to = one.to;
            relation.from_mark = one.from_mark;
            relation.to_mark = one.to_mark;
            if (!one.identifying) relation.dash = cplot::DashPattern{{4.0, 3.0}};
            relation.label = make_label(one.label, site(one.line), {font_, kLabelWrap});
            relation.line = one.line;
            graph.relations.push_back(std::move(relation));
        }
        for (const er::Subgraph& group : model_.groups) {
            BoxGraph::Frame frame;
            frame.key = group.id;
            frame.parent = group.parent;
            frame.style = model_.group_styles.resolve(group.id, false);
            frame.title = FrameTitle(parse_label(group.title, site(group.line)), {styled_font(frame.style, font_)});
            frame.dir = group.dir;
            frame.line = group.line;
            graph.frames.push_back(std::move(frame));
        }

        BoxGraphStyle style;
        style.dir = model_.dir ? *model_.dir : configured_direction();
        style.margin = spacing(matter_, "diagramPadding", style.margin, options_, type_);
        style.node_sep = spacing(matter_, "nodeSpacing", style.node_sep, options_, type_);
        style.rank_sep = spacing(matter_, "rankSpacing", style.rank_sep, options_, type_);
        BoxGraphDrawing drawing(std::move(graph), style, options_, type_);
        for (std::size_t i = 0; i < boxes_.size(); ++i)
            draw_entity(drawing.canvas, model_.entities[i], boxes_[i], drawing.box(i));
        return drawing.canvas.bake();
    }

private:
    LabelSite site(std::size_t line) const { return {&options_, type_, line}; }

    FlowDir configured_direction() const {
        const std::optional<std::string> word = matter_.text("layoutDirection");
        if (!word) return FlowDir::Down;
        const std::optional<FlowDir> dir = parse_direction(*word);
        if (!dir)
            diagnose(options_, cworks::Diagnostic::Severity::Warning,
                     type_ + ": the configuration 'layoutDirection' is TB, BT, LR or RL (ignored)");
        return dir.value_or(FlowDir::Down);
    }

    /// The alias or the name. In quotes both are Markdown, with or without the
    /// backticks that say so elsewhere; a bare `__name__` is no bold one.
    Label title_of(const er::Entity& entity, LabelStyle style) const {
        std::string text = entity.alias ? *entity.alias : entity.name;
        bool quoted = !entity.alias && entity.quoted;
        if (entity.alias && text.size() >= 2 && text.front() == '"' && text.back() == '"') {
            text = cworks::trim(text.substr(1, text.size() - 2));
            quoted = true;
        }
        const bool ticks = text.size() >= 2 && text.front() == '`' && text.back() == '`';
        if (quoted && !ticks) text = "`" + text + "`";
        return make_label(text, site(entity.line), style, LabelSyntax{false, quoted});
    }

    EntityBox measure(const er::Entity& entity, DagNodeSize smallest) const {
        EntityBox box;
        box.style = model_.styles.resolve(entity.name);
        const Font font = styled_font(box.style, font_);
        box.title = title_of(entity, {styled_font(box.style, bold_), kNameWrap});
        for (const er::Attribute& attribute : entity.attributes) {
            const auto cell = [&](const std::string& text, double wrap = 0.0) {
                return make_label(text, site(attribute.line), {font, wrap}, kFreeText);
            };
            box.rows.push_back({cell(uml::with_generics(attribute.type, "&lt;", "&gt;")),
                                cell(attribute.name),
                                make_label(attribute.keys, site(attribute.line),
                                           {font.with_weight(cplot::FontWeight::Bold)}, kFreeText),
                                cell(attribute.comment, kCommentWrap)});
            for (std::size_t c = 0; c < kColumns; ++c)
                box.widths[c] = std::max(box.widths[c], box.rows.back()[c].width());
        }
        double table = 0.0;
        for (const double width : box.widths)
            if (width > 0.0) table += width + (table > 0.0 ? 2.0 * kColumnGap : 0.0);
        box.head = box.title.height() + 2.0 * (box.rows.empty() ? pad_ : 4.0);
        box.size = {std::max({box.title.width() + 2.0 * pad_, table + 2.0 * pad_, smallest.w}), box.head};
        for (const Row& row : box.rows) box.size.h += height_of(row);
        if (!box.rows.empty()) box.size.h += 2.0 * kRowPad;
        box.size.h = std::max(box.size.h, smallest.h);
        return box;
    }

    void draw_entity(Canvas& canvas, const er::Entity& entity, const EntityBox& box, const RectF& at) const {
        const StyleProps& props = box.style;
        ShapeStyle outline;
        outline.fill = colors_.entity_fill;
        outline.stroke = props.stroke.value_or(colors_.entity_stroke);
        outline.stroke_width = props.stroke_width.value_or(1.0);
        if (props.dash) outline.dash = *props.dash;
        if (options_.regions != nullptr) options_.regions->push_back({entity.name, 0 /* HitRole::Node */, at});
        if (const auto it = model_.links.find(entity.name); it != model_.links.end())
            canvas.add_link(at, it->second.href, it->second.title, it->second.target);

        // The author's `fill` colours the title's band, or the whole of an
        // entity that has nothing else.
        const Color ink = text_color(props, colors_.text, colors_);
        ShapeStyle band;
        band.fill = props.fill.value_or(colors_.header_fill);
        if (box.rows.empty()) {
            outline.fill = band.fill;
            canvas.rect(at, outline);
            box.title.draw(canvas, {at.x + at.w / 2.0, at.y + at.h / 2.0}, ink);
            return;
        }
        // The band lies on the box and under its outline.
        ShapeStyle ground;
        ground.fill = outline.fill;
        canvas.rect(at, ground);
        canvas.rect({at.x, at.y, at.w, box.head}, band);
        outline.fill.reset();
        canvas.rect(at, outline);
        ShapeStyle rule;
        rule.stroke = outline.stroke;
        rule.stroke_width = std::min(outline.stroke_width, 1.5);
        canvas.line({at.x, at.y + box.head}, {at.x + at.w, at.y + box.head}, rule);
        box.title.draw(canvas, {at.x + at.w / 2.0, at.y + box.head / 2.0}, ink);

        // Where the box is wider than its table, the last column has the rest.
        std::array<double, kColumns> left{};
        double x = at.x + pad_;
        ShapeStyle thin;
        thin.stroke = colors_.grid;
        thin.stroke_width = 1.0;
        for (std::size_t c = 0; c < kColumns; ++c) {
            if (box.widths[c] <= 0.0) continue;
            if (x > at.x + pad_) {
                x += kColumnGap;
                canvas.line({x, at.y + box.head}, {x, at.y + at.h}, thin);
                x += kColumnGap;
            }
            left[c] = x;
            x += box.widths[c];
        }
        double y = at.y + box.head + kRowPad;
        const std::array<Color, kColumns> inks{colors_.muted, colors_.text, colors_.text, colors_.muted};
        for (const Row& row : box.rows) {
            for (std::size_t c = 0; c < kColumns; ++c)
                row[c].draw(canvas, {left[c], y + kRowPad}, inks[c], HAlign::Left, VAlign::Top);
            y += height_of(row);
        }
    }

    const RenderOptions& options_;
    FrontMatter matter_;
    er::Model model_;
    std::string type_;
    DiagramStyle colors_;
    Font font_;
    Font bold_;
    double pad_ = 10.0;
    std::vector<EntityBox> boxes_;
};

} // namespace

cplot::Scene build_er(const Document& source, const RenderOptions& options) {
    return ErDrawing(source, options).draw();
}

} // namespace cdiagram::detail
