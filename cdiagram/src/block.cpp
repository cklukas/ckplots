// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Block diagram (`block`, `block-beta`): blocks in the order of the source in
// a grid of columns, grids inside of blocks, and connections between any two.
// What the source says is read by block_parse.cpp; this file places and draws
// it.
//
// All columns of a grid are equally wide and a block fills its cells, except
// for the shapes that have a form of their own to keep (a circle, a diamond).
// The connections are led around the blocks (ortho_layout.hpp).

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <cworks/app_error.hpp>

#include "block_model.hpp"
#include "builders.hpp"
#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "diagnostics.hpp"
#include "flow_shapes.hpp"
#include "label.hpp"
#include "ortho_layout.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

using block::Block;
using block::Edge;
using block::Kind;
using block::Marker;
using block::Stroke;

constexpr double kGap = 16.0;          ///< between two blocks
constexpr double kGapWithEdges = 32.0; ///< the same where lines run between them
constexpr double kPad = 14.0;          ///< between a composite's border and its blocks
constexpr double kTitleGap = 14.0;     ///< above and below a composite's title together
constexpr double kPageEdge = 16.0;
constexpr double kLeastWidth = 44.0, kLeastHeight = 38.0;
constexpr flow::Padding kTextPad{14.0, 9.0};

std::size_t idx(int i) { return static_cast<std::size_t>(i); }
Point middle(const RectF& r) { return {r.x + r.w / 2.0, r.y + r.h / 2.0}; }

/// Whether a shape keeps its proportions instead of filling its cells.
bool keeps_form(const Block& block) {
    return block.kind == Kind::Shape &&
           (block.shape == flow::Shape::Circle || block.shape == flow::Shape::DoubleCircle ||
            block.shape == flow::Shape::Diamond);
}

/// The figure of a shape as large as `cell`, or as its text needs.
flow::Figure fitted(flow::Shape shape, DagNodeSize text, const DagNodeSize& cell) {
    flow::Figure figure = flow::figure_of(shape, text, kTextPad, FlowDir::Down);
    // What a shape adds to its text can depend on how high it is, so the
    // height first and then the width, until both are right.
    for (int round = 0; round < 4; ++round) {
        const double dw = cell.w - figure.size.w, dh = cell.h - figure.size.h;
        if (std::abs(dw) < 0.01 && std::abs(dh) < 0.01) break;
        text.w = std::max(0.0, text.w + dw);
        text.h = std::max(0.0, text.h + dh);
        figure = flow::figure_of(shape, text, kTextPad, FlowDir::Down);
    }
    return figure;
}

/// The outline of a block arrow that fills `box`: a body with a head on every
/// side it points to.
struct ArrowForm {
    std::vector<Point> outline;
    RectF body{};
};

struct Heads {
    double left = 0.0, right = 0.0, up = 0.0, down = 0.0;  ///< how long they are
    double beside = 0.0, above = 0.0;  ///< how far a head reaches past the body, each side
};

Heads heads_of(const Block& block, double w, double h) {
    Heads heads;
    const bool level = block.left || block.right, upright = block.up || block.down;
    const double long_level = std::min(0.5 * h, 26.0), long_upright = std::min(0.4 * w, 22.0);
    if (block.left) heads.left = long_level;
    if (block.right) heads.right = long_level;
    if (block.up) heads.up = long_upright;
    if (block.down) heads.down = long_upright;
    // With heads on neighbouring sides there is no room beside the body.
    if (level && !upright) heads.above = std::min(0.18 * h, 12.0);
    if (upright && !level) heads.beside = std::min(0.18 * w, 16.0);
    return heads;
}

ArrowForm arrow_form(const Block& block, const RectF& box) {
    const Heads heads = heads_of(block, box.w, box.h);
    const double x0 = box.x + heads.left + heads.beside, x1 = box.x + box.w - heads.right - heads.beside;
    const double y0 = box.y + heads.up + heads.above, y1 = box.y + box.h - heads.down - heads.above;
    const Point c = middle({x0, y0, x1 - x0, y1 - y0});
    ArrowForm form;
    form.body = {x0, y0, x1 - x0, y1 - y0};
    const auto add = [&](double x, double y) {
        const Point p{x, y};
        if (form.outline.empty() || form.outline.back().x != x || form.outline.back().y != y)
            form.outline.push_back(p);
    };
    add(x0, y0);
    if (block.up) {
        add(x0 - heads.beside, y0);
        add(c.x, box.y);
        add(x1 + heads.beside, y0);
    }
    add(x1, y0);
    if (block.right) {
        add(x1, y0 - heads.above);
        add(box.x + box.w, c.y);
        add(x1, y1 + heads.above);
    }
    add(x1, y1);
    if (block.down) {
        add(x1 + heads.beside, y1);
        add(c.x, box.y + box.h);
        add(x0 - heads.beside, y1);
    }
    add(x0, y1);
    if (block.left) {
        add(x0, y1 + heads.above);
        add(box.x, c.y);
        add(x0, y0 - heads.above);
    }
    return form;
}

class Builder {
public:
    Builder(const Document& source, const RenderOptions& options)
        : source_(source), options_(options), sty_(style_for(options)),
          model_(block::parse(source, options)), font_(options.theme.base_font()) {}

    cplot::Scene run() {
        if (std::none_of(model_.blocks.begin() + 1, model_.blocks.end(),
                         [](const Block& b) { return b.kind != Kind::Space; }))
            throw Error(cworks::validation_failed("block: no blocks"));
        gap_ = model_.edges.empty() ? kGap : kGapWithEdges;
        measure();
        for (std::size_t i = model_.blocks.size(); i-- > 0;)
            if (model_.blocks[i].kind == Kind::Composite) fill_grid(static_cast<int>(i));
        place();
        connect();
        draw();
        return canvas_.bake();
    }

private:
    /// Where a child stands in the grid of its parent.
    struct Slot {
        int row = 0;
        int col = 0;
        int span = 1;
    };
    /// The grid of a composite. Only the places where a block begins or ends
    /// need a gap, so a block over 1000 columns is no wider than its text.
    struct Grid {
        std::vector<int> stops;       ///< the columns where a block begins or ends, ascending
        double column = 0.0;          ///< width of one column
        std::vector<double> rows;     ///< height of each row
        double band = 0.0;            ///< for the title
        double pad = 0.0;
    };

    const Block& block(int i) const { return model_.blocks[idx(i)]; }

    void warn(std::size_t line, const std::string& what) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning, at_line(source_.type_name(), line, what));
    }

    void measure() {
        const std::size_t count = model_.blocks.size();
        least_.resize(count);
        slots_.resize(count);
        grids_.resize(count);
        inner_.resize(count);
        std::vector<int> ends(count, 0);
        for (const Edge& edge : model_.edges) {
            ++ends[idx(edge.from)];
            ++ends[idx(edge.to)];
        }
        for (std::size_t i = 0; i < count; ++i) {
            const Block& b = model_.blocks[i];
            const LabelSite site{&options_, source_.type_name(), b.line};
            labels_.push_back(b.kind == Kind::Space || b.label.empty()
                                  ? Label()
                                  : make_label(b.label, site, {font_, 200.0}));
            const DagNodeSize text{labels_.back().width(), labels_.back().height()};
            DagNodeSize& least = least_[i];
            if (b.kind == Kind::Shape) {
                DagNodeSize inner = text;
                // The lines of each side of a round shape turn towards it in
                // front of it, which needs room for all but one of them.
                if (keeps_form(b)) inner.h = std::max(inner.h, std::min(ends[i], 40) * 14.0 - 28.0);
                least = flow::figure_of(b.shape, inner, kTextPad, FlowDir::Down).size;
                inner_[i] = inner;
            } else if (b.kind == Kind::Arrow) {
                const double w = std::max(text.w, 12.0) + 2.0 * 8.0, h = std::max(text.h, 12.0) + 2.0 * 6.0;
                // The heads are measured by the whole, and the whole has to
                // hold them and the text.
                least = {w, h};
                for (int round = 0; round < 6; ++round) {
                    const Heads heads = heads_of(b, least.w, least.h);
                    least = {w + heads.left + heads.right + 2.0 * heads.beside,
                             h + heads.up + heads.down + 2.0 * heads.above};
                }
            }
            if (b.kind != Kind::Space && b.kind != Kind::Composite)
                least = {std::max(least.w, kLeastWidth), std::max(least.h, kLeastHeight)};
        }
    }

    /// Width of `span` columns from `col` on, with the gaps between them.
    double width_of(const Grid& grid, int col, int span) const {
        const auto first = std::upper_bound(grid.stops.begin(), grid.stops.end(), col);
        const auto last = std::lower_bound(grid.stops.begin(), grid.stops.end(), col + span);
        return grid.column * span + gap_ * static_cast<double>(std::max<std::ptrdiff_t>(0, last - first));
    }

    /// Give the children of a composite their cells and find how large it has
    /// to be. A block wider than what is left of its row stays in that row and
    /// takes the rest of it, as Mermaid counts it.
    void fill_grid(int c) {
        const Block& self = block(c);
        Grid& grid = grids_[idx(c)];
        int columns = self.columns;
        if (columns == 0)
            for (const int child : self.children) columns += block(child).span;
        int counter = 0;
        for (const int child : self.children) {
            Slot& slot = slots_[idx(child)];
            slot.row = counter / columns;
            slot.col = counter % columns;
            slot.span = std::min(block(child).span, columns - slot.col);
            counter += slot.span;
            if (slot.span < block(child).span)
                warn(block(child).line,
                     (block(child).id.empty() ? std::string("a space") : "'" + block(child).id + "'") + " is " +
                         std::to_string(block(child).span) + " columns wide, but only " +
                         std::to_string(slot.span) + " are left in its row (it takes those)");
            grid.stops.push_back(slot.col);
            grid.stops.push_back(slot.col + slot.span);
        }
        std::sort(grid.stops.begin(), grid.stops.end());
        grid.stops.erase(std::unique(grid.stops.begin(), grid.stops.end()), grid.stops.end());
        grid.rows.assign(self.children.empty() ? 0U : idx((counter + columns - 1) / columns), 0.0);
        grid.column = 1.0 / 64.0;
        for (const int child : self.children) {
            const Slot& slot = slots_[idx(child)];
            const double gaps = width_of(grid, slot.col, slot.span) - grid.column * slot.span;
            grid.column = std::max(grid.column, (least_[idx(child)].w - gaps) / slot.span);
            grid.rows[idx(slot.row)] = std::max(grid.rows[idx(slot.row)], least_[idx(child)].h);
        }
        // A row of spaces is as high as the lowest of the others.
        double lowest = kLeastHeight;
        for (const double row : grid.rows)
            if (row > 0.0) lowest = lowest == kLeastHeight ? row : std::min(lowest, row);
        double height = 0.0;
        for (double& row : grid.rows) {
            if (row <= 0.0) row = lowest;
            height += row + gap_;
        }
        height = grid.rows.empty() ? kLeastHeight : height - gap_;
        const int used = grid.stops.empty() ? 0 : grid.stops.back();
        double width = grid.stops.empty() ? kLeastWidth
                                          : width_of(grid, grid.stops.front(), used - grid.stops.front()) +
                                                grid.column * grid.stops.front();
        if (c > 0) {
            grid.pad = kPad;
            if (!labels_[idx(c)].empty()) {
                grid.band = labels_[idx(c)].height() + kTitleGap;
                width = std::max(width, labels_[idx(c)].width());
            }
            width += 2.0 * kPad;
            height += 2.0 * kPad + grid.band;
        }
        least_[idx(c)] = {width, height};
    }

    /// Every block its rectangle, from outside to inside: what a composite
    /// gets more than it needs goes to all its columns and rows alike.
    void place() {
        rects_.resize(model_.blocks.size());
        rects_[0] = {0.0, 0.0, least_[0].w, least_[0].h};
        for (std::size_t i = 0; i < model_.blocks.size(); ++i) {
            const Block& self = model_.blocks[i];
            if (self.kind != Kind::Composite || self.children.empty()) continue;
            Grid& grid = grids_[i];
            const RectF inner{rects_[i].x + grid.pad, rects_[i].y + grid.pad + grid.band,
                              rects_[i].w - 2.0 * grid.pad, rects_[i].h - 2.0 * grid.pad - grid.band};
            const int used = grid.stops.back();
            const double gaps = gap_ * static_cast<double>(std::max<std::ptrdiff_t>(
                                           0, static_cast<std::ptrdiff_t>(grid.stops.size()) - 2 +
                                                  (grid.stops.front() > 0 ? 1 : 0)));
            grid.column = std::max(grid.column, (inner.w - gaps) / used);
            double height = -gap_;
            for (const double row : grid.rows) height += row + gap_;
            const double more = std::max(0.0, inner.h - height) / static_cast<double>(grid.rows.size());
            std::vector<double> top;
            double y = inner.y;
            for (double& row : grid.rows) {
                row += more;
                top.push_back(y);
                y += row + gap_;
            }
            for (const int child : self.children) {
                const Slot& slot = slots_[idx(child)];
                // The columns before it, and one gap more if there are any.
                const double before = slot.col == 0 ? 0.0 : width_of(grid, 0, slot.col) + gap_;
                rects_[idx(child)] = {inner.x + before, top[idx(slot.row)],
                                      width_of(grid, slot.col, slot.span), grid.rows[idx(slot.row)]};
            }
        }
    }

    void connect() {
        std::vector<int> as_box(model_.blocks.size(), -1), as_frame(model_.blocks.size(), -1);
        for (std::size_t i = 1; i < model_.blocks.size(); ++i) {
            const Block& b = model_.blocks[i];
            const int around = b.parent > 0 ? as_frame[idx(b.parent)] : -1;
            if (b.kind == Kind::Composite) {
                as_frame[i] = static_cast<int>(graph_.frames.size());
                graph_.frames.push_back({rects_[i], around, grids_[i].band,
                                         {labels_[i].width() + 16.0, grids_[i].band}});
                frames_.push_back(static_cast<int>(i));
            } else if (b.kind != Kind::Space) {
                as_box[i] = static_cast<int>(graph_.boxes.size());
                graph_.boxes.push_back({rects_[i], around, keeps_form(b)});
                boxes_.push_back(static_cast<int>(i));
            }
        }
        const Font small = font_.with_size(font_.size - 1.0);
        for (const Edge& edge : model_.edges) {
            if (edge.stroke == Stroke::Invisible) continue;
            drawn_.push_back(&edge);
            edge_labels_.push_back(edge.label.empty()
                                       ? Label()
                                       : make_label(edge.label, {&options_, source_.type_name(), edge.line},
                                                    {small, 160.0}));
            const auto end_of = [&](int i) {
                OrthoEnd end;
                end.is_frame = as_frame[idx(i)] >= 0;
                end.index = end.is_frame ? as_frame[idx(i)] : as_box[idx(i)];
                return end;
            };
            graph_.edges.push_back({end_of(edge.from), end_of(edge.to),
                                    {edge_labels_.back().width(), edge_labels_.back().height()}, edge.line});
        }
        graph_.type = source_.type_name();
        layout_ = layout_ortho(graph_);
    }

    static RectF moved(RectF r) { return {r.x + kPageEdge, r.y + kPageEdge, r.w, r.h}; }

    /// The figure of a block in the rectangle the layout gave it.
    flow::Figure figure_in(int i, const RectF& rect) const {
        const Block& b = block(i);
        if (keeps_form(b)) return flow::figure_of(b.shape, inner_[idx(i)], kTextPad, FlowDir::Down);
        return fitted(b.shape, {labels_[idx(i)].width(), labels_[idx(i)].height()}, {rect.w, rect.h});
    }
    std::vector<Point> outline_of(int i, const RectF& rect) const {
        if (block(i).kind == Kind::Arrow) return arrow_form(block(i), rect).outline;
        return flow::outline_at(figure_in(i, rect), middle(rect));
    }

    void link_on(const std::string& id, const RectF& rect) {
        if (id.empty()) return;
        if (const LinkDirective* link = find_link(model_.links, {id}))
            canvas_.add_link(rect, link->href, link->title, link->target);
    }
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

    void draw() {
        canvas_.background = sty_.page;
        canvas_.width = layout_.width + 2.0 * kPageEdge;
        canvas_.height = layout_.height + 2.0 * kPageEdge;
        for (std::size_t f = 0; f < frames_.size(); ++f) draw_frame(f);
        lead_routes();
        place_titles();
        draw_edges();
        for (std::size_t f = 0; f < frames_.size(); ++f)
            labels_[idx(frames_[f])].draw(canvas_, middle(titles_[f]), frame_ink(model_.sheet.resolve(block(frames_[f]).id)));
        for (std::size_t b = 0; b < boxes_.size(); ++b) draw_block(b);
    }

    /// Where the title of each composite stands, as the rectangle of its text.
    void place_titles() {
        for (std::size_t f = 0; f < frames_.size(); ++f) {
            const Label& title = labels_[idx(frames_[f])];
            titles_.push_back({});
            if (title.empty()) continue;
            RectF place = moved(layout_.titles[f]);
            // In the middle, as long as no line comes in there.
            const RectF frame = moved(layout_.frames[f]);
            RectF central = place;
            central.x = frame.x + (frame.w - place.w) / 2.0;
            if (std::none_of(routes_.begin(), routes_.end(),
                             [&](const auto& route) { return runs_through(route, central); }) &&
                std::none_of(layout_.label_rects.begin(), layout_.label_rects.end(),
                             [&](const RectF& label) { return label.w > 0.0 && overlap(moved(label), central); }))
                place = central;
            titles_.back() = {place.x + (place.w - title.width()) / 2.0, place.y + kTitleGap / 2.0, title.width(),
                              title.height()};
        }
    }

    static bool overlap(const RectF& a, const RectF& b) {
        return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
    }

    /// The author's text colour for a composite's title, if it is readable on
    /// the thinned-out fill.
    Color frame_ink(const StyleProps& props) const {
        if (!props.text) return sty_.text;
        const Color under = props.fill ? cplot::composite(backdrop_tint(*props.fill, sty_), sty_.label_mask)
                                       : sty_.label_mask;
        return cplot::contrast_ratio(*props.text, under) >= cplot::kReadableContrast ? *props.text : sty_.text;
    }

    void draw_frame(std::size_t f) {
        const Block& self = block(frames_[f]);
        const StyleProps props = model_.sheet.resolve(self.id);
        const RectF rect = moved(layout_.frames[f]);
        ShapeStyle frame;
        frame.fill = props.fill ? backdrop_tint(*props.fill, sty_) : sty_.node_stroke.with_alpha(0.06);
        frame.stroke = props.stroke.value_or(sty_.node_stroke.with_alpha(0.75));
        frame.stroke_width = props.stroke_width.value_or(1.0);
        if (props.dash) frame.dash = *props.dash;
        canvas_.rounded_rect(rect, 4.0, frame);
        add_region(self.id, self.line, 2 /* HitRole::Group */, rect);
        link_on(self.id, rect);
    }

    void draw_block(std::size_t b) {
        const int i = boxes_[b];
        const Block& self = block(i);
        const RectF rect = moved(layout_.boxes[b]);
        const StyleProps props = model_.sheet.resolve(self.id);
        ShapeStyle style;
        style.fill = props.fill.value_or(sty_.node_fill);
        style.stroke = props.stroke.value_or(sty_.node_stroke);
        style.stroke_width = props.stroke_width.value_or(1.0);
        if (props.dash) style.dash = *props.dash;
        Point text = middle(rect);
        RectF drawn = rect;
        if (self.kind == Kind::Arrow) {
            const ArrowForm form = arrow_form(self, rect);
            canvas_.polygon(form.outline, style);
            text = middle(form.body);
        } else {
            const flow::Figure figure = figure_in(i, rect);
            flow::draw_figure(canvas_, figure, text, style);
            drawn = {text.x - figure.size.w / 2.0, text.y - figure.size.h / 2.0, figure.size.w, figure.size.h};
            text = {text.x + figure.text.x, text.y + figure.text.y};
        }
        labels_[idx(i)].draw(canvas_, text, props.text.value_or(props.fill ? text_on(*props.fill, sty_) : sty_.text));
        add_region(self.id, self.line, 0 /* HitRole::Node */, drawn);
        link_on(self.id, drawn);
    }

    void draw_marker(Marker marker, Point tip, Point from, Color color, double width) {
        const double dx = tip.x - from.x, dy = tip.y - from.y;
        const double length = std::sqrt(dx * dx + dy * dy);
        if (length <= 0.0) return;
        const double ux = dx / length, uy = dy / length;
        if (marker == Marker::Arrow) {
            canvas_.arrow_head(tip, from, 9.0 + width, 8.0 + width, color);
        } else if (marker == Marker::Circle) {
            ShapeStyle dot;
            dot.fill = color;
            canvas_.circle({tip.x - 4.5 * ux, tip.y - 4.5 * uy}, 4.0, dot);
        } else if (marker == Marker::Cross) {
            ShapeStyle stroke;
            stroke.stroke = color;
            stroke.stroke_width = std::max(1.5, width);
            const Point c{tip.x - 6.0 * ux, tip.y - 6.0 * uy};
            canvas_.line({c.x - 4.0, c.y - 4.0}, {c.x + 4.0, c.y + 4.0}, stroke);
            canvas_.line({c.x - 4.0, c.y + 4.0}, {c.x + 4.0, c.y - 4.0}, stroke);
        }
    }

    void lead_routes() {
        routes_ = layout_.routes;
        std::vector<ShapeEnd> ends;
        for (std::size_t k = 0; k < drawn_.size(); ++k) {
            for (Point& p : routes_[k]) p = {p.x + kPageEdge, p.y + kPageEdge};
            const auto lead_on = [&](int i, const OrthoEnd& end, bool at_front) {
                if (end.is_frame) return;
                const RectF rect = moved(layout_.boxes[idx(end.index)]);
                ends.push_back({k, at_front, i, middle(rect), outline_of(i, rect)});
            };
            lead_on(drawn_[k]->from, graph_.edges[k].from, true);
            lead_on(drawn_[k]->to, graph_.edges[k].to, false);
        }
        std::vector<RectF> labels;
        for (const RectF& label : layout_.label_rects) labels.push_back(moved(label));
        meet_outlines(routes_, ends, labels);
    }

    void draw_edges() {
        const std::vector<std::vector<RectF>> jumps = line_jumps(routes_, options_, source_.type_name());
        for (std::size_t k = 0; k < drawn_.size(); ++k) {
            const Edge& edge = *drawn_[k];
            const std::vector<Point>& route = routes_[k];
            if (route.size() < 2) {
                warn(edge.line, "there is no way for the connection from '" + block(edge.from).id + "' to '" +
                                    block(edge.to).id + "' (not drawn)");
                continue;
            }
            ShapeStyle line;
            line.stroke = sty_.edge;
            line.stroke_width = edge.stroke == Stroke::Thick ? 3.0 : 1.4;
            if (edge.stroke == Stroke::Dotted) line.dash = cplot::DashPattern{{3.0, 3.0}};
            std::vector<RectF> gaps = jumps[k];
            const RectF label = moved(layout_.label_rects[k]);
            const bool labelled = !edge_labels_[k].empty();
            if (labelled) gaps.push_back(label);
            const auto back = [](Marker marker) {
                return marker == Marker::None ? 0.0 : marker == Marker::Cross ? 6.0 : 8.0;
            };
            std::vector<Point> drawn = retract_end(route, back(edge.end));
            std::reverse(drawn.begin(), drawn.end());
            drawn = retract_end(std::move(drawn), back(edge.start));
            std::reverse(drawn.begin(), drawn.end());
            canvas_.polyline_around(drawn, gaps, line);
            draw_marker(edge.end, route.back(), route[route.size() - 2], sty_.edge, line.stroke_width - 1.4);
            draw_marker(edge.start, route.front(), route[1], sty_.edge, line.stroke_width - 1.4);
            if (labelled) edge_labels_[k].draw(canvas_, middle(label), sty_.text);
            double x0 = route.front().x, y0 = route.front().y, x1 = x0, y1 = y0;
            for (const Point p : route) {
                x0 = std::min(x0, p.x);
                y0 = std::min(y0, p.y);
                x1 = std::max(x1, p.x);
                y1 = std::max(y1, p.y);
            }
            add_region("#" + std::to_string(k), edge.line, 1 /* HitRole::Edge */, {x0, y0, x1 - x0, y1 - y0}, route);
        }
    }

    const Document& source_;
    const RenderOptions& options_;
    DiagramStyle sty_;
    block::Model model_;
    Font font_;
    double gap_ = kGap;
    std::vector<Label> labels_;          ///< per block
    std::vector<DagNodeSize> least_;     ///< per block, the size it needs
    std::vector<DagNodeSize> inner_;     ///< per block that keeps its form, the text it is made for
    std::vector<Slot> slots_;
    std::vector<Grid> grids_;
    std::vector<RectF> rects_;
    OrthoGraph graph_;
    std::vector<int> boxes_, frames_;    ///< the block of each box and frame of the graph
    std::vector<const Edge*> drawn_;     ///< the edge of each connection of the graph
    std::vector<Label> edge_labels_;
    OrthoResult layout_;
    std::vector<std::vector<Point>> routes_;
    std::vector<RectF> titles_;          ///< per frame of the graph
    Canvas canvas_;
};

} // namespace

cplot::Scene build_block(const Document& source, const RenderOptions& options) {
    return Builder(source, options).run();
}

} // namespace cdiagram::detail
