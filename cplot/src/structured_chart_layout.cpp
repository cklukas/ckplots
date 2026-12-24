// ckplots cplot — deterministic whole-canvas layouts for structured charts
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "calendar_time.hpp"
#include "internal.hpp"
#include "label_layout.hpp"
#include "reach.hpp"
#include "text_block.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include <cworks/app_error.hpp>
#include <cworks/format.hpp>
#include <ckplots/math.hpp>

#include "cplot/text.hpp"
#include "cplot/ticks.hpp"

namespace cplot::detail {

Scene base_scene(const Figure& fig, const std::string& chart_title) {
    Scene scene;
    scene.width = fig.width();
    scene.height = fig.height();
    scene.background = fig.current_theme().page_background;
    scene.meta_title = !fig.metadata().title.empty() ? fig.metadata().title : chart_title;
    scene.meta_label = "Chart";
    scene.meta_role_description = "chart";
    scene.meta_description = !fig.metadata().description.empty() ? fig.metadata().description
                                                                 : fig.metadata().alt_text;
    scene.meta_extra = fig.metadata().extra;
    if (!fig.compatibility_profile().empty()) {
        scene.meta_generator =
            "cplot-version: " CPLOT_VERSION "; compatibility: " +
            fig.compatibility_profile();
    }
    if (fig.physical_size()) {
        scene.svg_width_attr = fig.physical_size()->first.svg_attribute();
        scene.svg_height_attr = fig.physical_size()->second.svg_attribute();
    }
    // No clip: a structured chart draws on the whole canvas, and the
    // rectangle it would have been cut to is the canvas. The layers are
    // filled by the caller and become the scene's content there.
    return scene;
}

namespace {

Color chart_color(const Theme& theme, std::size_t index) {
    return theme.palette.empty() ? colors::black : theme.series_color(index);
}

void add_text(std::vector<SceneItem>& items, Point pos, std::string text, Font font,
              Color color, HAlign horizontal = HAlign::Left,
              VAlign vertical = VAlign::Baseline, double rotation = 0.0) {
    items.emplace_back(std::in_place_type<TextItem>, TextItem{pos, std::move(text), std::move(font), color, horizontal,
                             vertical, rotation});
}

/// The chart's title across the top of the canvas and the height set aside for
/// it: two font sizes for one line, and a line more for each further one.
struct ChartTitle {
    TextBlock text;
    double height = 0.0;
};

ChartTitle fit_chart_title(const Figure& fig, const std::string& title) {
    const Theme& theme = fig.current_theme();
    ChartTitle out;
    out.text = fit_heading(title, {}, fig.width(), theme, default_text_measurer()).title;
    if (!out.text.empty())
        out.height = out.text.font.size * 2.0 + out.text.height - out.text.line_height;
    return out;
}

void add_chart_title(std::vector<SceneItem>& out, const ChartTitle& title, const Figure& fig,
                     double top) {
    add_text_block(out, title.text, {fig.width() / 2.0, top}, fig.current_theme().text_color,
                   HAlign::Center, VAlign::Top);
}

/// Both boundary curves of a ribbon, each sampled left-to-right (source edge
/// on the left, target edge on the right) with `segments + 1` points. Solid
/// fills join `top` with the reversed `bottom` into one polygon; the gradient
/// mode instead builds one quad per Bézier segment from adjacent points on the
/// two edges, so each quad can carry its own interpolated color.
struct RibbonEdges {
    std::vector<Point> top;
    std::vector<Point> bottom;
};

constexpr int kRibbonSegments = 24;

RibbonEdges ribbon_edges(Point source_top, Point target_top, double height) {
    const double middle = (source_top.x + target_top.x) / 2.0;
    const auto sample_curve = [&](Point p0, Point c0, Point c1, Point p1) {
        std::vector<Point> points;
        points.reserve(static_cast<std::size_t>(kRibbonSegments + 1));
        for (int i = 0; i <= kRibbonSegments; ++i) {
            const double t = static_cast<double>(i) / kRibbonSegments;
            const double u = 1.0 - t;
            const double b0 = u * u * u;
            const double b1 = 3.0 * u * u * t;
            const double b2 = 3.0 * u * t * t;
            const double b3 = t * t * t;
            points.push_back({b0 * p0.x + b1 * c0.x + b2 * c1.x + b3 * p1.x,
                              b0 * p0.y + b1 * c0.y + b2 * c1.y + b3 * p1.y});
        }
        return points;
    };
    const Point source_bottom{source_top.x, source_top.y + height};
    const Point target_bottom{target_top.x, target_top.y + height};
    RibbonEdges edges;
    edges.top =
        sample_curve(source_top, {middle, source_top.y}, {middle, target_top.y}, target_top);
    edges.bottom = sample_curve(source_bottom, {middle, source_bottom.y},
                                {middle, target_bottom.y}, target_bottom);
    return edges;
}

std::vector<Point> ribbon_polygon(Point source_top, Point target_top, double height) {
    const RibbonEdges edges = ribbon_edges(source_top, target_top, height);
    std::vector<Point> points = edges.top;
    points.reserve(edges.top.size() + edges.bottom.size());
    points.insert(points.end(), edges.bottom.rbegin(), edges.bottom.rend());
    return points;
}

struct SankeyModel {
    struct Link {
        int source = 0;
        int target = 0;
        double value = 0.0;
        struct Contributor {
            double value = 0.0;
            std::uint64_t hit_id = 0;
        };
        std::vector<Contributor> contributors;
    };
    std::vector<Link> links;
    std::vector<int> rank;
    std::vector<std::vector<int>> columns;
    std::vector<double> flow;
};

SankeyModel validate_sankey(const SankeyChart& chart) {
    if (chart.nodes.empty()) throw Error(cworks::validation_failed("sankey chart has no nodes"));
    if (chart.links.empty()) throw Error(cworks::validation_failed("sankey chart has no links"));
    std::map<std::string, int> ids;
    for (std::size_t i = 0; i < chart.nodes.size(); ++i) {
        const SankeyNode& node = chart.nodes[i];
        if (node.id.empty()) throw Error(cworks::validation_failed(
            "sankey node IDs must not be empty"));
        if (node.label.empty()) throw Error(cworks::validation_failed("sankey node '" + node.id +
            "' has no label"));
        if (!ids.emplace(node.id, static_cast<int>(i)).second)
            throw Error(cworks::validation_failed("duplicate sankey node ID '" + node.id + "'"));
    }

    SankeyModel model;
    std::map<std::pair<int, int>, std::size_t> edge_index;
    for (const SankeyLink& link : chart.links) {
        const auto source = ids.find(link.source);
        const auto target = ids.find(link.target);
        if (source == ids.end()) throw Error(cworks::validation_failed(
            "unknown sankey source node '" + link.source + "'"));
        if (target == ids.end()) throw Error(cworks::validation_failed(
            "unknown sankey target node '" + link.target + "'"));
        if (source->second == target->second)
            throw Error(cworks::validation_failed("sankey links cannot connect a node to itself ('"
                + link.source + "')"));
        if (!std::isfinite(link.value) || link.value <= 0.0)
            throw Error(cworks::validation_failed("sankey link '" + link.source + "' to '" +
                link.target + "' must have a finite positive value"));
        check_drawable({&link.value, 1}, "sankey chart");
        const std::pair<int, int> key{source->second, target->second};
        const auto [it, inserted] = edge_index.emplace(key, model.links.size());
        if (inserted)
            model.links.push_back({key.first, key.second, link.value, {}});
        else
            model.links[it->second].value += link.value;
        model.links[it->second].contributors.push_back({link.value, link.hit_id});
    }

    const int count = static_cast<int>(chart.nodes.size());
    std::vector<std::vector<int>> outgoing(static_cast<std::size_t>(count));
    std::vector<int> indegree(static_cast<std::size_t>(count), 0);
    for (const SankeyModel::Link& link : model.links) {
        outgoing[static_cast<std::size_t>(link.source)].push_back(link.target);
        ++indegree[static_cast<std::size_t>(link.target)];
    }
    std::vector<int> queue;
    std::vector<bool> pure_source(static_cast<std::size_t>(count), false);
    for (int node = 0; node < count; ++node)
        if (indegree[static_cast<std::size_t>(node)] == 0) {
            pure_source[static_cast<std::size_t>(node)] = true;
            queue.push_back(node);
        }
    model.rank.assign(static_cast<std::size_t>(count), 0);
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const int node = queue[head];
        for (const int target : outgoing[static_cast<std::size_t>(node)]) {
            model.rank[static_cast<std::size_t>(target)] =
                std::max(model.rank[static_cast<std::size_t>(target)],
                         model.rank[static_cast<std::size_t>(node)] + 1);
            if (--indegree[static_cast<std::size_t>(target)] == 0) queue.push_back(target);
        }
    }
    if (queue.size() != chart.nodes.size()) throw Error(cworks::validation_failed(
        "sankey chart links must be acyclic"));

    const int maximum_rank = *std::max_element(model.rank.begin(), model.rank.end());
    if (maximum_rank == 0) throw Error(cworks::validation_failed(
        "sankey chart needs at least two connected stages"));
    switch (chart.alignment) {
    case SankeyAlignment::Justify:
        // Terminal nodes share the right edge even when their path is
        // shorter than another component. Links may span columns; sinks
        // should not stop in an arbitrary interior column merely because
        // their route is short.
        for (int node = 0; node < count; ++node)
            if (outgoing[static_cast<std::size_t>(node)].empty())
                model.rank[static_cast<std::size_t>(node)] = maximum_rank;
        break;
    case SankeyAlignment::Left:
        break; // the longest-path stage is the left alignment
    case SankeyAlignment::Right: {
        // Distance to the farthest sink, walked over the reversed
        // topological order the Kahn queue already provides.
        std::vector<int> height(static_cast<std::size_t>(count), 0);
        for (std::size_t head = queue.size(); head-- > 0;) {
            const int node = queue[head];
            for (const int target : outgoing[static_cast<std::size_t>(node)])
                height[static_cast<std::size_t>(node)] =
                    std::max(height[static_cast<std::size_t>(node)],
                             height[static_cast<std::size_t>(target)] + 1);
        }
        for (int node = 0; node < count; ++node)
            model.rank[static_cast<std::size_t>(node)] =
                maximum_rank - height[static_cast<std::size_t>(node)];
        break;
    }
    case SankeyAlignment::Center:
        // Pure sources sit one column left of their first target; every
        // node that receives flow keeps its longest-path stage.
        for (int node = 0; node < count; ++node) {
            if (pure_source[static_cast<std::size_t>(node)] &&
                !outgoing[static_cast<std::size_t>(node)].empty()) {
                int nearest = maximum_rank;
                for (const int target : outgoing[static_cast<std::size_t>(node)])
                    nearest = std::min(nearest, model.rank[static_cast<std::size_t>(target)]);
                model.rank[static_cast<std::size_t>(node)] = std::max(0, nearest - 1);
            }
        }
        break;
    }
    model.columns.resize(static_cast<std::size_t>(maximum_rank + 1));
    for (int node = 0; node < count; ++node)
        model.columns[static_cast<std::size_t>(model.rank[static_cast<std::size_t>(node)])]
            .push_back(node);

    std::vector<double> incoming(static_cast<std::size_t>(count), 0.0);
    std::vector<double> outgoing_sum(static_cast<std::size_t>(count), 0.0);
    for (const SankeyModel::Link& link : model.links) {
        outgoing_sum[static_cast<std::size_t>(link.source)] += link.value;
        incoming[static_cast<std::size_t>(link.target)] += link.value;
    }
    double largest = 0.0;
    for (const double sum : outgoing_sum) largest = std::max(largest, sum);
    check_measurable(largest, "sankey chart");
    model.flow.resize(static_cast<std::size_t>(count));
    for (int node = 0; node < count; ++node) {
        model.flow[static_cast<std::size_t>(node)] =
            std::max(incoming[static_cast<std::size_t>(node)],
                     outgoing_sum[static_cast<std::size_t>(node)]);
        if (model.flow[static_cast<std::size_t>(node)] <= 0.0)
            throw Error(cworks::validation_failed("sankey node '" +
                chart.nodes[static_cast<std::size_t>(node)].id + "' is not connected"));
    }
    return model;
}

double validate_treemap_node(const TreemapNode& node, std::set<std::string>& ids,
                             std::map<const TreemapNode*, double>& weights, int depth = 1) {
    if (depth > kMaxTreemapLevels)
        throw Error(cworks::validation_failed("treemap has more than " +
                                              std::to_string(kMaxTreemapLevels) + " levels"));
    if (node.id.empty()) throw Error(cworks::validation_failed(
        "treemap node IDs must not be empty"));
    if (node.label.empty()) throw Error(cworks::validation_failed("treemap node '" + node.id +
        "' has no label"));
    if (!ids.insert(node.id).second) throw Error(cworks::validation_failed(
        "duplicate treemap node ID '" + node.id + "'"));
    if (node.color_value && !std::isfinite(*node.color_value))
        throw Error(cworks::validation_failed(
            "treemap node '" + node.label + "' has a non-finite color value"));
    for (const std::optional<double>& number : {node.value, node.color_value})
        if (number) check_drawable({&*number, 1}, "treemap chart");
    if (node.children.empty()) {
        if (!node.value || !std::isfinite(*node.value) || *node.value <= 0.0)
            throw Error(cworks::validation_failed("treemap leaf '" + node.label +
                "' needs a finite positive value"));
        weights[&node] = *node.value;
        return *node.value;
    }
    double total = 0.0;
    for (const TreemapNode& child : node.children)
        total += validate_treemap_node(child, ids, weights, depth + 1);
    if (node.value) {
        if (!std::isfinite(*node.value) || *node.value <= 0.0)
            throw Error(cworks::validation_failed("treemap branch '" + node.label +
                "' has an invalid value"));
        const double tolerance = total * 1e-9; // both are positive
        if (std::abs(*node.value - total) > tolerance)
            throw Error(cworks::validation_failed("treemap branch '" + node.label +
                "' value does not equal the sum of its children"));
    }
    weights[&node] = total;
    return total;
}

/// Resolved continuous color measure per node (leaves and branches), the
/// finite [min, max] actually present anywhere in the chart, and whether
/// any node resolved one at all. A branch's resolved value is the
/// SIZE-weighted mean of its children's resolved values (sizes come from
/// `weights`, the same map validate_treemap_node built for layout);
/// children with no resolved color contribute neither a numerator nor a
/// denominator term, so an uncolored sibling cannot pull the mean toward
/// it. A branch whose children are all uncolored has no resolved value
/// either, and falls back to the missing-color rule at render time, same
/// as an uncolored leaf. Any color_value set directly on a branch node is
/// ignored — branch colors are always computed, never authored.
struct TreemapColorModel {
    std::map<const TreemapNode*, double> resolved;
    double data_min = 0.0;
    double data_max = 0.0;
    bool active = false;
};

std::optional<double> resolve_treemap_color_node(const TreemapNode& node,
                                                 const std::map<const TreemapNode*, double>& weights,
                                                 TreemapColorModel& model) {
    std::optional<double> value;
    if (node.children.empty()) {
        value = node.color_value;
    } else {
        double weighted_sum = 0.0;
        double weight_total = 0.0;
        // Child order, not the weights map's pointer-keyed order:
        // summation must not depend on map/hash internals.
        for (const TreemapNode& child : node.children) {
            const std::optional<double> child_value =
                resolve_treemap_color_node(child, weights, model);
            if (!child_value) continue;
            const double child_weight = weights.at(&child);
            weighted_sum += child_weight * *child_value;
            weight_total += child_weight;
        }
        if (weight_total > 0.0) value = weighted_sum / weight_total;
    }
    if (value) {
        model.resolved.emplace(&node, *value);
        if (!model.active) {
            model.data_min = model.data_max = *value;
            model.active = true;
        } else {
            model.data_min = std::min(model.data_min, *value);
            model.data_max = std::max(model.data_max, *value);
        }
    }
    return value;
}

TreemapColorModel resolve_treemap_colors(const TreemapChart& chart,
                                         const std::map<const TreemapNode*, double>& weights) {
    TreemapColorModel model;
    for (const TreemapNode& root : chart.roots) resolve_treemap_color_node(root, weights, model);
    if (model.active)
        std::tie(model.data_min, model.data_max) =
            widened_when_constant(model.data_min, model.data_max);
    return model;
}

struct WeightedNode {
    const TreemapNode* node = nullptr;
    double weight = 0.0;
};

void layout_binary(const std::vector<WeightedNode>& nodes, std::size_t first,
                   std::size_t last, RectF rect,
                   std::vector<std::pair<const TreemapNode*, RectF>>& output) {
    if (first >= last) return;
    if (last - first == 1) {
        output.push_back({nodes[first].node, rect});
        return;
    }
    const double total = std::accumulate(
        nodes.begin() + static_cast<std::ptrdiff_t>(first),
        nodes.begin() + static_cast<std::ptrdiff_t>(last), 0.0,
        [](double sum, const WeightedNode& node) { return sum + node.weight; });
    double before = 0.0;
    std::size_t split = first + 1;
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = first + 1; i < last; ++i) {
        before += nodes[i - 1].weight;
        const double difference = std::abs(total / 2.0 - before);
        if (difference < best) {
            best = difference;
            split = i;
        }
    }
    const double first_weight = std::accumulate(
        nodes.begin() + static_cast<std::ptrdiff_t>(first),
        nodes.begin() + static_cast<std::ptrdiff_t>(split), 0.0,
        [](double sum, const WeightedNode& node) { return sum + node.weight; });
    const double fraction = first_weight / total;
    RectF a = rect;
    RectF b = rect;
    if (rect.w >= rect.h) {
        a.w = rect.w * fraction;
        b.x += a.w;
        b.w -= a.w;
    } else {
        a.h = rect.h * fraction;
        b.y += a.h;
        b.h -= a.h;
    }
    layout_binary(nodes, first, split, a, output);
    layout_binary(nodes, split, last, b, output);
}

std::vector<std::pair<const TreemapNode*, RectF>> layout_children(
    const std::vector<TreemapNode>& children, RectF rect,
    const std::map<const TreemapNode*, double>& weights) {
    std::vector<WeightedNode> ordered;
    ordered.reserve(children.size());
    for (const TreemapNode& child : children) ordered.push_back({&child, weights.at(&child)});
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const WeightedNode& a, const WeightedNode& b) {
                         return a.weight > b.weight;
                     });
    std::vector<std::pair<const TreemapNode*, RectF>> result;
    layout_binary(ordered, 0, ordered.size(), rect, result);
    return result;
}

/// The texts of a treemap are set no smaller than this to make them fit.
constexpr double kSmallestTileFont = 8.0;

/// `font` smaller by as many whole points as it takes for `text` to be at most
/// `width` wide and for the size to be at most `most`; nothing when even the
/// smallest size is too large.
std::optional<Font> font_that_fits(const std::string& text, const Font& font, double width,
                                   double most, const TextMeasurer& measurer) {
    if (!(width > 0.0)) return std::nullopt;
    const double needed = measurer.measure(text, font).width;
    // The width of a text goes with its size; the margin is for rounding.
    if (needed > width) most = std::min(most, font.size * width / needed * (1.0 - 1e-9));
    if (most >= font.size) return font;
    const double least = std::min(kSmallestTileFont, font.size);
    if (!(most >= least)) return std::nullopt;
    return font.with_size(std::max(least, font.size - std::ceil(font.size - most)));
}

/// Draws the tiles of a treemap and keeps what it has no room to say.
class TreemapPainter {
public:
    TreemapPainter(const TreemapChart& chart, const Theme& theme, const TextMeasurer& text,
                   const std::map<const TreemapNode*, double>& weights,
                   const TreemapColorModel& colors, PanelLayers& panel)
        : chart_(chart), theme_(theme), text_(text), weights_(weights), colors_(colors),
          panel_(panel), label_font_(theme.base_font()) {
        if (chart.label_size) label_font_.size = *chart.label_size;
    }

    void draw(const TreemapNode& node, RectF rect, std::size_t color_index,
              bool diversify_children = false) {
        const double inset = chart_.gap / 2.0;
        if (rect.w <= chart_.gap || rect.h <= chart_.gap) {
            leave_out(node);
            return;
        }
        rect.x += inset;
        rect.y += inset;
        rect.w -= inset * 2.0;
        rect.h -= inset * 2.0;
        if (node.hit_id != 0) panel_.hit_regions.push_back({rect, node.hit_id});

        const Color color = color_of(node, color_index);
        if (node.children.empty()) {
            draw_leaf(node, rect, color);
            return;
        }
        const double header = draw_frame(node, rect, color);
        const RectF content{rect.x, rect.y + header, rect.w, rect.h - header};
        for (const auto& [child, child_rect] : layout_children(node.children, content, weights_)) {
            const auto child_index = static_cast<std::size_t>(child - node.children.data());
            draw(*child, child_rect, diversify_children ? child_index : color_index);
        }
    }

    /// The labels without room, in drawing order.
    std::vector<std::string> take_unplaced() { return std::move(unplaced_); }

private:
    static std::string whole_text(const TreemapNode& node) {
        if (node.label.empty() || node.caption.empty()) return node.label + node.caption;
        return node.label + ": " + node.caption;
    }

    /// A tile that is no larger than its gap is not drawn, and neither is what
    /// it holds.
    void leave_out(const TreemapNode& node) {
        if (!node.label.empty()) unplaced_.push_back(whole_text(node));
        for (const TreemapNode& child : node.children) leave_out(child);
    }

    /// What the tile at `rect` did not say: by pointer, and a label in the
    /// list of those left out.
    void say_missing(const TreemapNode& node, const RectF& rect, bool labelled, bool captioned) {
        const bool no_label = !labelled && !node.label.empty();
        if (no_label) unplaced_.push_back(whole_text(node));
        if (no_label || (!captioned && !node.caption.empty()))
            panel_.tooltips.push_back({rect, whole_text(node)});
    }

    // Purely additive: with no color measure resolved anywhere in the
    // chart this reproduces the original rotating-palette color exactly,
    // byte for byte. Once a measure is in use, unresolved nodes (a leaf
    // with no color_value, or a branch whose children are all uncolored)
    // fall back to the scale's `missing` color instead of the palette.
    Color color_of(const TreemapNode& node, std::size_t color_index) const {
        if (!colors_.active) return node.fill.value_or(chart_color(theme_, color_index));
        const auto resolved = colors_.resolved.find(&node);
        return resolved != colors_.resolved.end()
                   ? chart_.color_scale.color(resolved->second, colors_.data_min, colors_.data_max)
                   : chart_.color_scale.missing;
    }

    /// The font of a caption beside a label in `label`: `usual` large, or as
    /// much smaller than the size asked for as the label is.
    Font caption_font(const Font& label, double usual) const {
        double least = std::min(kSmallestTileFont, label.size);
        if (chart_.caption_size) {
            usual = *chart_.caption_size * label.size / label_font_.size;
            least = std::min(least, *chart_.caption_size);
        }
        return label.with_size(std::max(least, usual));
    }

    void draw_leaf(const TreemapNode& node, const RectF& rect, Color color) {
        ShapeStyle tile;
        tile.fill = node.fill && !colors_.active ? color : color.with_alpha(0.72);
        tile.stroke = theme_.background;
        tile.stroke_width = chart_.border_width;
        panel_.marks.emplace_back(std::in_place_type<RectItem>, RectItem{rect, tile});
        const Color label_color = node.text_color.value_or(theme_.text_on(*tile.fill));
        const double available = rect.w - 10.0;
        // A label too large for its tile is set smaller before it is left out.
        const std::optional<Font> font =
            font_that_fits(node.label, label_font_, available, rect.h / 1.8, text_);
        bool captioned = false;
        if (font) {
            const Font small = caption_font(*font, font->size - 2.0);
            captioned = !node.caption.empty() &&
                        rect.h >= font->size * 1.5 + std::max(font->size, small.size) * 1.5 &&
                        text_.measure(node.caption, small).width <= available;
            const Point middle{rect.x + rect.w / 2.0, rect.y + rect.h / 2.0};
            const double up = captioned ? small.size * 0.7 : 0.0;
            add_text(panel_.over, {middle.x, middle.y - up}, node.label, *font, label_color,
                     HAlign::Center, VAlign::Middle);
            if (captioned)
                add_text(panel_.over, {middle.x, middle.y + font->size * 0.7}, node.caption, small,
                         label_color, HAlign::Center, VAlign::Middle);
        }
        say_missing(node, rect, font.has_value(), captioned);
    }

    /// The outline of a group with its label along the top; returns the height
    /// that label takes.
    double draw_frame(const TreemapNode& node, const RectF& rect, Color color) {
        ShapeStyle boundary;
        boundary.stroke = color.with_alpha(0.8);
        boundary.stroke_width = chart_.border_width;
        panel_.over.emplace_back(std::in_place_type<RectItem>, RectItem{rect, boundary});
        // Two thirds of a low group stay with its tiles.
        const std::optional<Font> font =
            font_that_fits(node.label, label_font_, rect.w - 10.0, rect.h / 3.0, text_);
        bool captioned = false;
        double header = 0.0;
        if (font) {
            const Color color_of_text = node.text_color.value_or(theme_.text_color);
            const Font small = caption_font(*font, font->size);
            add_text(panel_.over, {rect.x + 5.0, rect.y + 3.0}, node.label, *font, color_of_text,
                     HAlign::Left, VAlign::Top);
            captioned = !node.caption.empty() &&
                        text_.measure(node.label, *font).width +
                                text_.measure(node.caption, small).width <=
                            rect.w - 24.0;
            if (captioned)
                add_text(panel_.over, {rect.x + rect.w - 5.0, rect.y + 3.0}, node.caption, small,
                         color_of_text, HAlign::Right, VAlign::Top);
            header = (captioned ? std::max(font->size, small.size) : font->size) * 1.55;
        }
        say_missing(node, rect, font.has_value(), captioned);
        return header;
    }

    const TreemapChart& chart_;
    const Theme& theme_;
    const TextMeasurer& text_;
    const std::map<const TreemapNode*, double>& weights_;
    const TreemapColorModel& colors_;
    PanelLayers& panel_;
    Font label_font_;
    std::vector<std::string> unplaced_;
};

void validate_quadrant(const QuadrantChart& chart) {
    // The axes and the quadrants with their texts are a picture of their own.
    const std::string* const texts[] = {
        &chart.quadrants.top_right,    &chart.quadrants.top_left, &chart.quadrants.bottom_left,
        &chart.quadrants.bottom_right, &chart.x_axis.lower,       &chart.x_axis.upper,
        &chart.y_axis.lower,           &chart.y_axis.upper};
    if (chart.points.empty() &&
        std::all_of(std::begin(texts), std::end(texts), [](const auto* text) { return text->empty(); }))
        throw Error(cworks::validation_failed("quadrant chart has no points and no texts"));
    std::set<std::string> ids;
    for (const QuadrantPoint& point : chart.points) {
        if (point.id.empty()) throw Error(cworks::validation_failed(
            "quadrant point IDs must not be empty"));
        if (!ids.insert(point.id).second)
            throw Error(cworks::validation_failed("duplicate quadrant point ID '" + point.id +
                "'"));
        if (point.label.empty()) throw Error(cworks::validation_failed("quadrant point '" + point.id
            + "' has no label"));
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || point.x < 0.0 ||
            point.x > 1.0 || point.y < 0.0 || point.y > 1.0)
            throw Error(cworks::validation_failed("quadrant point '" + point.label +
                "' must have x and y in the inclusive range [0, 1]"));
    }
}

// -- calendar heatmap ---------------------------------------------------

/// Days since the Unix epoch → ISO weekday index (0 = Monday .. 6 =
/// Sunday). 1970-01-01 (day 0) was a Thursday (ISO index 3); anchoring
/// every other day to that fixed point keeps this independent of libc
/// time and locale, per the library's determinism rule.
int iso_weekday(std::int64_t day) {
    std::int64_t m = (day + 3) % 7;
    if (m < 0) m += 7;
    return static_cast<int>(m);
}

/// Row index (0..6, top to bottom) within a week band for the chart's
/// configured week_start.
int calendar_weekday(std::int64_t day, WeekStart week_start) {
    const int iso = iso_weekday(day);
    return week_start == WeekStart::Sunday ? (iso + 1) % 7 : iso;
}

/// Fixed English weekday initials, ISO (Monday-first) order, rotated to
/// the configured week_start — never locale-dependent, per the library's
/// no-locale rule.
const char* weekday_letter(int row, WeekStart week_start) {
    static constexpr const char* kLetters[7] = {"M", "T", "W", "T", "F", "S", "S"};
    const int iso = week_start == WeekStart::Sunday ? (row + 6) % 7 : row;
    return kLetters[iso];
}

/// Fixed English month abbreviations (month is 1..12) — never
/// locale-dependent.
const char* month_abbrev(int month) {
    static constexpr const char* kMonths[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                                 "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    return kMonths[month - 1];
}

/// One value per calendar day, plus the finite range those values span.
/// `values` holds exactly one entry per day in `chart.days` — never a
/// silent sum or overwrite when two days coincide (see validate_calendar).
struct CalendarModel {
    std::map<std::int64_t, double> values;
    double data_min = 0.0;
    double data_max = 0.0;
};

CalendarModel validate_calendar(const CalendarChart& chart) {
    if (chart.days.empty()) throw Error(cworks::validation_failed("calendar chart has no data"));
    CalendarModel model;
    for (const CalendarDay& entry : chart.days) {
        if (!std::isfinite(entry.value)) throw Error(cworks::validation_failed("calendar chart has a non-finite value"));
        check_drawable({&entry.value, 1}, "calendar chart");
        const double seconds = static_cast<double>(entry.day) * 86400.0;
        if (seconds < kMinTimestamp || seconds > kMaxTimestamp)
            throw Error(cworks::validation_failed(
                "calendar chart: day " + std::to_string(entry.day) +
                " (counted from 1970) is outside the years -9999 to 9999"));
        const auto [it, inserted] = model.values.emplace(entry.day, entry.value);
        if (!inserted)
            throw Error(cworks::validation_failed("calendar chart has more than one value for " +
                                                  cworks::format_datetime(entry.day * 86400LL * 1'000'000LL) +
                                                  " (duplicate dates are a validation error, never silently summed or "
                                                  "overwritten)"));
    }
    model.data_min = model.data_max = model.values.begin()->second;
    for (const auto& [day, value] : model.values) {
        model.data_min = std::min(model.data_min, value);
        model.data_max = std::max(model.data_max, value);
    }
    std::tie(model.data_min, model.data_max) =
        widened_when_constant(model.data_min, model.data_max);
    return model;
}

/// One calendar-year row band: the ISO week grid covering Jan 1 – Dec 31
/// of `year`, anchored at `grid_start` (the first day of the week
/// containing Jan 1, which may fall in the previous year).
struct YearBand {
    int year = 0;
    std::int64_t jan1 = 0;
    std::int64_t dec31 = 0;
    std::int64_t grid_start = 0;
    int week_count = 0;
};

/// One band per calendar year actually present in the data, oldest
/// first — std::set already keeps `years` in ascending order.
std::vector<YearBand> build_year_bands(const CalendarModel& model, WeekStart week_start) {
    std::set<int> years;
    for (const auto& [day, value] : model.values) {
        int y = 0, m = 0, d = 0;
        cworks::civil_from_days(day, y, m, d);
        years.insert(y);
    }
    std::vector<YearBand> bands;
    for (int year : years) {
        YearBand band;
        band.year = year;
        band.jan1 = cworks::days_from_civil(year, 1, 1);
        band.dec31 = cworks::days_from_civil(year, 12, 31);
        band.grid_start = band.jan1 - calendar_weekday(band.jan1, week_start);
        band.week_count = static_cast<int>((band.dec31 - band.grid_start) / 7) + 1;
        bands.push_back(band);
    }
    return bands;
}

// -- gauge ---------------------------------------------------------------

void validate_gauge(const GaugeChart& chart) {
    if (chart.gauges.empty()) throw Error(cworks::validation_failed("gauge chart has no gauges"));
    if (!std::isfinite(chart.minimum) || !std::isfinite(chart.maximum) ||
        chart.minimum >= chart.maximum)
        throw Error(cworks::validation_failed("gauge chart's min must be finite and less than max"));
    for (const double end : {chart.minimum, chart.maximum})
        check_drawable({&end, 1}, "gauge chart");
    for (const GaugeItem& item : chart.gauges) {
        if (item.label.empty()) throw Error(cworks::validation_failed("gauge chart has a gauge with no label"));
        if (!std::isfinite(item.value))
            throw Error(cworks::validation_failed("gauge '" + item.label + "' has a non-finite value"));
        check_drawable({&item.value, 1}, "gauge chart");
    }
    for (const GaugeBand& band : chart.bands) {
        if (!std::isfinite(band.from) || !std::isfinite(band.to) || band.from > band.to)
            throw Error(cworks::validation_failed("gauge band must have a finite 'from' not greater than 'to'"));
    }
    for (double tick : chart.ticks)
        if (!std::isfinite(tick)) throw Error(cworks::validation_failed("gauge tick values must be finite"));
}

/// Point at `radius` px from `center`, at `angle_deg` measured clockwise
/// from 12 o'clock — the scene's SectorItem convention (see scene.hpp).
/// Deterministic trigonometry, for the reason given on on_circle there.
Point polar_point(Point center, double radius, double angle_deg) {
    double sine = 0.0;
    double cosine = 0.0;
    ckplots::math::sincos_deg(angle_deg, sine, cosine);
    return {center.x + radius * sine, center.y - radius * cosine};
}

/// Draws one gauge dial into `cell`: a thin background track over
/// [minimum, maximum], any configured bands, tick marks, a needle
/// clamped to the domain, and the value/label readout below. Never a
/// 3D/glossy widget — a flat arc in theme colors, matching the pie chart's
/// SectorItem usage.
void draw_gauge(const GaugeChart& chart, const GaugeItem& item, const RectF& cell,
                const Theme& theme, const TickSet& ticks, PanelLayers& panel) {
    constexpr double kStartAngle = -90.0; // 9 o'clock
    constexpr double kEndAngle = 90.0;    // 3 o'clock, sweeping through 12 o'clock
    const Font label_font = theme.base_font();
    const Font value_font =
        theme.base_font().with_size(theme.base_font().size * 1.35).with_weight(FontWeight::Bold);
    const Font tick_font = theme.tick_font();

    constexpr double kMargin = 10.0;
    constexpr double kSmallestDial = 30.0;
    constexpr double kTickLabelGap = 12.0; // from the dial's rim to the labels
    const double text_block = label_font.size * 1.3 + value_font.size * 1.3 + 8.0;
    double radius = std::min(cell.w / 2.0 - kMargin, cell.h - 2.0 * kMargin - text_block);
    radius = std::min(radius, 90.0); // a calm, flat dial — never oversized
    // The tick labels stand outside the dial and have to fit into the cell too.
    const TextMeasurer& tm = default_text_measurer();
    double labelled = radius;
    for (const Tick& tick : ticks.ticks) {
        const double fraction =
            (tick.value - chart.minimum) / (chart.maximum - chart.minimum);
        double sine = 0.0, cosine = 0.0;
        ckplots::math::sincos_deg(kStartAngle + (kEndAngle - kStartAngle) * fraction, sine, cosine);
        if (std::abs(sine) < 0.1) continue; // above the dial, not beside it
        const double room = cell.w / 2.0 - 2.0 - tm.measure(tick.label, tick_font).width;
        labelled = std::min(labelled, room / std::abs(sine) - kTickLabelGap);
    }
    const bool tick_labels = labelled >= kSmallestDial;
    if (tick_labels) radius = labelled;
    if (radius < kSmallestDial) throw Error(cworks::validation_failed("figure is too small for the gauge chart"));

    const Point center{cell.x + cell.w / 2.0, cell.y + kMargin + radius};
    const double band_thickness = std::clamp(radius * 0.22, 8.0, 20.0);
    const double radius_inner = radius - band_thickness;

    const auto angle_for = [&](double value) {
        const double clamped = std::clamp(value, chart.minimum, chart.maximum);
        const double fraction = (clamped - chart.minimum) / (chart.maximum - chart.minimum);
        return kStartAngle + (kEndAngle - kStartAngle) * fraction;
    };

    // Background track: the full [minimum, maximum] sweep in a muted tone,
    // so the scale reads even where no band covers a value.
    SectorItem track;
    track.center = center;
    track.radius_inner = radius_inner;
    track.radius_outer = radius;
    track.start_angle = kStartAngle;
    track.end_angle = kEndAngle;
    track.style.fill = theme.axis_color.with_alpha(0.12);
    panel.marks.emplace_back(std::in_place_type<SectorItem>, track);

    for (const GaugeBand& band : chart.bands) {
        const double from = std::clamp(band.from, chart.minimum, chart.maximum);
        const double to = std::clamp(band.to, chart.minimum, chart.maximum);
        if (!(to > from)) continue; // clamped away: the band lies outside the scale
        SectorItem sector;
        sector.center = center;
        sector.radius_inner = radius_inner;
        sector.radius_outer = radius;
        sector.start_angle = angle_for(from);
        sector.end_angle = angle_for(to);
        sector.style.fill = band.color;
        panel.marks.emplace_back(std::in_place_type<SectorItem>, sector);
        if (!band.label.empty()) {
            const Point pos = polar_point(center, (radius_inner + radius) / 2.0,
                                          (sector.start_angle + sector.end_angle) / 2.0);
            TextItem label{pos, band.label, tick_font, theme.text_on(band.color), HAlign::Center,
                           VAlign::Middle, 0.0};
            // A label larger than its piece of the ring stands on a plate of
            // the ring's colour, so that all of it can be read.
            const RectF box = text_bounds(label, tm, 1.0);
            bool fits = true;
            for (const Point corner : {Point{box.x, box.y}, Point{box.x + box.w, box.y},
                                       Point{box.x, box.y + box.h},
                                       Point{box.x + box.w, box.y + box.h}}) {
                const double from_center =
                    ckplots::math::hypot(corner.x - center.x, corner.y - center.y);
                fits = fits && from_center >= radius_inner && from_center <= radius;
            }
            if (!fits) {
                ShapeStyle plate;
                plate.fill = band.color;
                panel.over.push_back(text_halo(label, tm, 2.0, plate));
            }
            panel.over.emplace_back(std::in_place_type<TextItem>, std::move(label));
        }
    }

    for (const Tick& tick : ticks.ticks) {
        const double angle = angle_for(tick.value);
        ShapeStyle tick_style;
        tick_style.stroke = theme.axis_color;
        tick_style.stroke_width = 1.0;
        panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{polar_point(center, radius + 2.0, angle),
                                      polar_point(center, radius + 8.0, angle), tick_style});
        const HAlign align =
            angle < -15.0 ? HAlign::Right : (angle > 15.0 ? HAlign::Left : HAlign::Center);
        if (tick_labels)
            add_text(panel.over, polar_point(center, radius + kTickLabelGap, angle), tick.label,
                     tick_font, theme.muted_text_color, align, VAlign::Middle);
    }

    // Needle: a thin radial line clamped to [minimum, maximum], plus a
    // hub — a flat indicator, never a 3D dashboard needle.
    const double needle_angle = angle_for(item.value);
    ShapeStyle needle_style;
    needle_style.stroke = theme.text_color;
    needle_style.stroke_width = 2.0;
    needle_style.cap = LineCap::Round;
    needle_style.join = LineJoin::Round;
    panel.marks.emplace_back(std::in_place_type<LineItem>, LineItem{center, polar_point(center, radius_inner - 4.0, needle_angle), needle_style});
    ShapeStyle hub_style;
    hub_style.fill = theme.text_color;
    panel.marks.emplace_back(std::in_place_type<CircleItem>, CircleItem{center, 3.5, hub_style});

    // The value readout always shows the true, unclamped number — only
    // the needle and arc position clamp to the domain.
    const std::string value_text =
        (chart.value_format.empty() ? format_value(item.value)
                                    : format_with(chart.value_format, item.value)) +
        chart.unit;
    const double text_room = cell.w - kMargin;
    add_text(panel.over, {center.x, center.y + 10.0},
             shorten_text(value_text, value_font, text_room, tm), value_font, theme.text_color,
             HAlign::Center, VAlign::Top);
    add_text(panel.over, {center.x, center.y + 10.0 + value_font.size * 1.3},
             shorten_text(item.label, label_font, text_room, tm), label_font,
             theme.muted_text_color, HAlign::Center, VAlign::Top);
}

} // namespace

Scene build_scene(const Figure& fig, const SankeyChart& chart) {
    SankeyModel model = validate_sankey(chart);

    // A value order pins each column largest-on-top (or smallest-on-top) so a
    // node that changes rank between stages crosses on purpose — the alluvial
    // convention. Sorting up front means the centred packing below already
    // reflects the order, and the crossing-minimisation relaxation is skipped
    // so it cannot undo it. Ties keep node (insertion) order for determinism.
    if (chart.order != SankeyOrder::Auto) {
        const bool descending = chart.order == SankeyOrder::Descending;
        for (std::vector<int>& column : model.columns)
            std::stable_sort(column.begin(), column.end(), [&](int a, int b) {
                const double fa = model.flow[static_cast<std::size_t>(a)];
                const double fb = model.flow[static_cast<std::size_t>(b)];
                return descending ? fa > fb : fa < fb;
            });
    }

    Scene scene = base_scene(fig, chart.title);
    PanelLayers panel;
    const Theme& theme = fig.current_theme();
    const Font font = theme.base_font();

    const double padding = std::max(16.0, theme.padding);
    const ChartTitle title = fit_chart_title(fig, chart.title);
    const double top = padding + title.height;
    const double available_height = fig.height() - top - padding;
    const double node_width = 14.0;
    const double node_gap = 12.0;
    const double left = padding;
    const double right = fig.width() - padding - node_width;
    if (available_height <= 40.0 || right - left <= 80.0)
        throw Error(cworks::validation_failed("figure is too small for the sankey chart"));

    // A crowded column shrinks the gap instead of failing, and the gaps never
    // take more than two thirds of the height: the flows are what the chart is
    // about, and with no height left for them they would vanish. The gap feeds
    // the scale, packing, and slots below.
    std::size_t widest_column = 1;
    for (const std::vector<int>& column : model.columns)
        widest_column = std::max(widest_column, column.size());
    const double gap =
        widest_column > 1
            ? std::min(node_gap,
                       available_height * 2.0 / 3.0 / static_cast<double>(widest_column - 1))
            : node_gap;

    double scale = std::numeric_limits<double>::infinity();
    for (const std::vector<int>& column : model.columns) {
        if (column.empty()) continue;
        const double total = std::accumulate(
            column.begin(), column.end(), 0.0,
            [&](double sum, int node) { return sum + model.flow[static_cast<std::size_t>(node)]; });
        const double gaps = gap * static_cast<double>(column.size() - 1);
        scale = std::min(scale, (available_height - gaps) / total);
    }

    const std::size_t node_count = chart.nodes.size();
    std::vector<double> x(node_count), y(node_count), height(node_count);
    const double column_step = (right - left) / static_cast<double>(model.columns.size() - 1);
    for (std::size_t rank = 0; rank < model.columns.size(); ++rank) {
        const std::vector<int>& column = model.columns[rank];
        if (column.empty()) continue;
        double column_height = gap * static_cast<double>(column.size() - 1);
        for (const int node : column)
            column_height += model.flow[static_cast<std::size_t>(node)] * scale;
        double cursor = top + (available_height - column_height) / 2.0;
        for (const int node : column) {
            const std::size_t index = static_cast<std::size_t>(node);
            x[index] = left + static_cast<double>(rank) * column_step;
            y[index] = cursor;
            height[index] = model.flow[index] * scale;
            cursor += height[index] + gap;
        }
    }

    std::vector<std::vector<std::size_t>> incoming(node_count), outgoing(node_count);
    for (std::size_t i = 0; i < model.links.size(); ++i) {
        const SankeyModel::Link& link = model.links[i];
        outgoing[static_cast<std::size_t>(link.source)].push_back(i);
        incoming[static_cast<std::size_t>(link.target)].push_back(i);
    }

    // Ribbons attach to a node in slots stacked from its top, ordered by the
    // partner node's position so ribbons sharing a node never cross each other.
    const auto ordered_links = [&](const std::vector<std::size_t>& links, bool by_target) {
        std::vector<std::size_t> order = links;
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            const int partner_a = by_target ? model.links[a].target : model.links[a].source;
            const int partner_b = by_target ? model.links[b].target : model.links[b].source;
            return y[static_cast<std::size_t>(partner_a)] < y[static_cast<std::size_t>(partner_b)];
        });
        return order;
    };
    // Where the slot of `link` starts among `links`, the ribbons at one node:
    // below all that come before it in ordered_links(). Added up without
    // sorting them, since this is asked for every ribbon in every pass and a
    // node can have thousands.
    const auto slot_offset = [&](const std::vector<std::size_t>& links, bool by_target,
                                 std::size_t link) {
        const auto partner_y = [&](std::size_t index) {
            return y[static_cast<std::size_t>(by_target ? model.links[index].target
                                                        : model.links[index].source)];
        };
        const double own_y = partner_y(link);
        double offset = 0.0;
        bool earlier = true;
        for (const std::size_t candidate : links) {
            if (candidate == link) {
                earlier = false;
                continue;
            }
            const double other_y = partner_y(candidate);
            if (other_y < own_y || (earlier && other_y == own_y))
                offset += model.links[candidate].value * scale;
        }
        return offset;
    };

    // Relaxation in the d3-sankey/Mermaid layout model: every node is pulled
    // toward the value-weighted mean of the positions that would let each of
    // its ribbons run straight (partner slot minus own slot offset), with
    // column-spanning ribbons weighted by their span. After each column the
    // nodes are reordered by position and re-packed to restore the gap — that
    // reordering is what untangles ribbon crossings between columns.
    const auto relax_node = [&](int node, bool by_incoming, double alpha) {
        const std::size_t index = static_cast<std::size_t>(node);
        const std::vector<std::size_t>& attached = by_incoming ? incoming[index] : outgoing[index];
        if (attached.empty()) return;
        double sum = 0.0;
        double weight = 0.0;
        for (const std::size_t link : attached) {
            const std::size_t partner = static_cast<std::size_t>(
                by_incoming ? model.links[link].source : model.links[link].target);
            const std::vector<std::size_t>& partner_links =
                by_incoming ? outgoing[partner] : incoming[partner];
            const double partner_slot =
                y[partner] + slot_offset(partner_links, by_incoming, link);
            const double span = static_cast<double>(
                model.rank[static_cast<std::size_t>(model.links[link].target)] -
                model.rank[static_cast<std::size_t>(model.links[link].source)]);
            const double link_weight = model.links[link].value * span;
            sum += (partner_slot - slot_offset(attached, !by_incoming, link)) * link_weight;
            weight += link_weight;
        }
        y[index] += (sum / weight - y[index]) * alpha;
    };
    const auto settle_column = [&](std::vector<int>& column) {
        std::stable_sort(column.begin(), column.end(), [&](int a, int b) {
            return y[static_cast<std::size_t>(a)] < y[static_cast<std::size_t>(b)];
        });
        double floor_y = top;
        for (const int node : column) {
            const std::size_t index = static_cast<std::size_t>(node);
            y[index] = std::max(y[index], floor_y);
            floor_y = y[index] + height[index] + gap;
        }
        double ceiling = top + available_height;
        for (auto it = column.rbegin(); it != column.rend(); ++it) {
            const std::size_t index = static_cast<std::size_t>(*it);
            y[index] = std::min(y[index], ceiling - height[index]);
            ceiling = y[index] - gap;
        }
    };
    // Crossing-minimisation relaxation reorders columns by position, so it runs
    // only in Auto mode; a value order is authoritative and must not be undone.
    // The centred packing above already gives sorted columns their final slots.
    if (chart.order == SankeyOrder::Auto) {
        double alpha = 1.0;
        for (int iteration = 0; iteration < 6; ++iteration) {
            for (std::size_t rank = model.columns.size() - 1; rank-- > 0;) {
                for (const int node : model.columns[rank]) relax_node(node, false, alpha);
                settle_column(model.columns[rank]);
            }
            for (std::size_t rank = 1; rank < model.columns.size(); ++rank) {
                for (const int node : model.columns[rank]) relax_node(node, true, alpha);
                settle_column(model.columns[rank]);
            }
            alpha *= 0.99;
        }
    }

    std::vector<double> source_y(model.links.size()), target_y(model.links.size());
    for (std::size_t node = 0; node < node_count; ++node) {
        double cursor = y[node];
        for (const std::size_t link : ordered_links(outgoing[node], true)) {
            source_y[link] = cursor;
            cursor += model.links[link].value * scale;
        }
        cursor = y[node];
        for (const std::size_t link : ordered_links(incoming[node], false)) {
            target_y[link] = cursor;
            cursor += model.links[link].value * scale;
        }
    }

    // All ribbon modes share one translucency so overlapping flows blend; the
    // node columns stay opaque. `default` paints a single neutral tone so the
    // columns carry the color, `source`/`target` take one endpoint's node
    // color, and `gradient` walks the source color into the target color along
    // the ribbon by filling one quad per Bézier segment.
    constexpr double kRibbonAlpha = 0.38;
    for (std::size_t i = 0; i < model.links.size(); ++i) {
        const SankeyModel::Link& link = model.links[i];
        const std::size_t source_index = static_cast<std::size_t>(link.source);
        const std::size_t target_index = static_cast<std::size_t>(link.target);
        const Color source_color =
            chart.nodes[source_index].color.value_or(chart_color(theme, source_index));
        const Color target_color =
            chart.nodes[target_index].color.value_or(chart_color(theme, target_index));
        const Point source_top{x[source_index] + node_width, source_y[i]};
        const Point target_top{x[target_index], target_y[i]};
        const double ribbon_height = link.value * scale;
        // Identity follows each input flow, independently of aggregation,
        // ordering and color tessellation. Slices use the same curve samples
        // as the painted ribbon and partition parallel flows by their weight.
        double offset = 0.0;
        for (const auto& contributor : link.contributors) {
            const double slice_height = contributor.value * scale;
            if (contributor.hit_id != 0) {
                auto polygon = ribbon_polygon({source_top.x, source_top.y + offset},
                                              {target_top.x, target_top.y + offset}, slice_height);
                double bounds_left = polygon.front().x, bounds_right = bounds_left;
                double bounds_top = polygon.front().y, bounds_bottom = bounds_top;
                for (const Point p : polygon) {
                    bounds_left = std::min(bounds_left, p.x);
                    bounds_right = std::max(bounds_right, p.x);
                    bounds_top = std::min(bounds_top, p.y);
                    bounds_bottom = std::max(bounds_bottom, p.y);
                }
                panel.hit_regions.push_back({{bounds_left, bounds_top,
                                              bounds_right - bounds_left,
                                              bounds_bottom - bounds_top},
                                             contributor.hit_id, std::move(polygon)});
            }
            offset += slice_height;
        }
        const std::vector<Point> outline = ribbon_polygon(source_top, target_top, ribbon_height);
        if (chart.link_color == SankeyLinkColor::Gradient) {
            // One shape with one gradient: strips of many colours would show
            // where they meet, because the ribbons are translucent.
            ShapeStyle style;
            style.fill = cplot::lerp(source_color, target_color, 0.5).with_alpha(kRibbonAlpha);
            panel.marks.emplace_back(std::in_place_type<PolygonItem>, PolygonItem{outline, style,
                LinearGradient{{source_top.x, 0.0}, {target_top.x, 0.0},
                               source_color.with_alpha(kRibbonAlpha), target_color.with_alpha(kRibbonAlpha)}});
        } else {
            ShapeStyle style;
            switch (chart.link_color) {
            case SankeyLinkColor::Source: style.fill = source_color.with_alpha(kRibbonAlpha); break;
            case SankeyLinkColor::Target: style.fill = target_color.with_alpha(kRibbonAlpha); break;
            case SankeyLinkColor::Default:
            case SankeyLinkColor::Gradient:
                style.fill =
                    chart.ribbon_color.value_or(theme.muted_text_color).with_alpha(kRibbonAlpha);
                break;
            }
            panel.marks.emplace_back(std::in_place_type<PolygonItem>, PolygonItem{outline, style});
        }
    }
    for (std::size_t node = 0; node < node_count; ++node) {
        ShapeStyle style;
        style.fill = chart.nodes[node].color.value_or(chart_color(theme, node));
        panel.marks.emplace_back(std::in_place_type<RectItem>, RectItem{{x[node], y[node], node_width, height[node]}, style});
    }

    // Labels: measured boxes, decluttered vertically, then drawn over a
    // translucent backdrop so ribbons behind a label dim instead of clashing
    // with it. One that had to leave its node is joined to it by a line.
    const TextMeasurer& measurer = default_text_measurer();
    struct NodeLabel {
        RectF box;
        bool sink = false;   ///< stands left of its node
        bool joined = false; ///< by a line, because it stands closer to another node
        std::size_t node = 0;
        std::string text;
    };
    constexpr double kLabelPad = 2.0;
    constexpr double kNodeGap = 6.0;
    std::vector<NodeLabel> labels;
    for (std::size_t node = 0; node < node_count; ++node) {
        const bool sink = static_cast<std::size_t>(model.rank[node]) + 1 == model.columns.size();
        const double label_x = sink ? x[node] - kNodeGap : x[node] + node_width + kNodeGap;
        // From the node to the edge of the canvas it points at.
        const double room = sink ? label_x - 4.0 : fig.width() - label_x - 4.0;
        NodeLabel label;
        label.text = shorten_text(chart.nodes[node].label, font, room, measurer);
        if (label.text.empty()) continue;
        const TextMetrics metrics = measurer.measure(label.text, font);
        label.box = {sink ? label_x - metrics.width : label_x,
                     y[node] + (height[node] - metrics.height) / 2.0, metrics.width,
                     metrics.height};
        label.sink = sink;
        label.node = node;
        labels.push_back(std::move(label));
    }
    const double highest = padding + title.height;
    const double lowest = std::max(highest, fig.height() - 2.0);
    const auto overlap_x = [](const RectF& a, const RectF& b) {
        return std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x);
    };
    const auto overlap_y = [&](const RectF& a, const RectF& b) {
        return std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y) + kLabelPad;
    };
    for (int iteration = 0; iteration < 60; ++iteration) {
        bool moved = false;
        for (std::size_t i = 0; i < labels.size(); ++i)
            for (std::size_t j = i + 1; j < labels.size(); ++j) {
                RectF& a = labels[i].box;
                RectF& b = labels[j].box;
                const double over = overlap_y(a, b);
                if (overlap_x(a, b) <= 0.0 || over <= 0.0) continue;
                const bool a_above = a.y + a.h / 2.0 <= b.y + b.h / 2.0;
                RectF& upper = a_above ? a : b;
                RectF& lower = a_above ? b : a;
                // Half of the way each, and all of it for one at the edge.
                const double up = std::clamp(over / 2.0 + 0.25, 0.0, std::max(0.0, upper.y - highest));
                const double down =
                    std::clamp(over + 0.5 - up, 0.0, std::max(0.0, lowest - lower.h - lower.y));
                upper.y -= up;
                lower.y += down;
                moved = moved || up + down > 1e-6;
            }
        if (!moved) break;
    }
    const auto apart = [](const RectF& a, const RectF& b) {
        return ckplots::math::hypot(std::max({0.0, a.x - (b.x + b.w), b.x - (a.x + a.w)}),
                                    std::max({0.0, a.y - (b.y + b.h), b.y - (a.y + a.h)}));
    };
    const auto node_box = [&](std::size_t node) {
        return RectF{x[node], y[node], node_width, height[node]};
    };
    const auto free_of_others = [&](const RectF& box, const NodeLabel& label) {
        return std::none_of(labels.begin(), labels.end(), [&](const NodeLabel& other) {
            return &other != &label && overlap_x(box, other.box) > 0.0 &&
                   overlap_y(box, other.box) > 1e-6;
        });
    };
    for (NodeLabel& label : labels) {
        const double own = apart(label.box, node_box(label.node));
        for (std::size_t other = 0; other < node_count && !label.joined; ++other)
            label.joined = other != label.node && apart(label.box, node_box(other)) < own + 3.0;
        if (!label.joined) continue;
        // Farther from the node, where there is room, to give the line some
        // way to go.
        for (const double reach : {12.0, 8.0, 4.0}) {
            RectF farther = label.box;
            farther.x += label.sink ? -reach : reach;
            if (farther.x < 4.0 || farther.x + farther.w > fig.width() - 4.0 ||
                !free_of_others(farther, label))
                continue;
            label.box = farther;
            break;
        }
    }
    // Where they still touch there are too many: the smallest nodes give way.
    std::vector<std::string> unplaced;
    std::vector<std::size_t> by_size(labels.size());
    for (std::size_t i = 0; i < by_size.size(); ++i) by_size[i] = i;
    std::stable_sort(by_size.begin(), by_size.end(), [&](std::size_t a, std::size_t b) {
        return height[labels[a].node] > height[labels[b].node];
    });
    std::vector<bool> shown(labels.size(), false);
    for (const std::size_t i : by_size) {
        shown[i] = std::none_of(by_size.begin(), by_size.end(), [&](std::size_t k) {
            return shown[k] && overlap_x(labels[i].box, labels[k].box) > 0.0 &&
                   overlap_y(labels[i].box, labels[k].box) > kLabelPad + 1e-6;
        });
        if (!shown[i]) unplaced.push_back(labels[i].text);
    }
    ShapeStyle halo;
    halo.fill = theme.background.with_alpha(0.7);
    ShapeStyle connector;
    connector.stroke = theme.text_color.with_alpha(0.65);
    connector.stroke_width = 0.8;
    connector.cap = LineCap::Round;
    for (std::size_t i = 0; i < labels.size(); ++i) {
        if (!shown[i]) continue;
        const NodeLabel& label = labels[i];
        const double middle_y = label.box.y + label.box.h / 2.0;
        TextItem item{{label.sink ? label.box.x + label.box.w : label.box.x, middle_y},
                      label.text,
                      font,
                      theme.text_color,
                      label.sink ? HAlign::Right : HAlign::Left,
                      VAlign::Middle,
                      0.0};
        if (label.joined) {
            const Point from{label.sink ? x[label.node] - 1.0 : x[label.node] + node_width + 1.0,
                             y[label.node] + height[label.node] / 2.0};
            panel.over.emplace_back(
                std::in_place_type<LineItem>,
                LineItem{from, {item.pos.x - (label.sink ? -2.0 : 2.0), middle_y}, connector});
        }
        panel.over.push_back(text_halo(item, measurer, kLabelPad, halo));
        panel.over.emplace_back(std::in_place_type<TextItem>, std::move(item));
    }
    report_unplaced(scene, std::move(unplaced));
    add_chart_title(panel.over, title, fig, padding);
    scene.root.add(std::move(panel).build());
    return scene;
}

Scene build_scene(const Figure& fig, const TreemapChart& chart) {
    if (chart.roots.empty()) throw Error(cworks::validation_failed("treemap chart has no roots"));
    std::set<std::string> ids;
    std::map<const TreemapNode*, double> weights;
    for (const TreemapNode& root : chart.roots) (void)validate_treemap_node(root, ids, weights);
    const TreemapColorModel color_model = resolve_treemap_colors(chart, weights);
    const bool show_colorbar = chart.colorbar && color_model.active;
    const auto check_length = [](const std::optional<double>& length, double least,
                                 const char* what) {
        if (length && !(*length >= least && *length <= kReachPx))
            throw Error(cworks::validation_failed(std::string("treemap chart: ") + what +
                                                  " is out of range"));
    };
    check_length(chart.gap, 0.0, "the gap between tiles");
    check_length(chart.margin, 0.0, "the margin");
    check_length(chart.border_width, 0.0, "the border width");
    check_length(chart.label_size, 1.0, "the size of the labels");
    check_length(chart.caption_size, 1.0, "the size of the captions");

    Scene scene = base_scene(fig, chart.title);
    PanelLayers panel;
    const Theme& theme = fig.current_theme();
    const TextMeasurer& text = default_text_measurer();
    const double padding = chart.margin.value_or(std::max(12.0, theme.padding));
    const ChartTitle title = fit_chart_title(fig, chart.title);
    RectF content{padding, padding + title.height, fig.width() - 2.0 * padding,
                  fig.height() - 2.0 * padding - title.height};
    if (show_colorbar)
        content.w -= colorbar_width(chart.color_scale, color_model.data_min, color_model.data_max,
                                    theme, text);
    if (content.w <= 40.0 || content.h <= 40.0)
        throw Error(cworks::validation_failed("figure is too small for the treemap chart"));
    TreemapPainter painter(chart, theme, text, weights, color_model, panel);
    for (const auto& [root, rect] : layout_children(chart.roots, content, weights)) {
        const auto color = static_cast<std::size_t>(root - chart.roots.data());
        painter.draw(*root, rect, color, chart.roots.size() == 1 && !root->children.empty());
    }
    report_unplaced(scene, painter.take_unplaced());
    if (show_colorbar)
        append_colorbar_scale(panel.over, chart.color_scale, color_model.data_min,
                              color_model.data_max, content, theme);
    add_chart_title(panel.over, title, fig, padding);
    scene.root.add(std::move(panel).build());
    return scene;
}

Scene build_scene(const Figure& fig, const QuadrantChart& chart) {
    validate_quadrant(chart);
    Scene scene = base_scene(fig, chart.title);
    PanelLayers panel;
    const Theme& theme = fig.current_theme();
    const Font font = theme.base_font();
    const Font quadrant_font = theme.base_font();
    const double padding = std::max(16.0, theme.padding);
    const ChartTitle title = fit_chart_title(fig, chart.title);
    const double left = padding + 58.0;
    const double top = padding + title.height;
    const double right = padding + 16.0;
    const TextMeasurer& measurer = default_text_measurer();
    // Each end label has half of its side. The labels below the plot take a
    // second line when they need one, and the plot gives way to it.
    const auto side = [&](double below) {
        return std::min(fig.width() - left - right,
                        fig.height() - top - padding - font.size * 2.2 - below);
    };
    const auto end_label = [&](const std::string& text, double length) {
        return fit_text(text, font, std::max(10.0, length / 2.0 - 4.0), kAxisLabelLines, measurer);
    };
    double second_line = 0.0;
    for (const std::string* text : {&chart.x_axis.lower, &chart.x_axis.upper}) {
        const TextBlock block = end_label(*text, side(0.0));
        if (!block.empty()) second_line = std::max(second_line, block.height - block.line_height);
    }
    const double size = side(second_line);
    if (size <= 100.0) throw Error(cworks::validation_failed(
        "figure is too small for the quadrant chart"));
    const double x0 = left;
    const double y0 = top;
    const double x1 = x0 + size;
    const double y1 = y0 + size;
    const double middle_x = (x0 + x1) / 2.0;
    const double middle_y = (y0 + y1) / 2.0;
    const RectF cells[4] = {{middle_x, y0, size / 2.0, size / 2.0},
                            {x0, y0, size / 2.0, size / 2.0},
                            {x0, middle_y, size / 2.0, size / 2.0},
                            {middle_x, middle_y, size / 2.0, size / 2.0}};
    const std::string labels[4] = {chart.quadrants.top_right, chart.quadrants.top_left,
                                   chart.quadrants.bottom_left,
                                   chart.quadrants.bottom_right};
    std::vector<LabelPlacement> headings;
    for (std::size_t quadrant = 0; quadrant < 4; ++quadrant) {
        ShapeStyle fill;
        fill.fill = chart_color(theme, quadrant).with_alpha(0.10);
        panel.under.emplace_back(std::in_place_type<RectItem>, RectItem{cells[quadrant], fill});
        if (!labels[quadrant].empty()) {
            const RectF cell = cells[quadrant];
            TextItem heading{{cell.x + cell.w / 2.0, cell.y + 6.0},
                             shorten_text(labels[quadrant], quadrant_font, cell.w - 12.0, measurer),
                             quadrant_font, theme.muted_text_color,
                             HAlign::Center, VAlign::Top};
            const RectF box = text_bounds(heading, measurer, 2.0);
            LabelPlacement placement{heading, cell, {}};
            // Nothing else stands in the quadrants of a chart without points.
            if (chart.points.empty())
                placement.positions.push_back(
                    {cell.x + cell.w / 2.0, cell.y + (cell.h - box.h) / 2.0});
            // Headings stay in their own quadrant, at the usual top centre or
            // else where no point is: along the top, along the bottom, then
            // in the rows between.
            const double left_most = cell.x + box.w / 2.0 + 6.0;
            const double right_most = cell.x + cell.w - box.w / 2.0 - 6.0;
            const double lowest = cell.y + cell.h - box.h - 6.0;
            std::vector<double> rows{cell.y + 6.0, lowest};
            for (double y = cell.y + 6.0 + box.h; y < lowest; y += box.h) rows.push_back(y);
            for (const double y : rows)
                for (const double along : {0.5, 0.0, 1.0, 0.25, 0.75})
                    placement.positions.push_back({left_most + (right_most - left_most) * along, y});
            headings.push_back(std::move(placement));
        }
    }
    ShapeStyle frame;
    frame.stroke = theme.axis_color;
    frame.stroke_width = std::max(1.0, theme.axis_stroke_width);
    panel.over.emplace_back(std::in_place_type<RectItem>, RectItem{{x0, y0, size, size}, frame});
    ShapeStyle midline = frame;
    midline.stroke_width = 1.0;
    panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{middle_x, y0}, {middle_x, y1}, midline});
    panel.over.emplace_back(std::in_place_type<LineItem>, LineItem{{x0, middle_y}, {x1, middle_y}, midline});

    add_text_block(panel.over, end_label(chart.x_axis.lower, size), {x0, y1 + 8.0},
                   theme.text_color, HAlign::Left, VAlign::Top);
    add_text_block(panel.over, end_label(chart.x_axis.upper, size), {x1, y1 + 8.0},
                   theme.text_color, HAlign::Right, VAlign::Top);
    const auto beside = [&](const std::string& text, double y) {
        const TextBlock block = end_label(text, size);
        // The line next to the plot stays where a single one stands.
        const double x = x0 - 16.0 - (block.height - block.line_height) / 2.0;
        add_text_block(panel.over, block, {x, y}, theme.text_color, HAlign::Center,
                       VAlign::Middle, -90.0);
    };
    beside(chart.y_axis.lower, y0 + size * 0.75);
    beside(chart.y_axis.upper, y0 + size * 0.25);

    LabelSurroundings around;
    around.plot = {x0, y0, size, size};
    around.lines = {{{middle_x, y0}, {middle_x, y1}, 0.5, true},
                    {{x0, middle_y}, {x1, middle_y}, 0.5, true}};
    std::vector<LabelObstacle> obstacles;
    std::vector<PointLabelRequest> names;
    for (std::size_t i = 0; i < chart.points.size(); ++i) {
        const QuadrantPoint& point = chart.points[i];
        const Point position{x0 + point.x * size, y1 - point.y * size};
        ShapeStyle dot;
        dot.fill = point.color.value_or(chart_color(theme, i));
        if (point.stroke_color || point.stroke_width) {
            dot.stroke = point.stroke_color.value_or(theme.axis_color);
            dot.stroke_width = point.stroke_width.value_or(1.0);
        }
        const double radius = point.radius.value_or(5.0);
        panel.marks.emplace_back(std::in_place_type<CircleItem>, CircleItem{position, radius, dot});
        const double outer = radius + (dot.stroke ? dot.stroke_width / 2.0 : 0.0);
        const RectF bounds{position.x - outer, position.y - outer, outer * 2.0, outer * 2.0};
        obstacles.push_back({bounds, 1.0, true});
        around.marks.push_back({bounds, true});
        PointLabelRequest name;
        name.text = shorten_text(point.label, font, size - 8.0, measurer);
        name.anchor = position;
        name.clearance = outer;
        name.required = true;
        name.on_mark = OnMark::Last;
        name.on_mark_color = theme.text_on(composite(*dot.fill, theme.background));
        if (!name.text.empty()) names.push_back(std::move(name));
    }
    const auto place_names = [&] {
        return place_point_labels(names, around, font, theme.text_color, {},
                                  theme.muted_text_color.with_alpha(0.8), measurer);
    };
    // Headings first, clear of the points, and the names around them. Where a
    // name finds no room or stands far from its point, the names go first and
    // the headings take what is left, if that is better for the names.
    const std::vector<LabelPlacement> unplaced_headings = headings;
    place_labels(headings, obstacles, measurer);
    for (const LabelPlacement& heading : headings)
        around.texts.push_back(text_bounds(heading.text, measurer, 2.0));
    PlacedPointLabels placed = place_names();
    const bool far_away = std::any_of(
        placed.leaders.begin(), placed.leaders.end(), [](const LineItem& leader) {
            return ckplots::math::hypot(leader.b.x - leader.a.x, leader.b.y - leader.a.y) > 30.0;
        });
    if ((!placed.unplaced.empty() || far_away) && !headings.empty()) {
        around.texts.clear();
        PlacedPointLabels names_first = place_names();
        std::vector<RectF> taken;
        for (const std::vector<TextItem>* labels_of : {&names_first.labels, &names_first.on_marks})
            for (const TextItem& label : *labels_of)
                taken.push_back(text_bounds(label, measurer, 2.0));
        for (const LineItem& leader : names_first.leaders) {
            constexpr int kPieces = 40; // boxes along the line
            for (int i = 0; i <= kPieces; ++i) {
                const double t = static_cast<double>(i) / kPieces;
                taken.push_back({leader.a.x + (leader.b.x - leader.a.x) * t - 2.0,
                                 leader.a.y + (leader.b.y - leader.a.y) * t - 2.0, 4.0, 4.0});
            }
        }
        for (const RectF& box : taken) obstacles.push_back({box, 1.0, false});
        std::vector<LabelPlacement> rest = unplaced_headings;
        place_labels(rest, obstacles, measurer);
        const bool all_clear = std::none_of(rest.begin(), rest.end(), [&](const auto& heading) {
            const RectF box = text_bounds(heading.text, measurer, 2.0);
            return std::any_of(taken.begin(), taken.end(), [&](const RectF& other) {
                return std::min(box.x + box.w, other.x + other.w) > std::max(box.x, other.x) &&
                       std::min(box.y + box.h, other.y + other.h) > std::max(box.y, other.y);
            });
        });
        constexpr double kHeadings = 20.0; // the price of headings at less usual places
        if (all_clear && names_first.cost + kHeadings < placed.cost) {
            headings = std::move(rest);
            placed = std::move(names_first);
        }
    }
    for (LabelPlacement& heading : headings)
        panel.over.emplace_back(std::in_place_type<TextItem>, std::move(heading.text));
    for (LineItem& leader : placed.leaders)
        panel.over.emplace_back(std::in_place_type<LineItem>, std::move(leader));
    for (std::vector<TextItem>* labels_of : {&placed.labels, &placed.on_marks})
        for (TextItem& label : *labels_of)
            panel.over.emplace_back(std::in_place_type<TextItem>, std::move(label));
    report_unplaced(scene, std::move(placed.unplaced));
    add_chart_title(panel.over, title, fig, padding);
    scene.root.add(std::move(panel).build());
    return scene;
}

Scene build_scene(const Figure& fig, const CalendarChart& chart) {
    const CalendarModel model = validate_calendar(chart);
    const std::vector<YearBand> bands = build_year_bands(model, chart.week_start);

    Scene scene = base_scene(fig, chart.title);
    PanelLayers panel;
    const Theme& theme = fig.current_theme();
    const TextMeasurer& text = default_text_measurer();
    const Font small_font = theme.tick_font();
    const double padding = std::max(16.0, theme.padding);
    const ChartTitle title = fit_chart_title(fig, chart.title);
    const double top = padding + title.height;

    double year_label_w = 0.0;
    for (const YearBand& band : bands)
        year_label_w =
            std::max(year_label_w, text.measure(std::to_string(band.year), small_font).width);
    const double weekday_label_w = small_font.size * 1.6;
    const double left_grid = padding + year_label_w + 6.0 + weekday_label_w;

    std::size_t weeks_max = 1;
    for (const YearBand& band : bands)
        weeks_max = std::max(weeks_max, static_cast<std::size_t>(band.week_count));

    const double right_reserve =
        chart.colorbar ? colorbar_width(chart.color_scale, model.data_min, model.data_max, theme, text)
                       : 0.0;
    const double available_width = fig.width() - left_grid - padding - right_reserve;

    const double month_label_h = small_font.size * 1.4;
    constexpr double kBandGap = 10.0;
    const double band_count = static_cast<double>(bands.size());
    const double available_height =
        fig.height() - top - padding - band_count * month_label_h - (band_count - 1.0) * kBandGap;

    const double cell_w = available_width / static_cast<double>(weeks_max);
    const double cell_h = available_height / (band_count * 7.0);
    double cell_size = std::min({cell_w, cell_h, 22.0});
    if (cell_size < 6.0) throw Error(cworks::validation_failed("figure is too small for the calendar chart"));

    // Center the bands vertically when the figure offers more height than
    // the width-bound cell_size actually needs (a wide-and-short year
    // strip in a tall figure should not hug the top with dead space below).
    const double content_height =
        band_count * (month_label_h + 7.0 * cell_size) + (band_count - 1.0) * kBandGap;
    const double content_top =
        top + std::max(0.0, (fig.height() - top - padding - content_height) / 2.0);
    double cursor_y = content_top;
    for (const YearBand& band : bands) {
        const double grid_top = cursor_y + month_label_h;
        add_text(panel.over, {padding + year_label_w, grid_top + 3.5 * cell_size},
                 std::to_string(band.year), small_font, theme.muted_text_color, HAlign::Right,
                 VAlign::Middle);
        for (int row = 0; row < 7; ++row)
            add_text(panel.over,
                     {left_grid - 6.0, grid_top + row * cell_size + cell_size / 2.0},
                     weekday_letter(row, chart.week_start), small_font, theme.muted_text_color,
                     HAlign::Right, VAlign::Middle);

        for (int month = 1; month <= 12; ++month) {
            const std::int64_t month_start = cworks::days_from_civil(band.year, month, 1);
            const std::int64_t next_month_first =
                month < 12 ? cworks::days_from_civil(band.year, month + 1, 1)
                          : cworks::days_from_civil(band.year + 1, 1, 1);
            const std::int64_t month_end = next_month_first - 1;
            const auto w0 = static_cast<double>((month_start - band.grid_start) / 7);
            const double d0 = static_cast<double>(calendar_weekday(month_start, chart.week_start));
            const auto w1 = static_cast<double>((month_end - band.grid_start) / 7);
            const double d1 = static_cast<double>(calendar_weekday(month_end, chart.week_start));

            add_text(panel.over, {left_grid + w0 * cell_size, cursor_y}, month_abbrev(month),
                     small_font, theme.muted_text_color, HAlign::Left, VAlign::Top);

            // A stepped outline that traces exactly the cells belonging to
            // this month within the week grid (the classic d3 calendar-view
            // "month path"): out along the first week's row, down the left
            // edge, along the last week's row, and back up the right edge.
            ShapeStyle outline;
            outline.stroke = theme.axis_color.with_alpha(0.35);
            outline.stroke_width = 1.0;
            std::vector<Point> path = {
                {left_grid + (w0 + 1.0) * cell_size, grid_top + d0 * cell_size},
                {left_grid + w0 * cell_size, grid_top + d0 * cell_size},
                {left_grid + w0 * cell_size, grid_top + 7.0 * cell_size},
                {left_grid + w1 * cell_size, grid_top + 7.0 * cell_size},
                {left_grid + w1 * cell_size, grid_top + (d1 + 1.0) * cell_size},
                {left_grid + (w1 + 1.0) * cell_size, grid_top + (d1 + 1.0) * cell_size},
                {left_grid + (w1 + 1.0) * cell_size, grid_top},
                {left_grid + (w0 + 1.0) * cell_size, grid_top},
            };
            panel.over.emplace_back(std::in_place_type<PolygonItem>, std::move(path), outline);
        }

        for (std::int64_t day = band.jan1; day <= band.dec31; ++day) {
            const auto col = static_cast<double>((day - band.grid_start) / 7);
            const double row = static_cast<double>(calendar_weekday(day, chart.week_start));
            const double x = left_grid + col * cell_size;
            const double y = grid_top + row * cell_size;
            const auto found = model.values.find(day);
            const Color fill = found != model.values.end()
                                   ? chart.color_scale.color(found->second, model.data_min,
                                                             model.data_max)
                                   : chart.color_scale.missing;
            ShapeStyle cell_style;
            cell_style.fill = fill;
            constexpr double kCellGap = 1.5;
            panel.marks.emplace_back(std::in_place_type<RectItem>, RectItem{{x + kCellGap, y + kCellGap, cell_size - 2.0 * kCellGap,
                         cell_size - 2.0 * kCellGap},
                        cell_style});
        }

        cursor_y = grid_top + 7.0 * cell_size + kBandGap;
    }

    if (chart.colorbar) {
        const RectF grid_extent{left_grid, content_top, static_cast<double>(weeks_max) * cell_size,
                                cursor_y - kBandGap - content_top};
        append_colorbar_scale(panel.over, chart.color_scale, model.data_min, model.data_max,
                              grid_extent, theme);
    }

    add_chart_title(panel.over, title, fig, padding);
    scene.root.add(std::move(panel).build());
    return scene;
}

Scene build_scene(const Figure& fig, const GaugeChart& chart) {
    validate_gauge(chart);
    Scene scene = base_scene(fig, chart.title);
    PanelLayers panel;
    const Theme& theme = fig.current_theme();
    const double padding = std::max(16.0, theme.padding);
    const ChartTitle title = fit_chart_title(fig, chart.title);
    const double top = padding + title.height;
    const RectF area{padding, top, fig.width() - 2.0 * padding, fig.height() - top - padding};
    if (area.w <= 60.0 || area.h <= 60.0)
        throw Error(cworks::validation_failed("figure is too small for the gauge chart"));

    const std::size_t count = chart.gauges.size();
    const int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
    const int rows = static_cast<int>(
        std::ceil(static_cast<double>(count) / static_cast<double>(cols)));
    const double cell_w = area.w / static_cast<double>(cols);
    const double cell_h = area.h / static_cast<double>(rows);

    TickSet ticks;
    if (!chart.ticks.empty()) {
        std::vector<double> places; // one outside the scale has no place on it
        for (const double value : chart.ticks)
            if (value >= chart.minimum && value <= chart.maximum) places.push_back(value);
        const std::vector<std::string> plain = value_labels(places);
        for (std::size_t i = 0; i < places.size(); ++i)
            ticks.ticks.push_back({places[i],
                                   chart.value_format.empty()
                                       ? plain[i]
                                       : format_with(chart.value_format, places[i]),
                                   false});
    } else {
        ticks = linear_ticks(chart.minimum, chart.maximum, 5, chart.value_format, false);
    }

    for (std::size_t i = 0; i < count; ++i) {
        const int row = static_cast<int>(i) / cols;
        const int col = static_cast<int>(i) % cols;
        const RectF cell{area.x + col * cell_w, area.y + row * cell_h, cell_w, cell_h};
        draw_gauge(chart, chart.gauges[i], cell, theme, ticks, panel);
    }

    add_chart_title(panel.over, title, fig, padding);
    scene.root.add(std::move(panel).build());
    return scene;
}

} // namespace cplot::detail
