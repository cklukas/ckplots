// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// C4 diagrams (`C4Context`, `C4Container`, `C4Component`, `C4Dynamic`,
// `C4Deployment`): people, systems, containers and components inside nested
// boundaries, and the relations between them. What the source says is read by
// c4_parse.cpp; this file places and draws it.
//
// The order of the statements decides where things stand, as Mermaid
// documents it: the elements of a boundary in rows of `$c4ShapeInRow`, below
// them its own boundaries in rows of `$c4BoundaryInRow`. The relations are led
// around everything they do not belong to (ortho_layout.hpp).

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <cworks/app_error.hpp>
#include <cplot/color.hpp>

#include "builders.hpp"
#include "c4_model.hpp"
#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "label.hpp"
#include "ortho_layout.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

using c4::Boundary;
using c4::Element;
using c4::Form;
using c4::Level;
using c4::Relation;

constexpr double kBoxWidth = 216.0;
constexpr double kPad = 14.0;
constexpr double kColumnGap = 72.0;
constexpr double kRowGap = 72.0;
constexpr double kFramePad = 24.0;
constexpr double kFrameGap = 40.0;
constexpr double kCap = 9.0;      ///< how far the ends of a cylinder bulge
constexpr double kQueueEnd = 1.5 * kCap;  ///< what a lying cylinder leaves less for text
constexpr double kPerson = 34.0;  ///< height of the figure above a person's name
constexpr double kPageEdge = 20.0;
constexpr double kNear = 3.0;     ///< closer than this a reader sees two things touch
constexpr double kStray = 16.0;   ///< between a line and its label that the author moved

std::size_t idx(int i) { return static_cast<std::size_t>(i); }
Point middle(const RectF& r) { return {r.x + r.w / 2.0, r.y + r.h / 2.0}; }

/// The distance between a label and a line, whose segments are level or
/// upright but for their last few pixels.
double distance(const RectF& r, const std::vector<Point>& route) {
    double least = 1e9;
    for (std::size_t i = 1; i < route.size(); ++i) {
        const auto [x0, x1] = std::minmax(route[i - 1].x, route[i].x);
        const auto [y0, y1] = std::minmax(route[i - 1].y, route[i].y);
        const double dx = std::max({0.0, x0 - (r.x + r.w), r.x - x1}), dy = std::max({0.0, y0 - (r.y + r.h), r.y - y1});
        least = std::min(least, std::sqrt(dx * dx + dy * dy));
    }
    return least;
}

/// One text of an element, set below the one before it.
struct Paragraph {
    Label label;
    double above = 0.0;  ///< space over it
};

struct Card {
    std::vector<Paragraph> paragraphs;
    double text_height = 0.0;
    double width = kBoxWidth;
    double height = 0.0;  ///< of the whole box, as small as it can be
};

/// The same text with every run in another style.
RichText restyled(RichText text, void (*change)(RunStyle&)) {
    for (RichLine& line : text.lines)
        for (TextRun& run : line) change(run.style);
    return text;
}
void bold(RunStyle& style) { style.bold = true; }
void italic(RunStyle& style) { style.italic = true; }

void append(RichText& text, RichText more) {
    if (more.empty()) return;
    if (text.empty()) text.lines.clear();
    text.lines.insert(text.lines.end(), more.lines.begin(), more.lines.end());
}

/// `text` between two literal pieces, which become part of its first and its
/// last run.
RichText enclosed(std::string_view before, RichText text, std::string_view after) {
    if (text.lines.empty()) text.lines.emplace_back();
    for (RichLine* line : {&text.lines.front(), &text.lines.back()})
        if (line->empty()) line->push_back({});
    text.lines.front().front().text.insert(0, before);
    text.lines.back().back().text += after;
    return text;
}

/// «system_db», «external_person»: what the element is, as Mermaid names it.
std::string kind_of(const Element& element) {
    static constexpr const char* names[] = {"person", "system", "container", "component"};
    std::string kind = element.external ? "external_" : "";
    kind += names[static_cast<int>(element.level)];
    if (element.form == Form::Database) kind += "_db";
    if (element.form == Form::Queue) kind += "_queue";
    return kind;
}

/// The usual colours of the notation: people darkest, then systems,
/// containers and components, each lighter than the one it is part of;
/// everything outside the system in greys.
Color fill_of(const Element& element, const DiagramStyle& sty, bool plain) {
    const Color inner = element.level == Level::Person ? sty.c4_person : sty.c4_element;
    if (plain) return element.external ? sty.entity_fill : inner;
    static constexpr double lighter[] = {0.0, 0.0, 0.3, 0.52};
    static constexpr double fainter[] = {0.12, 0.38, 0.52, 0.66};
    const std::size_t level = static_cast<std::size_t>(element.level);
    return element.external ? lerp(sty.muted, sty.label_mask, fainter[level])
                            : lerp(inner, sty.label_mask, lighter[level]);
}

/// Mirrors the coordinates of a cylinder that lies on its side.
struct Turn {
    RectF box;
    bool lying = false;
    double along() const { return lying ? box.w : box.h; }
    double across() const { return lying ? box.h : box.w; }
    /// `u` along the axis from its top (or right) end, `v` across it.
    Point at(double u, double v) const {
        return lying ? Point{box.x + box.w - u, box.y + v} : Point{box.x + v, box.y + u};
    }
};

/// A cylinder that fills `box`: standing for a database, lying for a queue.
void draw_cylinder(Canvas& canvas, const RectF& box, bool lying, const ShapeStyle& style) {
    constexpr double k = cplot::kBezierKappa;
    const Turn t{box, lying};
    const double len = t.along(), wide = t.across(), half = wide / 2.0;
    cplot::PathItem body;
    body.style = style;
    body.move_to(t.at(kCap, 0.0));
    body.curve_to(t.at(kCap - k * kCap, 0.0), t.at(0.0, half - k * half), t.at(0.0, half));
    body.curve_to(t.at(0.0, half + k * half), t.at(kCap - k * kCap, wide), t.at(kCap, wide));
    body.line_to(t.at(len - kCap, wide));
    body.curve_to(t.at(len - kCap + k * kCap, wide), t.at(len, half + k * half), t.at(len, half));
    body.curve_to(t.at(len, half - k * half), t.at(len - kCap + k * kCap, 0.0), t.at(len - kCap, 0.0));
    body.close();
    canvas.path(std::move(body));
    cplot::PathItem rim;
    rim.style = style;
    rim.style.fill.reset();
    rim.move_to(t.at(kCap, 0.0));
    rim.curve_to(t.at(kCap + k * kCap, 0.0), t.at(2.0 * kCap, half - k * half), t.at(2.0 * kCap, half));
    rim.curve_to(t.at(2.0 * kCap, half + k * half), t.at(kCap + k * kCap, wide), t.at(kCap, wide));
    canvas.path(std::move(rim));
}

/// Its outline, for the lines that end there.
std::vector<Point> cylinder_outline(const RectF& box, bool lying) {
    const Turn t{box, lying};
    const double len = t.along(), wide = t.across();
    constexpr int kSteps = 48;
    std::vector<Point> outline;
    // The bulge of an ellipse over its chord, at each place across it.
    const auto bulge = [&](int i) {
        const double s = 2.0 * i / kSteps - 1.0;
        return kCap * std::sqrt(std::max(0.0, 1.0 - s * s));
    };
    for (int i = 0; i <= kSteps; ++i) outline.push_back(t.at(kCap - bulge(i), wide * i / kSteps));
    for (int i = kSteps; i >= 0; --i) outline.push_back(t.at(len - kCap + bulge(i), wide * i / kSteps));
    return outline;
}

/// Head and shoulders, in the middle of `box`.
void draw_figure(Canvas& canvas, const RectF& box, Color ink) {
    ShapeStyle style;
    style.fill = ink;
    const double cx = box.x + box.w / 2.0;
    canvas.circle({cx, box.y + 8.0}, 7.0, style);
    constexpr double k = cplot::kBezierKappa, r = 14.0;
    const double base = box.y + 31.0;
    cplot::PathItem shoulders;
    shoulders.style = style;
    shoulders.move_to({cx - r, base});
    shoulders.curve_to({cx - r, base - k * r}, {cx - k * r, base - r}, {cx, base - r});
    shoulders.curve_to({cx + k * r, base - r}, {cx + r, base - k * r}, {cx + r, base});
    shoulders.close();
    canvas.path(std::move(shoulders));
}

class Builder {
public:
    Builder(const Document& source, const RenderOptions& options)
        : source_(source), options_(options), sty_(style_for(options)), model_(c4::parse(source, options)),
          font_(options.theme.base_font()) {
        // In an increased-contrast style no difference is only a shade.
        plain_ = options.theme.increased_contrast;
    }

    cplot::Scene run() {
        if (model_.elements.empty() && model_.boundaries.empty())
            throw Error(cworks::validation_failed(source_.type_name() + ": no elements"));
        measure();
        arrange();
        state_relations();
        graph_.type = source_.type_name();
        layout_ = layout_ortho(graph_);
        canvas_.background = sty_.page;
        canvas_.width = layout_.width + 2.0 * kPageEdge;
        canvas_.height = layout_.height + 2.0 * kPageEdge;
        draw_frames();
        lead_routes();
        place_titles();
        draw_relations();
        draw_titles();
        draw_elements();
        return canvas_.bake();
    }

private:
    LabelSite site(std::size_t line) const { return {&options_, source_.type_name(), line}; }
    void warn(std::size_t line, const std::string& what) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning, at_line(source_.type_name(), line, what));
    }

    void measure() {
        const Font small = font_.with_size(font_.size - 1.0);
        for (const Element& element : model_.elements) {
            // The visible end of a lying cylinder is no place for text.
            const double taken = 2.0 * kPad + (element.form == Form::Queue ? kQueueEnd : 0.0);
            const double room = model_.wrap ? kBoxWidth - taken : 0.0;
            Card card;
            const auto add = [&](RichText text, const Font& font, double above) {
                if (text.empty()) return;
                Label label(text, {font, room, LongWords::Break});
                if (card.paragraphs.empty()) above = 0.0;
                card.text_height += label.height() + above;
                card.width = std::max(card.width, label.width() + taken);
                card.paragraphs.push_back({std::move(label), above});
            };
            add(literal_label("\xC2\xAB" + kind_of(element) + "\xC2\xBB"), small, 0.0);
            if (element.level == Level::Person) {
                card.paragraphs.back().above = 0.0;
                card.text_height += kPerson;
            }
            add(restyled(parse_label(element.label, site(element.line)), bold), font_.with_size(font_.size + 2.0), 3.0);
            if (!element.technology.empty())
                add(restyled(enclosed("[", parse_label(element.technology, site(element.line)), "]"), italic), small, 1.0);
            if (!element.description.empty())
                add(parse_label(element.description, site(element.line)), font_, 7.0);
            card.height = card.text_height + 2.0 * kPad;
            if (element.form == Form::Database) card.height += 3.0 * kCap;
            cards_.push_back(std::move(card));
        }
        for (const Boundary& boundary : model_.boundaries) {
            RichText text = restyled(parse_label(boundary.label, site(boundary.line)), bold);
            const std::string type = boundary.deployment && boundary.type.empty() ? "" : boundary.type;
            if (!type.empty()) append(text, enclosed("[", parse_label(type, site(boundary.line)), "]"));
            append(text, parse_label(boundary.description, site(boundary.line)));
            titles_.emplace_back(text, LabelStyle{font_, model_.wrap ? 320.0 : 0.0});
        }
        for (std::size_t k = 0; k < model_.relations.size(); ++k) {
            const Relation& relation = model_.relations[k];
            RichText text = parse_label(relation.label, site(relation.line));
            if (model_.numbered) {
                // In a statement of its own: beside the move it could look at
                // the text when that is gone already.
                const std::string number = std::to_string(k + 1) + (text.empty() ? "" : ": ");
                text = enclosed(number, std::move(text), "");
            }
            if (!relation.technology.empty())
                append(text, restyled(enclosed("[", parse_label(relation.technology, site(relation.line)), "]"), italic));
            append(text, parse_label(relation.description, site(relation.line)));
            labels_.push_back(text.empty() ? Label() : Label(text, {small, model_.wrap ? 170.0 : 0.0}));
        }
    }

    /// Put rectangles in rows of `per_row` from (0, 0); the size they take.
    static DagNodeSize in_rows(std::vector<RectF*>& items, int per_row, double gap_x, double gap_y,
                               bool same_height) {
        DagNodeSize size{0.0, 0.0};
        double y = 0.0;
        for (std::size_t from = 0; from < items.size(); from += idx(per_row)) {
            const std::size_t to = std::min(items.size(), from + idx(per_row));
            double tallest = 0.0, x = 0.0;
            for (std::size_t i = from; i < to; ++i) tallest = std::max(tallest, items[i]->h);
            if (from > 0) y += gap_y;
            for (std::size_t i = from; i < to; ++i) {
                if (i > from) x += gap_x;
                items[i]->x = x;
                items[i]->y = y;
                if (same_height) items[i]->h = tallest;
                x += items[i]->w;
            }
            y += tallest;
            size.w = std::max(size.w, x);
        }
        size.h = y;
        return size;
    }

    /// Lay out what is in each boundary, the innermost first, then add up the
    /// positions from outside to inside.
    void arrange() {
        const std::size_t count = model_.boundaries.size();
        std::vector<RectF> boxes(model_.elements.size()), frames(count);
        for (std::size_t i = 0; i < boxes.size(); ++i) boxes[i] = {0.0, 0.0, cards_[i].width, cards_[i].height};
        std::vector<std::vector<RectF*>> elements(count + 1), nested(count + 1);
        for (std::size_t i = 0; i < boxes.size(); ++i)
            elements[idx(model_.elements[i].boundary + 1)].push_back(&boxes[i]);
        for (std::size_t b = 0; b < count; ++b)
            nested[idx(model_.boundaries[b].parent + 1)].push_back(&frames[b]);
        const auto move = [](std::vector<RectF*>& items, double dx, double dy) {
            for (RectF* item : items) {
                item->x += dx;
                item->y += dy;
            }
        };
        std::vector<double> bands(count, 0.0);
        for (std::size_t b = count + 1; b-- > 0;) {
            const DagNodeSize own = in_rows(elements[b], model_.shapes_in_row, kColumnGap, kRowGap, true);
            const DagNodeSize inner = in_rows(nested[b], model_.boundaries_in_row, kFrameGap, kFrameGap, false);
            const bool both = own.h > 0.0 && inner.h > 0.0;
            if (b == 0) {
                move(nested[b], 0.0, own.h + (both ? kRowGap : 0.0));
                continue;
            }
            const std::size_t self = b - 1;
            const double band = titles_[self].height() + 14.0;
            bands[self] = band;
            move(elements[b], kFramePad, band + kFramePad);
            move(nested[b], kFramePad, band + kFramePad + own.h + (both ? kRowGap : 0.0));
            frames[self].w = std::max({own.w, inner.w, titles_[self].width() + 20.0, 120.0}) + 2.0 * kFramePad;
            frames[self].h = band + own.h + inner.h + (both ? kRowGap : 0.0) +
                             (own.h + inner.h > 0.0 ? 2.0 * kFramePad : 24.0);
        }
        for (std::size_t b = 0; b < count; ++b) {
            move(elements[b + 1], frames[b].x, frames[b].y);
            move(nested[b + 1], frames[b].x, frames[b].y);
        }
        for (std::size_t i = 0; i < boxes.size(); ++i)
            graph_.boxes.push_back({boxes[i], model_.elements[i].boundary, false});
        for (std::size_t b = 0; b < count; ++b)
            graph_.frames.push_back({frames[b], model_.boundaries[b].parent, bands[b],
                                     {titles_[b].width() + 20.0, bands[b]}});
    }

    const RectF& place_of(const c4::End& end) const {
        return end.boundary ? graph_.frames[idx(end.index)].rect : graph_.boxes[idx(end.index)].rect;
    }
    const std::string& name_of(const c4::End& end) const {
        return end.boundary ? model_.boundaries[idx(end.index)].alias : model_.elements[idx(end.index)].alias;
    }

    void state_relations() {
        for (std::size_t k = 0; k < model_.relations.size(); ++k) {
            const Relation& relation = model_.relations[k];
            OrthoEdge edge;
            edge.from = {relation.from.index, relation.from.boundary, std::nullopt, -1};
            edge.to = {relation.to.index, relation.to.boundary, std::nullopt, -1};
            edge.label = {labels_[k].width(), labels_[k].height()};
            edge.line = relation.line;
            if (relation.side) {
                const RectF& a = place_of(relation.from);
                const RectF& b = place_of(relation.to);
                bool holds = false;
                Side back = Side::Left;
                const char* word = "";
                switch (*relation.side) {
                case Side::Right: holds = b.x >= a.x + a.w; back = Side::Left; word = "right of"; break;
                case Side::Left: holds = b.x + b.w <= a.x; back = Side::Right; word = "left of"; break;
                case Side::Bottom: holds = b.y >= a.y + a.h; back = Side::Top; word = "below"; break;
                case Side::Top: holds = b.y + b.h <= a.y; back = Side::Bottom; word = "above"; break;
                }
                if (holds) {
                    edge.from.side = relation.side;
                    edge.to.side = back;
                } else {
                    warn(relation.line, "'" + name_of(relation.to) + "' does not stand " + word + " '" +
                                            name_of(relation.from) +
                                            "': elements stand in the order of their statements (direction ignored)");
                }
            }
            graph_.edges.push_back(edge);
        }
    }

    static RectF moved(RectF r) { return {r.x + kPageEdge, r.y + kPageEdge, r.w, r.h}; }

    void add_region(std::string key, std::size_t line, int role, const RectF& bounds,
                    std::vector<Point> path = {}) {
        if (options_.regions == nullptr) return;
        DrawnRegion region;
        region.key = std::move(key);
        region.role = role;
        region.bounds = bounds;
        region.path = std::move(path);
        region.line = line;
        options_.regions->push_back(std::move(region));
    }
    void link_on(const std::string& alias, const RectF& rect) {
        if (const LinkDirective* link = find_link(model_.links, {alias}))
            canvas_.add_link(rect, link->href, link->title, link->target);
    }

    void draw_frames() {
        for (std::size_t b = 0; b < model_.boundaries.size(); ++b) {
            const Boundary& boundary = model_.boundaries[b];
            const RectF rect = moved(layout_.frames[b]);
            ShapeStyle frame;
            if (boundary.fill) frame.fill = backdrop_tint(*boundary.fill, sty_);
            frame.stroke = boundary.border.value_or(sty_.entity_stroke);
            frame.stroke_width = 1.2;
            if (!boundary.deployment) frame.dash = cplot::DashPattern{{7.0, 5.0}};
            canvas_.rounded_rect(rect, 3.0, frame);
            add_region(boundary.alias, boundary.line, 2 /* HitRole::Group */, rect);
        }
    }

    /// The author's colour for the title of a frame, unless its background,
    /// thinned out for what else stands on it, leaves that unreadable.
    Color title_ink(const Boundary& boundary) const {
        if (!boundary.ink) return sty_.text;
        const Color under = boundary.fill
            ? cplot::composite(backdrop_tint(*boundary.fill, sty_), sty_.label_mask) : sty_.label_mask;
        return cplot::contrast_ratio(*boundary.ink, under) >= cplot::kReadableContrast ? *boundary.ink : sty_.text;
    }

    /// Where the title of each frame stands, as the rectangle of its text.
    void place_titles() {
        for (std::size_t b = 0; b < model_.boundaries.size(); ++b) {
            const Boundary& boundary = model_.boundaries[b];
            RectF place = moved(layout_.titles[b]);
            const RectF frame = moved(layout_.frames[b]);
            if (boundary.align == c4::TitleAlign::Right) {
                RectF right = place;
                right.x = frame.x + frame.w - place.w;
                const auto near = [&](const RectF& label) {
                    return label.w > 0.0 && label.x < right.x + right.w + 3.0 && right.x < label.x + label.w + 3.0 &&
                           label.y < right.y + right.h + 3.0 && right.y < label.y + label.h + 3.0;
                };
                const bool free = std::none_of(routes_.begin(), routes_.end(),
                                               [&](const auto& route) { return runs_through(route, right, kNear); }) &&
                                  std::none_of(label_places_.begin(), label_places_.end(), near);
                if (free) place = right;
            }
            title_places_.push_back({place.x + 10.0, place.y + 8.0, titles_[b].width(), titles_[b].height()});
        }
    }

    void draw_titles() {
        for (std::size_t b = 0; b < model_.boundaries.size(); ++b) {
            const RectF& place = title_places_[b];
            titles_[b].draw(canvas_, {place.x, place.y}, title_ink(model_.boundaries[b]), HAlign::Left, VAlign::Top);
            link_on(model_.boundaries[b].alias, {place.x - 10.0, place.y - 8.0, place.w + 20.0, place.h + 14.0});
        }
    }

    /// Where a label goes that the author moved by `$offsetX`, `$offsetY`: as
    /// far that way as nothing is in it, and as it is still seen to belong to
    /// its own line. The offsets were chosen for another layout, and a label
    /// beside a foreign line would say something about that one.
    ///
    /// One UpdateRelStyle can move the labels of thousands of relations, and
    /// each is compared with everything else in the picture. After kMaxLooks
    /// comparisons the labels stay at their lines.
    RectF offset_label(std::size_t k) {
        constexpr std::size_t kMaxLooks = 300000000;
        const Relation& relation = model_.relations[k];
        const RectF home = moved(layout_.label_rects[k]);
        if (home.w <= 0.0 || (relation.offset_x == 0.0 && relation.offset_y == 0.0)) return home;
        if (looks_ > kMaxLooks) {
            if (!std::exchange(told_of_looks_, true))
                warn(relation.line, "more labels are moved than can be placed: that of this relation, and those "
                                    "after it, stay at their lines");
            return home;
        }
        const auto touch = [](const RectF& a, const RectF& b) {
            return a.x < b.x + b.w + 3.0 && b.x < a.x + a.w + 3.0 && a.y < b.y + b.h + 3.0 && b.y < a.y + a.h + 3.0;
        };
        const auto free = [&](const RectF& r) {
            if (r.x < 4.0 || r.y < 4.0 || r.x + r.w > canvas_.width - 4.0 || r.y + r.h > canvas_.height - 4.0)
                return false;
            const std::vector<Point>& own = routes_[k];
            const double near = distance(r, own);
            if (near > kStray) return false;
            looks_ += layout_.boxes.size() + layout_.titles.size() + 4 * layout_.frames.size();
            for (const RectF& box : layout_.boxes)
                if (touch(r, moved(box))) return false;
            for (const RectF& title : layout_.titles)
                if (touch(r, moved(title))) return false;
            for (std::size_t j = 0; j < label_places_.size(); ++j) {
                ++looks_;
                if (j != k && label_places_[j].w > 0.0 && touch(r, label_places_[j])) return false;
            }
            for (const RectF& around : layout_.frames) {
                const RectF frame = moved(around);
                const double x1 = frame.x + frame.w, y1 = frame.y + frame.h;
                if (runs_through({{frame.x, frame.y}, {x1, frame.y}, {x1, y1}, {frame.x, y1}, {frame.x, frame.y}}, r, kNear))
                    return false;
            }
            for (std::size_t j = 0; j < routes_.size(); ++j) {
                ++looks_;
                // Most lines are too far away as a whole.
                const auto& [low, high] = extents_[j];
                const double room = near + 5.0;
                if (j == k || low.x - (r.x + r.w) >= room || r.x - high.x >= room ||
                    low.y - (r.y + r.h) >= room || r.y - high.y >= room)
                    continue;
                looks_ += 4 * routes_[j].size();
                if (distance(r, routes_[j]) < room) return false;
            }
            // Its own line may run under it, but not its arrowheads.
            const auto head_under = [&](Point tip, Point from) {
                const double dx = from.x - tip.x, dy = from.y - tip.y;
                const double part = std::min(1.0, 12.0 / std::max(1.0, std::sqrt(dx * dx + dy * dy)));
                return runs_through({tip, {tip.x + part * dx, tip.y + part * dy}}, r, kNear + 4.0);
            };
            return own.size() < 2 ||
                   (!head_under(own.front(), own[1]) && !head_under(own.back(), own[own.size() - 2]));
        };
        constexpr int kSteps = 20;
        for (int step = kSteps; step > 0; --step) {
            const double part = static_cast<double>(step) / kSteps;
            const RectF there{home.x + relation.offset_x * part, home.y + relation.offset_y * part, home.w, home.h};
            if (free(there)) return there;
        }
        return home;
    }

    void lead_routes() {
        // A cylinder begins further in than its rectangle.
        routes_ = layout_.routes;
        std::vector<ShapeEnd> ends;
        for (std::size_t k = 0; k < model_.relations.size(); ++k) {
            for (Point& p : routes_[k]) p = {p.x + kPageEdge, p.y + kPageEdge};
            label_places_.push_back(moved(layout_.label_rects[k]));
            for (const bool at_front : {true, false}) {
                const c4::End& end = at_front ? model_.relations[k].from : model_.relations[k].to;
                if (end.boundary) continue;
                const Form form = model_.elements[idx(end.index)].form;
                if (form == Form::Box) continue;
                const RectF rect = moved(layout_.boxes[idx(end.index)]);
                ends.push_back({k, at_front, end.index, middle(rect), cylinder_outline(rect, form == Form::Queue)});
            }
        }
        meet_outlines(routes_, ends, label_places_);
        for (const std::vector<Point>& route : routes_) {
            Point low = route.empty() ? Point{} : route.front(), high = low;
            for (const Point& p : route) {
                low = {std::min(low.x, p.x), std::min(low.y, p.y)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y)};
            }
            extents_.emplace_back(low, high);
        }
        for (std::size_t k = 0; k < model_.relations.size(); ++k) label_places_[k] = offset_label(k);
    }

    void draw_relations() {
        const std::vector<std::vector<RectF>> jumps = line_jumps(routes_, options_, source_.type_name());
        for (std::size_t k = 0; k < model_.relations.size(); ++k) {
            const Relation& relation = model_.relations[k];
            const std::vector<Point>& route = routes_[k];
            if (route.size() < 2) {
                warn(relation.line, "there is no way for this relation (not drawn)");
                continue;
            }
            const Color stroke = relation.line_color.value_or(sty_.edge);
            ShapeStyle line;
            line.stroke = stroke;
            line.stroke_width = 1.3;
            std::vector<RectF> gaps = jumps[k];
            if (label_places_[k].w > 0.0) gaps.push_back(label_places_[k]);
            std::vector<Point> drawn = route;
            if (relation.head_at_end) drawn = retract_end(std::move(drawn), 8.0);
            if (relation.head_at_start) {
                std::reverse(drawn.begin(), drawn.end());
                drawn = retract_end(std::move(drawn), 8.0);
                std::reverse(drawn.begin(), drawn.end());
            }
            canvas_.polyline_around(drawn, gaps, line);
            if (relation.head_at_end) canvas_.arrow_head(route.back(), route[route.size() - 2], 10.0, 8.0, stroke);
            if (relation.head_at_start) canvas_.arrow_head(route.front(), route[1], 10.0, 8.0, stroke);
            double x0 = route.front().x, y0 = route.front().y, x1 = x0, y1 = y0;
            for (const Point p : route) {
                x0 = std::min(x0, p.x);
                y0 = std::min(y0, p.y);
                x1 = std::max(x1, p.x);
                y1 = std::max(y1, p.y);
            }
            add_region("#" + std::to_string(k), relation.line, 1 /* HitRole::Edge */, {x0, y0, x1 - x0, y1 - y0}, route);
        }
        for (std::size_t k = 0; k < model_.relations.size(); ++k)
            if (label_places_[k].w > 0.0 && routes_[k].size() >= 2)
                labels_[k].draw(canvas_, middle(label_places_[k]), model_.relations[k].text_color.value_or(sty_.text));
    }

    void draw_elements() {
        for (std::size_t i = 0; i < model_.elements.size(); ++i) {
            const Element& element = model_.elements[i];
            const Card& card = cards_[i];
            const RectF rect = moved(layout_.boxes[i]);
            ShapeStyle body;
            const Color fill = element.fill.value_or(fill_of(element, sty_, plain_));
            body.fill = fill;
            body.stroke = element.border.value_or(plain_ ? sty_.entity_stroke : lerp(fill, sty_.text, 0.35));
            body.stroke_width = 1.0;
            switch (element.form) {
            case Form::Database: draw_cylinder(canvas_, rect, false, body); break;
            case Form::Queue: draw_cylinder(canvas_, rect, true, body); break;
            case Form::Box: canvas_.rounded_rect(rect, element.level == Level::Person ? 10.0 : 3.0, body); break;
            }
            const Color ink = element.ink.value_or(text_on(fill, sty_));
            const double top = element.form == Form::Database ? 2.0 * kCap : 0.0;
            const double bottom = element.form == Form::Database ? kCap : 0.0;
            const double cx = rect.x + (rect.w - (element.form == Form::Queue ? kQueueEnd : 0.0)) / 2.0;
            double y = rect.y + top + (rect.h - top - bottom - card.text_height) / 2.0;
            for (std::size_t p = 0; p < card.paragraphs.size(); ++p) {
                const Paragraph& paragraph = card.paragraphs[p];
                y += paragraph.above;
                paragraph.label.draw(canvas_, {cx, y}, ink, HAlign::Center, VAlign::Top);
                y += paragraph.label.height();
                if (p == 0 && element.level == Level::Person) {
                    draw_figure(canvas_, {rect.x, y + 1.0, rect.w, kPerson}, ink);
                    y += kPerson;
                }
            }
            add_region(element.alias, element.line, 0 /* HitRole::Node */, rect);
            link_on(element.alias, rect);
        }
    }

    const Document& source_;
    const RenderOptions& options_;
    DiagramStyle sty_;
    c4::Model model_;
    Font font_;
    bool plain_ = false;
    std::vector<Card> cards_;
    std::vector<Label> titles_, labels_;
    OrthoGraph graph_;
    OrthoResult layout_;
    std::vector<std::vector<Point>> routes_;
    std::vector<std::pair<Point, Point>> extents_;  ///< of the routes: their lowest and highest x and y
    std::vector<RectF> label_places_, title_places_;
    std::size_t looks_ = 0;       ///< at other things, for the labels that the author moved
    bool told_of_looks_ = false;
    Canvas canvas_;
};

} // namespace

cplot::Scene build_c4(const Document& source, const RenderOptions& options) {
    return Builder(source, options).run();
}

} // namespace cdiagram::detail
