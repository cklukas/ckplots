// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Flowchart (`flowchart`/`graph`): what is drawn, and where. Four parts work
// together, and each knows only its own subject:
//
//   flow_parser   source statements → the model (nodes, links, subgraphs)
//   flow_shapes   a shape and the size of its text → outline and strokes
//   dag_layout    sizes and connections → places and routes
//   this file     measures the texts, resolves the styles, draws the result
//
// docs/mermaid-support.md lists what of Mermaid's flowchart is supported.

#include <algorithm>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <ckplots/math.hpp>
#include <cworks/app_error.hpp>

#include "cdiagram/error.hpp"
#include "builders.hpp"
#include "canvas.hpp"
#include "dag_layout.hpp"
#include "diagnostics.hpp"
#include "flow_model.hpp"
#include "flow_shapes.hpp"
#include "frame_title.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "placement_layout.hpp"
#include "source.hpp"
#include "style.hpp"
#include "styleprops.hpp"

namespace cdiagram::detail {

namespace {

using flow::Figure;
using flow::Marker;

/// How much tint ONE cluster frame at `depth` paints, so that the tint
/// accumulated through its ancestors lands on a bounded ladder rather than
/// compounding toward black.
///
/// A frame paints over the frames enclosing it, so a fixed per-frame alpha
/// accumulates: at the 32% sty.grid carries, two nested frames reached 54%
/// and three reached 69%, and the muted title fell from an already-marginal
/// 3.1:1 contrast to 1.5:1 and then 1.2:1 — a heading nobody can read.
///
/// Each level therefore adds kPerLevel of the REMAINING headroom until the
/// total reaches kCap, after which a deeper frame adds nothing and is read
/// from its stroke and title alone. kPerLevel is the weight kanban gives a
/// lane, which is the same visual job. kCap is where the muted title still
/// clears the 4.5:1 that text of its size needs: 0.18 leaves it at 4.6:1 on
/// white, and every shallower level is lighter still.
constexpr double kClusterTintPerLevel = 0.06;
constexpr double kClusterTintCap = 0.18;

double cluster_tint_total(int depth) {
    // 1-(1-a)^(depth+1) is the accumulation of depth+1 coats of alpha a.
    return std::min(kClusterTintCap,
                    1.0 - ckplots::math::pow(1.0 - kClusterTintPerLevel, depth + 1));
}

double cluster_tint_alpha(int depth) {
    const double below = depth > 0 ? cluster_tint_total(depth - 1) : 0.0;
    if (below >= 1.0) return 0.0;
    // What this coat must carry to lift `below` to the total for `depth`.
    return (cluster_tint_total(depth) - below) / (1.0 - below);
}

constexpr double kMargin = 22.0;       ///< around the drawing
constexpr double kClusterPad = 12.0;   ///< between a frame and its members
constexpr double kTitleGap = 4.0;      ///< above and below a frame's title

/// What the front matter says about this diagram, with Mermaid's keys.
struct Settings {
    double wrap = 200.0;
    double margin = kMargin;
    double title_top = 0.0;     ///< extra room above a subgraph's title
    double title_bottom = 0.0;
    flow::Padding padding{};
    DagCurve curve = DagCurve::Smooth;
    DagParams layout{};
};

Settings read_settings(const Document& document, const RenderOptions& options) {
    const FrontMatter matter(document, options, "flowchart");
    Settings s;
    s.wrap = matter.wrap_width("wrappingWidth", s.wrap);
    // Bounded: a typing error must not make a drawing nobody can open.
    const auto length = [&](std::string_view key, double fallback, double least) {
        const std::optional<double> value = matter.number(key);
        if (!value) return fallback;
        if (*value >= least && *value <= 1000.0) return *value;
        diagnose(options, cworks::Diagnostic::Severity::Warning,
                 "flowchart: config.flowchart." + std::string(key) + " must lie between " +
                     std::to_string(static_cast<int>(least)) + " and 1000 (ignored)");
        return fallback;
    };
    s.layout.node_sep = length("nodeSpacing", s.layout.node_sep, 1.0);
    s.layout.rank_sep = length("rankSpacing", s.layout.rank_sep, 1.0);
    s.margin = length("diagramPadding", s.margin, 0.0);
    s.title_top = length("subGraphTitleMargin.top", 0.0, 0.0);
    s.title_bottom = length("subGraphTitleMargin.bottom", 0.0, 0.0);
    // Mermaid has one padding, 15 by default, for both directions; here text
    // has less above it than beside it, and both follow the number.
    if (const double padding = length("padding", -1.0, 0.0); padding >= 0.0)
        s.padding = {padding * s.padding.x / 15.0, padding * s.padding.y / 15.0};
    if (const std::optional<std::string> name = matter.text("curve")) {
        if (const std::optional<DagCurve> curve = flow::curve_by_name(*name)) s.curve = *curve;
        else
            diagnose(options, cworks::Diagnostic::Severity::Warning,
                     "flowchart: unknown curve '" + excerpt(*name) + "' (ignored)");
    }
    // A subgraph without a direction follows the one around it, which is what
    // this key asks for.
    if (!matter.boolean("inheritDir").value_or(true))
        diagnose(options, cworks::Diagnostic::Severity::Warning,
                 "flowchart: a subgraph without a direction always follows the one around it "
                 "(config.flowchart.inheritDir: false is ignored)");
    return s;
}

/// The colours of everything no style says otherwise about: the mode's, or
/// what `config.themeVariables` sets, by Mermaid's names. A name for one kind
/// of element goes before the general one.
struct Colors {
    StyleProps node{};
    StyleProps cluster{};
    StyleProps edge{};
};

Colors read_colors(const Document& document, const RenderOptions& options) {
    const FrontMatter variables(document, options, "themeVariables");
    const auto color = [&](std::initializer_list<std::string_view> names) {
        std::optional<Color> found;
        for (const std::string_view name : names) {
            const std::optional<std::string> value = variables.text(name);
            if (!value) continue;
            const std::optional<Color> read = cplot::parse_css_color(*value);
            if (!read)
                diagnose(options, cworks::Diagnostic::Severity::Warning,
                         "flowchart: config.themeVariables." + std::string(name) + ": unrecognized colour '" +
                             excerpt(*value) + "' (ignored)");
            else if (!found)
                found = read;
        }
        return found;
    };
    Colors colors;
    colors.node.fill = color({"mainBkg", "primaryColor"});
    colors.node.stroke = color({"nodeBorder", "primaryBorderColor"});
    colors.node.text = color({"nodeTextColor", "primaryTextColor"});
    colors.cluster.fill = color({"clusterBkg"});
    colors.cluster.stroke = color({"clusterBorder"});
    colors.cluster.text = color({"titleColor"});
    colors.edge.stroke = color({"defaultLinkColor", "lineColor"});
    colors.edge.text = color({"textColor"});
    return colors;
}

/// `over` on top of `under`. A fill that replaces another takes the text
/// colour that was meant for the other with it.
StyleProps layered(StyleProps under, const StyleProps& over) {
    if (over.fill) under.text.reset();
    under.merge(over);
    return under;
}

/// `font` with what a style says about it.
Font styled(Font font, const StyleProps& style) {
    if (style.font_size) font.size = *style.font_size;
    if (style.bold) font.weight = *style.bold ? cplot::FontWeight::Bold : cplot::FontWeight::Normal;
    if (style.italic) font.style = *style.italic ? cplot::FontStyle::Italic : cplot::FontStyle::Normal;
    return font;
}

/// How far a marker reaches back from the tip of its line. The line stops
/// there, so that only the marker forms the end.
double reach_of(Marker marker) {
    switch (marker) {
    case Marker::Arrow: return 9.0;
    case Marker::Circle: return 8.0;
    case Marker::Cross: return 9.0;
    case Marker::None: break;
    }
    return 0.0;
}

/// Draw `marker` with its tip at `tip`, coming from `from`.
void draw_marker(Canvas& canvas, Marker marker, Point tip, Point from, const Color& color) {
    const double length = ckplots::math::hypot(tip.x - from.x, tip.y - from.y);
    const double ux = length > 1e-9 ? (tip.x - from.x) / length : 1.0;
    const double uy = length > 1e-9 ? (tip.y - from.y) / length : 0.0;
    if (marker == Marker::Arrow) {
        canvas.arrow_head(tip, from, 10.0, 8.0, color);
    } else if (marker == Marker::Circle) {
        ShapeStyle dot;
        dot.fill = color;
        canvas.circle({tip.x - ux * 4.0, tip.y - uy * 4.0}, 4.0, dot);
    } else if (marker == Marker::Cross) {
        const Point c{tip.x - ux * 5.0, tip.y - uy * 5.0};
        ShapeStyle bar;
        bar.stroke = color;
        bar.stroke_width = 1.8;
        canvas.line({c.x - 4.0, c.y - 4.0}, {c.x + 4.0, c.y + 4.0}, bar);
        canvas.line({c.x - 4.0, c.y + 4.0}, {c.x + 4.0, c.y - 4.0}, bar);
    }
}

class Builder {
public:
    Builder(const Document& document, const RenderOptions& options)
        : document_(document), options_(options), style_(style_for(options)), font_(options.theme.base_font()),
          settings_(read_settings(document, options)), colors_(read_colors(document, options)),
          model_(flow::parse(document, options)) {}

    cplot::Scene build() {
        describe();
        lay_out();
        canvas_.background = style_.page;
        canvas_.width = layout_.width + 2.0 * settings_.margin;
        canvas_.height = layout_.height + 2.0 * settings_.margin;
        draw_clusters();
        draw_edges();
        draw_nodes();
        return canvas_.bake();
    }

private:
    Label label(const std::string& text, std::size_t line, const StyleProps& style, double wrap) const {
        return make_label(text, {&options_, "flowchart", line}, {styled(font_, style), wrap});
    }
    Point shift(Point p) const { return {p.x + settings_.margin, p.y + settings_.margin}; }
    RectF shift(RectF r) const { return {r.x + settings_.margin, r.y + settings_.margin, r.w, r.h}; }
    void report(cworks::Diagnostic::Severity severity, std::size_t line, std::string_view what) const {
        diagnose(options_, severity, at_line("flowchart", line, what));
    }

    /// Measure everything and state it to the layout.
    void describe() {
        for (const flow::Cluster& cluster : model_.clusters) {
            DagCluster frame;
            frame.parent = cluster.parent;
            frame.dir = cluster.dir;
            graph_.clusters.push_back(frame);
            cluster_styles_.push_back(layered(colors_.cluster, model_.sheet.resolve(cluster.id, false)));
        }
        for (const flow::Node& node : model_.nodes) graph_.node_cluster.push_back(node.cluster);
        read_edge_labels();
        for (std::size_t k = 0; k < model_.edges.size(); ++k) {
            const flow::Edge& e = model_.edges[k];
            DagEdge edge{e.from, e.to};
            edge.line = model_.link_words[e.words].line;
            edge.label = {edge_label(k).width(), edge_label(k).height()};
            edge.min_length = e.length;
            edge.curve = e.curve.value_or(settings_.curve);
            edge.copied_lines = copied_lines_[k];
            graph_.edges.push_back(edge);
        }
        // A bar lies across the flow, so its shape depends on which way the
        // subgraph it stands in reads.
        settings_.layout.dir = model_.dir;
        settings_.layout.type = "flowchart";
        graph_.nodes.resize(model_.nodes.size());
        directions_ = cluster_directions(graph_, model_.dir);
        for (std::size_t i = 0; i < model_.nodes.size(); ++i) {
            const flow::Node& node = model_.nodes[i];
            node_styles_.push_back(layered(colors_.node, model_.sheet.resolve(node.id)));
            node_labels_.push_back(label(node.text, node.line, node_styles_.back(), settings_.wrap));
            figures_.push_back(figure(i, {}));
            if (!figures_.back().holds_text && node.titled && !node_labels_.back().empty())
                report(cworks::Diagnostic::Severity::Note, node.line,
                       "the shape of '" + node.id + "' is a symbol without a text: '" +
                           excerpt(node_labels_.back().text()) + "' is not drawn");
            graph_.nodes[i] = figures_.back().size;
        }
    }

    /// Set the texts of the links: a text once for all the edges of its link
    /// that have it in the same font. Each of them draws it again, though, and
    /// `a & b & … -->|text| c & d & …` is a few bytes more for as many copies
    /// as there may be edges, so how much text they make is limited before any
    /// of it is drawn: here for the texts alone, by the layout together with
    /// the bends. A text that is drawn once is as long as the source.
    void read_edge_labels() {
        constexpr std::size_t kLineLength = 50;
        std::map<std::tuple<std::size_t, double, bool, bool>, std::size_t> known;
        std::vector<std::size_t> edges_of(model_.link_words.size(), 0);
        std::size_t lines = 0;
        for (const flow::Edge& e : model_.edges) {
            const flow::LinkWords& words = model_.link_words[e.words];
            const Font font = styled(font_, e.style);
            const auto [it, fresh] = known.emplace(
                std::tuple(e.words, font.size, font.weight == cplot::FontWeight::Bold,
                           font.style == cplot::FontStyle::Italic), edge_labels_.size());
            if (fresh) edge_labels_.push_back(label(words.text, words.line, e.style, settings_.wrap));
            edge_label_of_.push_back(it->second);
            const bool again = ++edges_of[e.words] > 1;
            copied_lines_.push_back(
                again ? edge_labels_[it->second].run_count() + words.text.size() / kLineLength : 0);
            lines += copied_lines_.back();
            if (lines > kMaxDagParts) refuse_copies(e.words);
        }
    }
    [[noreturn]] void refuse_copies(std::size_t words) const {
        const auto times = std::count_if(model_.edges.begin(), model_.edges.end(),
                                         [&](const flow::Edge& e) { return e.words == words; });
        throw Error(cworks::validation_failed(
            at_line("flowchart", model_.link_words[words].line,
                    "the text of this link would be drawn " + std::to_string(times) +
                        " times, once on each of its edges, and all such texts together have more than 65536 lines: "
                        "shorten the text, or join fewer nodes with one link")));
    }
    const Label& edge_label(std::size_t k) const { return edge_labels_[edge_label_of_[k]]; }

    /// The figure of a node, with `more` room inside than its text needs.
    flow::Figure figure(std::size_t i, DagNodeSize more) const {
        const flow::Node& node = model_.nodes[i];
        const DagNodeSize text{node_labels_[i].width() + more.w, node_labels_[i].height() + more.h};
        if (node.picture) return flow::figure_of(*node.picture, text);
        const FlowDir dir = node.cluster >= 0 ? directions_[node.cluster] : model_.dir;
        return flow::figure_of(node.shape, text, settings_.padding, dir);
    }

    /// The titles of the subgraphs, and the room their frames need.
    void set_titles() {
        for (std::size_t c = 0; c < model_.clusters.size(); ++c) {
            const flow::Cluster& cluster = model_.clusters[c];
            const LabelSite site{&options_, "flowchart", cluster.line};
            titles_.push_back(FrameTitle(parse_label(cluster.text, site),
                                         {styled(font_, cluster_styles_[c]), settings_.wrap}));
            DagCluster& frame = graph_.clusters[c];
            frame.margin = {kClusterPad, kClusterPad, kClusterPad, kClusterPad};
            titles_.back().ask_room(frame, kTitleGap + settings_.title_top,
                                    kTitleGap + settings_.title_bottom + 6.0, kClusterPad);
        }
    }

    void lay_out() {
        set_titles();
        layout_ = layout_dag(graph_, settings_.layout);
        // A node at which many edges end is as long as they need. A picture and
        // a symbol keep their size.
        bool grown = false;
        const std::vector<DagNodeSize> missing = missing_room(graph_, settings_.layout, layout_);
        for (std::size_t i = 0; i < missing.size(); ++i) {
            if ((missing[i].w <= 0.0 && missing[i].h <= 0.0) || model_.nodes[i].picture || !figures_[i].holds_text)
                continue;
            figures_[i] = figure(i, missing[i]);
            graph_.nodes[i] = figures_[i].size;
            grown = true;
        }
        if (grown) {
            layout_ = {};  // its lines can be megabytes
            layout_ = layout_dag(graph_, settings_.layout);
        }

        // Authored placement (the documented front-matter extension) corrects
        // the computed layout; it never replaces it. A diagram with no block,
        // or one read by a renderer that ignores the key, draws exactly as it
        // always did.
        const Placement placement = Placement::parse(document_.text(), options_.diagnostics);
        placed_ = !placement.empty();
        if (placed_) {
            std::vector<std::string> keys;
            for (const flow::Node& node : model_.nodes) keys.push_back(node.id);
            apply_placement(placement, keys, graph_, layout_, options_.diagnostics);
        }

        // Where the edges run, cut at the outlines of the nodes they join.
        const auto outline = [&](DagEnd end) {
            return end.is_cluster ? std::vector<Point>{}
                                  : flow::outline_at(figures_[end.index], shift(layout_.centers[end.index]));
        };
        routes_ = std::move(layout_.routes);
        for (std::size_t k = 0; k < routes_.size(); ++k) {
            for (Point& p : routes_[k]) p = shift(p);
            routes_[k] = clip_route(std::move(routes_[k]), outline(model_.edges[k].from), outline(model_.edges[k].to));
        }
    }

    /// The frames of the subgraphs, drawn first so that the graph stands on
    /// them; the outer ones before those inside.
    void draw_clusters() {
        std::vector<int> depth(model_.clusters.size(), 0);
        for (std::size_t c = 0; c < depth.size(); ++c)
            if (const int p = model_.clusters[c].parent; p >= 0) depth[c] = depth[p] + 1;
        for (std::size_t c = 0; c < depth.size(); ++c) {
            const flow::Cluster& cluster = model_.clusters[c];
            const StyleProps& style = cluster_styles_[c];
            const RectF frame = shift(layout_.cluster_rects[c]);
            if (options_.regions != nullptr && !cluster.id.empty())
                options_.regions->push_back({cluster.id, 2 /* HitRole::Group */, frame, {}, {}, {}, cluster.line});
            if (const auto it = model_.links.find(cluster.id); it != model_.links.end() && !cluster.id.empty())
                canvas_.add_link(frame, it->second->href, it->second->title, it->second->target);
            ShapeStyle fs;
            fs.stroke = style.stroke.value_or(style_.entity_stroke);
            fs.stroke_width = style.stroke_width.value_or(1.2);
            // A faint tint so the group reads as one region — and a tint a
            // nested frame does not compound into a dark one. An author who
            // names a fill gets that fill: only the default is derived.
            fs.fill = style.fill.value_or(style_.grid.with_alpha(cluster_tint_alpha(depth[c])));
            if (style.dash) fs.dash = *style.dash;
            canvas_.rounded_rect(frame, 6.0, fs);
            if (titles_[c].empty() || frame.w <= 0.0) continue;
            const RectF place = shift(layout_.title_rects[c]);
            title_rects_.push_back(place);
            const Color color = style.text   ? *style.text
                                : style.fill ? text_on(*style.fill, style_)
                                             : style_.muted;
            titles_[c].way(layout_.title_ways[c])
                .draw(canvas_, {place.x + place.w / 2.0, place.y + place.h / 2.0}, color);
        }
    }

    void draw_edges() {
        std::size_t ordinal = 0;
        for (std::size_t k = 0; k < model_.edges.size(); ++k) {
            const flow::Edge& e = model_.edges[k];
            if (e.stroke == flow::Stroke::Invisible) continue; // it only shapes the layout
            const std::vector<Point> route = std::move(routes_[k]);
            if (route.size() < 2) {
                report(cworks::Diagnostic::Severity::Warning, model_.link_words[e.words].line,
                       "this link joins a subgraph to something inside it and was not drawn");
                continue;
            }
            StyleProps style = colors_.edge;
            style.merge(e.style);
            const Color color = style.stroke.value_or(style_.edge);
            ShapeStyle line;
            line.stroke = color;
            line.stroke_width = style.stroke_width.value_or(e.stroke == flow::Stroke::Thick ? 2.6 : 1.5);
            if (style.dash) line.dash = *style.dash;
            else if (e.stroke == flow::Stroke::Dotted) line.dash = cplot::DashPattern{{3.0, 3.0}};

            std::vector<Point> stroke = retract_end(route, reach_of(e.end));
            std::reverse(stroke.begin(), stroke.end());
            stroke = retract_end(std::move(stroke), reach_of(e.start));
            std::reverse(stroke.begin(), stroke.end());
            const RectF label_rect = shift(layout_.label_rects[k]);
            std::vector<RectF> gaps = title_rects_;
            gaps.push_back(label_rect);
            if (placed_) // by hand, without regard to what the edges pass
                for (const RectF& r : layout_.label_rects) gaps.push_back(shift(r));
            canvas_.polyline_around(stroke, gaps, line);
            draw_marker(canvas_, e.end, route.back(), route[route.size() - 2], color);
            draw_marker(canvas_, e.start, route.front(), route[1], color);
            if (options_.regions != nullptr) add_region(route, ordinal++, model_.link_words[e.words].line);
            edge_label(k).draw(canvas_, {label_rect.x + label_rect.w / 2.0, label_rect.y + label_rect.h / 2.0},
                               style.text.value_or(style_.muted));
        }
    }

    /// A connection's clickable region is the box its route occupies, grown so
    /// a one-pixel line is still something a person can hit. Named by ordinal
    /// because connections have no key of their own — the model lists them in
    /// the same source order.
    void add_region(const std::vector<Point>& route, std::size_t ordinal, std::size_t line) const {
        double min_x = route.front().x, max_x = min_x, min_y = route.front().y, max_y = min_y;
        for (const Point& p : route) {
            min_x = std::min(min_x, p.x);
            max_x = std::max(max_x, p.x);
            min_y = std::min(min_y, p.y);
            max_y = std::max(max_y, p.y);
        }
        constexpr double kGrip = 5.0;
        DrawnRegion region{"#" + std::to_string(ordinal), 1 /* HitRole::Edge */,
                           RectF{min_x - kGrip, min_y - kGrip, (max_x - min_x) + 2.0 * kGrip,
                                 (max_y - min_y) + 2.0 * kGrip}};
        region.path = route;
        region.line = line;
        options_.regions->push_back(std::move(region));
    }

    void draw_nodes() {
        for (std::size_t i = 0; i < model_.nodes.size(); ++i) {
            const flow::Node& node = model_.nodes[i];
            const StyleProps& style = node_styles_[i];
            const Figure& figure = figures_[i];
            const Point c = shift(layout_.centers[i]);
            ShapeStyle ink;
            ink.fill = style.fill.value_or(style_.node_fill);
            ink.stroke = style.stroke.value_or(style_.node_stroke);
            ink.stroke_width = style.stroke_width.value_or(1.0);
            if (style.dash) ink.dash = *style.dash;
            flow::draw_figure(canvas_, figure, c, ink);
            // Report where this node landed, so a consumer can turn a point
            // back into the object rather than guessing from the picture.
            const RectF box{c.x - figure.size.w / 2.0, c.y - figure.size.h / 2.0, figure.size.w, figure.size.h};
            if (options_.regions != nullptr) options_.regions->push_back({node.id, 0 /* HitRole::Node */, box});
            if (figure.holds_text) {
                const Color color = style.text                        ? *style.text
                                    : style.fill && figure.text_on_fill ? text_on(*style.fill, style_)
                                                                      : style_.text;
                node_labels_[i].draw(canvas_, {c.x + figure.text.x, c.y + figure.text.y}, color);
            }
            if (const auto it = model_.links.find(node.id); it != model_.links.end())
                canvas_.add_link(box, it->second->href, it->second->title, it->second->target);
        }
    }

    const Document& document_;
    const RenderOptions& options_;
    DiagramStyle style_;
    Font font_;
    Settings settings_;
    Colors colors_;
    flow::Model model_;

    std::vector<StyleProps> node_styles_{};
    std::vector<StyleProps> cluster_styles_{};
    std::vector<Label> node_labels_{};
    std::vector<Label> edge_labels_{};
    std::vector<std::size_t> edge_label_of_{}; ///< by edge
    std::vector<std::size_t> copied_lines_{};  ///< by edge, see DagEdge::copied_lines
    std::vector<FrameTitle> titles_{};
    std::vector<Figure> figures_{};

    DagGraph graph_{};
    std::vector<FlowDir> directions_{};  ///< in which the members of each subgraph are laid out
    DagResult layout_{};
    bool placed_ = false;
    std::vector<std::vector<Point>> routes_{};
    std::vector<RectF> title_rects_{};
    Canvas canvas_{};
};

} // namespace

cplot::Scene build_flowchart(const Document& source, const RenderOptions& options) {
    return Builder(source, options).build();
}

} // namespace cdiagram::detail
