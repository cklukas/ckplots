// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// State diagram (`stateDiagram`, `stateDiagram-v2`): what is drawn, and where.
// state_parser.cpp turns the statements into a tree of regions, states and
// composite states (state_model.hpp); this file states it to the layered
// layout as nodes in nested clusters, and draws what comes back.
//
// Three things are not the layout's own and are made of its parts here:
//
//   * A note stands beside its state. Where the diagram flows up or down, the
//     two share an invisible cluster whose margin is the note's room; where it
//     flows sideways, "right of" is the next rank, so the note is a node there.
//   * A transition between a composite state and a state inside it runs within
//     the frame. The layout has no such edge, so it ends at a small port in the
//     same cluster, from where the line goes straight on to the frame.
//   * Concurrent regions are clusters side by side; the dashed line between
//     them is drawn in the gap.
//
// docs/mermaid-support.md lists what of Mermaid's state diagram is supported.

#include <algorithm>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <cworks/app_error.hpp>

#include "builders.hpp"
#include "canvas.hpp"
#include "cdiagram/error.hpp"
#include "dag_layout.hpp"
#include "diagnostics.hpp"
#include "frame_title.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "state_model.hpp"
#include "style.hpp"

namespace cdiagram::detail {

namespace {

using state::Kind;
using state::Side;

constexpr double kMargin = 22.0;       ///< around the drawing
constexpr double kWrap = 200.0;        ///< longest line of a text
constexpr double kPadX = 14.0;         ///< between a state's text and its sides
constexpr double kPadY = 8.0;
constexpr double kRule = 6.0;          ///< above and below the line under a state's title
constexpr double kStateRadius = 8.0;
constexpr double kStart = 7.0;         ///< radius of a start…
constexpr double kEnd = 9.0;           ///< …and of an end
constexpr double kChoice = 28.0;       ///< diagonal of a choice
constexpr double kBar = 8.0;           ///< thickness of a fork or a join
constexpr double kFramePad = 14.0;     ///< between a composite state's line and its contents
constexpr double kTitlePad = 5.0;      ///< above and below its title
constexpr double kFrameRadius = 8.0;
constexpr double kNotePadX = 10.0;
constexpr double kNotePadY = 7.0;
constexpr double kNoteGap = 26.0;      ///< from a state to the note beside it
constexpr double kNoteStep = 12.0;     ///< between two notes on the same side
constexpr double kArrow = 9.0;

bool vertical(FlowDir dir) { return dir == FlowDir::Down || dir == FlowDir::Up; }

Point middle(const RectF& r) { return {r.x + r.w / 2.0, r.y + r.h / 2.0}; }

RectF around(Point c, DagNodeSize s) { return {c.x - s.w / 2.0, c.y - s.h / 2.0, s.w, s.h}; }

bool holds(const RectF& r, Point p) {
    return p.x >= r.x && p.x <= r.x + r.w && p.y >= r.y && p.y <= r.y + r.h;
}

/// Do two boxes share an area?
bool meet(const RectF& a, const RectF& b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/// The part of the line from `p` to `q` that lies in the box, as a share of
/// its length; false when none does.
bool part_inside(Point p, Point q, const RectF& box, double& t0, double& t1) {
    t0 = 0.0;
    t1 = 1.0;
    const auto clip = [&](double from, double delta, double lo, double hi) {
        if (delta == 0.0) return from > lo && from < hi;
        double a = (lo - from) / delta, b = (hi - from) / delta;
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
        return t0 < t1;
    };
    return clip(p.x, q.x - p.x, box.x, box.x + box.w) && clip(p.y, q.y - p.y, box.y, box.y + box.h);
}

bool runs_through(Point p, Point q, const RectF& box) {
    double t0 = 0.0, t1 = 0.0;
    return part_inside(p, q, box, t0, t1);
}

// -- settings -----------------------------------------------------------------------

/// `config.state`, with Mermaid's keys.
DagParams read_spacing(const Document& document, const RenderOptions& options) {
    const FrontMatter matter(document, options, "state");
    DagParams params;
    const auto length = [&](std::string_view key, double fallback) {
        const std::optional<double> value = matter.number(key);
        if (!value) return fallback;
        // Bounded: a typing error must not make a drawing nobody can open.
        if (*value >= 1.0 && *value <= 1000.0) return *value;
        diagnose(options, cworks::Diagnostic::Severity::Warning,
                 document.type_name() + ": config.state." + std::string(key) +
                     " must lie between 1 and 1000 (ignored)");
        return fallback;
    };
    params.node_sep = length("nodeSpacing", params.node_sep);
    params.rank_sep = length("rankSpacing", params.rank_sep);
    return params;
}

/// The colours of everything no style says otherwise about: the mode's, or
/// what `config.themeVariables` sets, by Mermaid's names. A name for one kind
/// of element goes before the general one.
struct Colors {
    StyleProps state{};
    StyleProps composite{};              ///< its fill is that of the title band
    std::optional<Color> body{};         ///< of a composite state, below its title
    StyleProps transition{};
    std::optional<Color> special{};      ///< starts, ends, forks and joins
    StyleProps note{};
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
                         document.type_name() + ": config.themeVariables." + std::string(name) +
                             ": unrecognized colour '" + excerpt(*value) + "' (ignored)");
            else if (!found)
                found = read;
        }
        return found;
    };
    Colors colors;
    colors.state.fill = color({"stateBkg", "mainBkg", "primaryColor"});
    colors.state.stroke = color({"stateBorder", "nodeBorder", "primaryBorderColor"});
    colors.state.text = color({"stateLabelColor", "primaryTextColor"});
    colors.composite.fill = color({"compositeTitleBackground"});
    colors.composite.stroke = color({"compositeBorder"});
    if (!colors.composite.stroke) colors.composite.stroke = colors.state.stroke;
    colors.body = color({"compositeBackground"});
    colors.transition.stroke = color({"transitionColor", "lineColor"});
    colors.transition.text = color({"transitionLabelColor", "textColor"});
    colors.special = color({"specialStateColor"});
    if (!colors.special) colors.special = colors.transition.stroke;
    colors.note.fill = color({"noteBkgColor"});
    colors.note.stroke = color({"noteBorderColor"});
    colors.note.text = color({"noteTextColor"});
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

// -- the drawing ----------------------------------------------------------------------

/// A cluster of the layout before notes add theirs.
struct Frame {
    int parent = -1;
    int composite = -1;  ///< the composite state it is the frame of, or…
    int region = -1;     ///< …the concurrent region it holds
    std::optional<state::Direction> direction{};
    std::size_t line = 0;
    int cluster = -1;    ///< its number in the layout
};

/// A note and where it goes.
struct PlacedNote {
    std::size_t line = 0;
    Label label{};
    DagNodeSize size{};
    Side side = Side::Right;
    int state = -1;       ///< -1 for a note of its own
    bool beside = false;  ///< it stands beside its state, in the room…
    int wrapper = -1;     ///< …that this cluster keeps for it
    int node = -1;        ///< else the node of the layout it is…
    int edge = -1;        ///< …and the edge that joins it to its state
    RectF box{};
};

/// A transition between a composite state and a state inside it.
struct Port {
    int node = -1;
    bool at_start = false;  ///< the composite state is where it comes from
};

class Builder {
public:
    Builder(const Document& document, const RenderOptions& options)
        : options_(options), name_(document.type_name()), style_(style_for(options)),
          font_(options.theme.base_font()), params_(read_spacing(document, options)),
          colors_(read_colors(document, options)), model_(state::parse(document, options)) {}

    cplot::Scene build() {
        read_directions();
        describe();
        lay_out();
        place_routes();
        place_notes();
        canvas_.background = style_.page;
        canvas_.width = layout_.width + 2.0 * kMargin;
        canvas_.height = layout_.height + 2.0 * kMargin;
        mix_bodies();
        draw_composites();
        draw_dividers();
        draw_transitions();
        draw_notes();
        draw_states();
        return canvas_.bake();
    }

private:
    Label label(const state::Text& text, const StyleProps& style, double wrap = kWrap) const {
        return make_label(text.source, {&options_, name_, text.line}, {styled(font_, style), wrap},
                          text.quoted ? LabelSyntax{} : kFreeText);
    }
    void warn(std::size_t line, std::string_view what) const {
        diagnose(options_, cworks::Diagnostic::Severity::Warning, at_line(name_, line, what));
    }
    static Point shift(Point p) { return {p.x + kMargin, p.y + kMargin}; }
    static RectF shift(const RectF& r) { return {r.x + kMargin, r.y + kMargin, r.w, r.h}; }

    // -- structure --------------------------------------------------------------------

    FlowDir direction_of(int region) const {
        const int frame = region_frame_[region];
        return frame < 0 ? model_.dir : directions_[frame];
    }
    bool is_composite(int s) const { return model_.states[s].composite >= 0; }
    /// Does the composite state `outer` hold `inner`, at any depth?
    bool encloses(int outer, int inner) const {
        if (!is_composite(outer) || outer == inner) return false;
        for (int c = model_.regions[model_.states[inner].region].composite; c >= 0;
             c = model_.regions[model_.states[model_.composites[c].state].region].composite)
            if (model_.composites[c].state == outer) return true;
        return false;
    }

    /// Make the frames, and ask the layout which way each will flow: a bar
    /// lies across the flow and a note stands according to it.
    void read_directions() {
        region_frame_.assign(model_.regions.size(), -1);
        composite_frame_.assign(model_.composites.size(), -1);
        const auto add_regions = [&](const std::vector<int>& regions, int parent) {
            for (const int r : regions) {
                region_frame_[r] = parent;
                if (regions.size() < 2) continue;
                region_frame_[r] = static_cast<int>(frames_.size());
                frames_.push_back({parent, -1, r, model_.regions[r].direction, model_.regions[r].line, -1});
            }
        };
        add_regions(model_.top, -1);
        for (std::size_t c = 0; c < model_.composites.size(); ++c) {
            const state::Composite& composite = model_.composites[c];
            const int number = static_cast<int>(frames_.size());
            composite_frame_[c] = number;
            frames_.push_back({region_frame_[model_.states[composite.state].region], static_cast<int>(c), -1,
                               composite.direction, composite.line, -1});
            add_regions(composite.regions, number);
        }

        DagGraph graph;
        for (const Frame& frame : frames_) {
            DagCluster cluster;
            cluster.parent = frame.parent;
            if (frame.direction) cluster.dir = frame.direction->dir;
            graph.clusters.push_back(cluster);
        }
        for (const state::State& s : model_.states) {
            graph.nodes.push_back({});
            // A composite state is a cluster; the node that keeps its number
            // here says nothing.
            graph.node_cluster.push_back(region_frame_[s.region]);
        }
        const auto end = [&](int s) {
            const int c = model_.states[s].composite;
            return c < 0 ? DagEnd(s) : DagEnd::on_cluster(composite_frame_[c]);
        };
        for (const state::Transition& t : model_.transitions) graph.edges.push_back({end(t.from), end(t.to)});
        directions_ = cluster_directions(graph, model_.dir);
        for (std::size_t f = 0; f < frames_.size(); ++f) {
            const std::optional<state::Direction>& wanted = frames_[f].direction;
            if (!wanted || wanted->dir == directions_[f]) continue;
            warn(wanted->line, "this direction has no effect, because a transition joins a state inside with one "
                               "outside; the states are laid out like those around them");
        }
    }

    // -- sizes ------------------------------------------------------------------------

    /// What stands beside a state's transitions to itself, from its middle.
    double loops_reach(int s) const {
        double half = 0.0, last = 0.0;
        for (std::size_t k = 0; k < model_.transitions.size(); ++k) {
            const state::Transition& t = model_.transitions[k];
            if (t.from != s || t.to != s) continue;
            half = std::max(half + 8.0, last > 0.0 ? last / 2.0 + 5.0 : 0.0);
            last = transition_labels_[k].height();
        }
        return std::max(half, last / 2.0);
    }

    /// How long a bar has to be for the lines that meet it.
    double bar_length(int s) const {
        std::size_t in = 0, out = 0;
        for (const state::Transition& t : model_.transitions) {
            if (t.to == s) ++in;
            if (t.from == s) ++out;
        }
        return std::clamp(30.0 * static_cast<double>(std::max(in, out)), 70.0, 600.0);
    }

    void measure_state(int s) {
        const state::State& state = model_.states[s];
        StyleProps& style = styles_[s];
        DagNodeSize& size = sizes_[s];
        switch (state.kind) {
        case Kind::Start: size = {2.0 * kStart, 2.0 * kStart}; return;
        case Kind::End: size = {2.0 * kEnd, 2.0 * kEnd}; return;
        case Kind::Choice:
            style = layered(colors_.state, model_.sheet.resolve(state.id));
            size = {kChoice, kChoice};
            return;
        case Kind::Fork:
        case Kind::Join: {
            style = model_.sheet.resolve(state.id, false);
            const double length = bar_length(s);
            size = vertical(direction_of(state.region)) ? DagNodeSize{length, kBar} : DagNodeSize{kBar, length};
            return;
        }
        case Kind::Plain: break;
        }
        const bool composite = state.composite >= 0;
        style = composite ? layered(colors_.composite, model_.sheet.resolve(state.id, false))
                          : layered(colors_.state, model_.sheet.resolve(state.id));
        if (composite) return; // measured with its frame
        std::vector<Label>& texts = texts_[s];
        if (state.texts.empty()) texts.push_back(label({state.id, false, state.line}, style));
        for (const state::Text& text : state.texts) texts.push_back(label(text, style));
        double width = 0.0, height = 2.0 * kPadY + 2.0 * kRule * static_cast<double>(texts.size() > 1);
        for (const Label& text : texts) {
            width = std::max(width, text.width());
            height += text.height();
        }
        size = {std::max(width + 2.0 * kPadX, 36.0), std::max(height, 2.0 * kPadY + font_.size)};
    }

    /// Measure everything and state it to the layout.
    void describe() {
        const std::size_t count = model_.states.size();
        styles_.resize(count);
        sizes_.resize(count);
        texts_.resize(count);
        node_of_.assign(count, -1);
        for (const state::Transition& t : model_.transitions)
            transition_labels_.push_back(t.label ? label(*t.label, {}) : Label{});
        for (std::size_t s = 0; s < count; ++s) measure_state(static_cast<int>(s));
        for (std::size_t s = 0; s < count; ++s)
            for (const state::Note& note : model_.states[s].notes)
                add_note(note.text, note.side, static_cast<int>(s), model_.states[s].region);

        // The frames, and around a state with notes the room for them.
        for (Frame& frame : frames_) {
            int parent = frame.parent < 0 ? -1 : frames_[frame.parent].cluster;
            double least = 0.0;
            if (frame.composite >= 0) {
                const int s = model_.composites[frame.composite].state;
                parent = wrap_with_notes(s, parent);
                for (const PlacedNote& note : notes_)
                    if (note.state == s && note.beside) least = std::max(least, stack_height(s, note.side));
            }
            frame.cluster = static_cast<int>(graph_.clusters.size());
            DagCluster cluster;
            cluster.parent = parent;
            if (frame.direction) cluster.dir = frame.direction->dir;
            cluster.min_height = least;
            cluster.line = frame.line;
            graph_.clusters.push_back(cluster);
        }
        for (std::size_t s = 0; s < count; ++s) {
            if (is_composite(static_cast<int>(s))) continue;
            const int frame = region_frame_[model_.states[s].region];
            const int cluster = wrap_with_notes(static_cast<int>(s), frame < 0 ? -1 : frames_[frame].cluster);
            DagNodeSize room = sizes_[s];
            for (const PlacedNote& note : notes_)
                if (note.state == static_cast<int>(s) && note.beside) {
                    // A line at the side of the state passes above the loops.
                    if (note.side == Side::Right)
                        if (const double reach = loops_reach(static_cast<int>(s)); reach > 0.0)
                            sizes_[s].h = std::max(sizes_[s].h, 2.0 * (reach + 9.0));
                    room.h = std::max({room.h, sizes_[s].h, stack_height(static_cast<int>(s), note.side)});
                }
            node_of_[s] = add_node(room, cluster, model_.states[s].line);
        }

        // The layout refuses these numbers too, but in its own terms.
        if (graph_.clusters.size() > kMaxDagClusters)
            refuse(graph_.clusters[kMaxDagClusters].line,
                   "more than 128 composite states, regions and states with notes beside them cannot be drawn");

        for (std::size_t k = 0; k < model_.transitions.size(); ++k) add_transition(k);
        for (PlacedNote& note : notes_) {
            if (note.beside) continue;
            // The next rank is to the right where the flow goes there.
            const bool after = (direction_of(model_.states[note.state].region) == FlowDir::Right) ==
                               (note.side == Side::Right);
            note.node = add_node(note.size, cluster_of_region(model_.states[note.state].region), note.line);
            note.edge = static_cast<int>(graph_.edges.size());
            const DagEnd state = end_of(note.state), here(note.node);
            graph_.edges.push_back(after ? DagEdge{state, here} : DagEdge{here, state});
            graph_.edges.back().line = note.line;
        }
        for (const state::LooseNote& loose : model_.loose_notes) {
            add_note(loose.text, Side::Right, -1, loose.region);
            notes_.back().node = add_node(notes_.back().size, cluster_of_region(loose.region), loose.text.line);
        }
        if (graph_.nodes.size() > kMaxDagNodes)
            refuse(graph_.node_lines[kMaxDagNodes],
                   "more than 1024 states and notes cannot be drawn (a transition between a composite state and a "
                   "state inside it counts as one more)");
    }
    [[noreturn]] void refuse(std::size_t line, std::string_view what) const {
        throw Error(cworks::validation_failed(at_line(name_, line, what)));
    }

    int cluster_of_region(int region) const {
        const int frame = region_frame_[region];
        return frame < 0 ? -1 : frames_[frame].cluster;
    }
    int add_node(DagNodeSize size, int cluster, std::size_t line) {
        graph_.nodes.push_back(size);
        graph_.node_cluster.push_back(cluster);
        graph_.node_lines.push_back(line);
        return static_cast<int>(graph_.nodes.size()) - 1;
    }
    DagEnd end_of(int s) const {
        const int c = model_.states[s].composite;
        return c < 0 ? DagEnd(node_of_[s]) : DagEnd::on_cluster(frames_[composite_frame_[c]].cluster);
    }

    void add_transition(std::size_t k) {
        const state::Transition& t = model_.transitions[k];
        DagEdge edge{end_of(t.from), end_of(t.to)};
        edge.line = t.line;
        edge.label = {transition_labels_[k].width(), transition_labels_[k].height()};
        ports_.emplace_back();
        if (const bool out = encloses(t.from, t.to); out || encloses(t.to, t.from)) {
            const int outer = out ? t.from : t.to, inner = out ? t.to : t.from;
            // In the region of the composite state that leads to the other.
            int region = model_.states[inner].region;
            while (model_.composites[model_.regions[region].composite].state != outer)
                region = model_.states[model_.composites[model_.regions[region].composite].state].region;
            Port& port = ports_.back();
            port.node = add_node({8.0, 2.0}, cluster_of_region(region), t.line);
            port.at_start = out;
            graph_.gates.push_back(port.node);
            // Always before the state, so that it lies near the frame.
            edge.from = DagEnd(port.node);
            edge.to = end_of(inner);
        }
        graph_.edges.push_back(edge);
    }

    // -- notes, before the layout -----------------------------------------------------------

    void add_note(const state::Text& text, Side side, int s, int region) {
        PlacedNote note;
        note.line = text.line;
        note.label = label(text, colors_.note);
        note.size = {note.label.width() + 2.0 * kNotePadX,
                     std::max(note.label.height(), font_.size) + 2.0 * kNotePadY};
        note.side = side;
        note.state = s;
        note.beside = s >= 0 && vertical(direction_of(region));
        notes_.push_back(std::move(note));
    }

    /// The height of a state's notes on one side, one above the other.
    double stack_height(int s, Side side) const {
        double height = 0.0;
        for (const PlacedNote& note : notes_)
            if (note.state == s && note.side == side)
                height += note.size.h + (height > 0.0 ? kNoteStep : 0.0);
        return height;
    }

    /// Give a state with notes beside it a cluster that has room for them.
    /// Returns the cluster the state goes into.
    int wrap_with_notes(int s, int cluster) {
        double left = 0.0, right = 0.0;
        std::size_t line = 0;
        for (const PlacedNote& note : notes_)
            if (note.state == s && note.beside) {
                double& room = note.side == Side::Left ? left : right;
                room = std::max(room, note.size.w + kNoteGap);
                if (line == 0) line = note.line;
            }
        if (left == 0.0 && right == 0.0) return cluster;
        DagCluster wrapper;
        wrapper.parent = cluster;
        wrapper.line = line;
        wrapper.margin = {left, right, 0.0, 0.0};
        const int number = static_cast<int>(graph_.clusters.size());
        graph_.clusters.push_back(wrapper);
        for (PlacedNote& note : notes_)
            if (note.state == s && note.beside) note.wrapper = number;
        return number;
    }

    // -- layout ----------------------------------------------------------------------------

    /// The titles of the composite states, and the room their frames need.
    void set_titles() {
        for (std::size_t c = 0; c < model_.composites.size(); ++c) {
            const int s = model_.composites[c].state;
            const state::State& state = model_.states[s];
            RichText text;
            for (const state::Text& line : state.texts) {
                RichText more = parse_label(line.source, {&options_, name_, line.line},
                                            line.quoted ? LabelSyntax{} : kFreeText);
                text.lines.insert(text.lines.end(), more.lines.begin(), more.lines.end());
            }
            if (text.empty()) text = parse_label(state.id, {&options_, name_, state.line}, kFreeText);
            titles_.push_back(FrameTitle(text, {styled(font_, styles_[s]), kWrap}));
            DagCluster& cluster = graph_.clusters[frames_[composite_frame_[c]].cluster];
            cluster.margin = {kFramePad, kFramePad, 2.0 * kTitlePad + kFramePad, kFramePad};
            titles_[c].ask_room(cluster, kTitlePad, kTitlePad + kFramePad, kFramePad);
        }
    }
    RectF title_rect(std::size_t c) const {
        return shift(layout_.title_rects[frames_[composite_frame_[c]].cluster]);
    }
    int title_way(std::size_t c) const { return layout_.title_ways[frames_[composite_frame_[c]].cluster]; }
    double title_band(std::size_t c) const { return title_rect(c).h + 2.0 * kTitlePad; }

    void lay_out() {
        params_.dir = model_.dir;
        params_.type = name_;
        set_titles();
        layout_ = layout_dag(graph_, params_);
        // A state at which many transitions end is as long as they need. The
        // circles of the start and the end keep their size.
        bool grown = false;
        const std::vector<DagNodeSize> missing = missing_room(graph_, params_, layout_);
        for (std::size_t s = 0; s < model_.states.size() && !missing.empty(); ++s) {
            const Kind kind = model_.states[s].kind;
            const int node = node_of_[s];
            if (node < 0 || kind == Kind::Start || kind == Kind::End) continue;
            const DagNodeSize more = missing[static_cast<std::size_t>(node)];
            if (more.w <= 0.0 && more.h <= 0.0) continue;
            for (DagNodeSize* size : {&sizes_[s], &graph_.nodes[static_cast<std::size_t>(node)]})
                *size = {size->w + more.w, size->h + more.h};
            grown = true;
        }
        if (grown) {
            layout_ = {};  // its lines can be megabytes
            layout_ = layout_dag(graph_, params_);
        }
    }

    RectF frame_rect(std::size_t c) const {
        return shift(layout_.cluster_rects[frames_[composite_frame_[c]].cluster]);
    }
    /// The box a state is drawn in; that of a composite state is its frame.
    RectF box_of(int s) const {
        if (const int c = model_.states[s].composite; c >= 0) return frame_rect(static_cast<std::size_t>(c));
        return around(shift(layout_.centers[node_of_[s]]), sizes_[s]);
    }
    std::vector<Point> outline_of(int s) const {
        if (is_composite(s)) return {};
        const RectF box = box_of(s);
        const Point c = middle(box);
        switch (model_.states[s].kind) {
        case Kind::Start: return circle_outline(c, kStart);
        case Kind::End: return circle_outline(c, kEnd);
        case Kind::Choice: return diamond_outline(c, box.w, box.h);
        default: return box_outline(c, box.w, box.h);
        }
    }

    /// Where the transitions run, cut at the outlines of what they join.
    void place_routes() {
        for (std::size_t k = 0; k < model_.transitions.size(); ++k) {
            const state::Transition& t = model_.transitions[k];
            std::vector<Point> route = std::move(layout_.routes[k]);
            for (Point& p : route) p = shift(p);
            const Port& port = ports_[k];
            if (port.node >= 0 && route.size() > 1) {
                const int inner = port.at_start ? t.to : t.from;
                route = clip_route(std::move(route), {}, outline_of(inner));
                extend_to_frame(route, port.at_start ? t.from : t.to, k);
                if (!port.at_start) std::reverse(route.begin(), route.end());
            } else {
                route = clip_route(std::move(route), outline_of(t.from), outline_of(t.to));
            }
            routes_.push_back(std::move(route));
        }
    }

    /// Lead a route that begins at a port on to the frame of `outer`: straight
    /// on against the flow, or, where something stands there, to another side.
    void extend_to_frame(std::vector<Point>& route, int outer, std::size_t k) const {
        const RectF frame = box_of(outer);
        const Point p = route.front();
        const Point up{p.x, frame.y}, down{p.x, frame.y + frame.h};
        const Point left{frame.x, p.y}, right{frame.x + frame.w, p.y};
        std::vector<Point> ways;
        switch (direction_of(model_.composites[model_.states[outer].composite].regions.front())) {
        case FlowDir::Down: ways = {up, left, right, down}; break;
        case FlowDir::Up: ways = {down, left, right, up}; break;
        case FlowDir::Right: ways = {left, up, down, right}; break;
        case FlowDir::Left: ways = {right, up, down, left}; break;
        }
        std::size_t best = 0, fewest = std::numeric_limits<std::size_t>::max();
        for (std::size_t i = 0; i < ways.size(); ++i) {
            std::size_t crossed = 0;
            for (std::size_t s = 0; s < model_.states.size(); ++s) {
                const RectF box = box_of(static_cast<int>(s));
                if (static_cast<int>(s) != outer && !holds(box, p) && runs_through(ways[i], p, box)) ++crossed;
            }
            for (std::size_t c = 0; c < titles_.size(); ++c)
                if (runs_through(ways[i], p, title_rect(c))) ++crossed;
            for (std::size_t j = 0; j < model_.transitions.size(); ++j)
                if (j != k && runs_through(ways[i], p, shift(layout_.label_rects[j]))) ++crossed;
            if (crossed < fewest) {
                fewest = crossed;
                best = i;
            }
        }
        route.insert(route.begin(), ways[best]);
    }

    /// Put every note beside its state.
    void place_notes() {
        for (PlacedNote& note : notes_)
            if (note.node >= 0) note.box = around(shift(layout_.centers[note.node]), note.size);
        for (std::size_t i = 0; i < notes_.size(); ++i) {
            const PlacedNote& first = notes_[i];
            if (!first.beside) continue;
            const auto same_stack = [&](const PlacedNote& note) {
                return note.state == first.state && note.side == first.side;
            };
            if (std::any_of(notes_.begin(), notes_.begin() + static_cast<std::ptrdiff_t>(i), same_stack)) continue;
            double width = 0.0;
            for (const PlacedNote& note : notes_)
                if (same_stack(note)) width = std::max(width, note.size.w);
            const RectF room = shift(layout_.cluster_rects[first.wrapper]);
            const bool left = first.side == Side::Left;
            const double height = stack_height(first.state, first.side);
            RectF stack{left ? room.x : room.x + room.w - width, middle(box_of(first.state)).y - height / 2.0, width,
                        height};
            stack.y = free_height(stack, room);
            double y = stack.y;
            for (PlacedNote& note : notes_) {
                if (!same_stack(note)) continue;
                note.box = {left ? stack.x + width - note.size.w : stack.x, y, note.size.w, note.size.h};
                y += note.size.h + kNoteStep;
            }
        }
    }

    /// The height nearest to its own at which `box` stands in `room` without a
    /// transition running through it: those of the states inside a composite
    /// state may leave it on the side of its notes.
    double free_height(const RectF& box, const RectF& room) const {
        constexpr double kClear = 4.0;
        const double highest = room.y, lowest = room.y + room.h - box.h;
        if (lowest <= highest) return (highest + lowest) / 2.0;
        const double wish = std::clamp(box.y, highest, lowest);
        // The heights at which a piece of a line would lie on the box.
        std::vector<std::pair<double, double>> taken;
        const RectF column{box.x - kClear, room.y, box.w + 2.0 * kClear, room.h};
        for (const std::vector<Point>& route : routes_)
            for (std::size_t i = 0; i + 1 < route.size(); ++i) {
                double t0 = 0.0, t1 = 0.0;
                const Point p = route[i], q = route[i + 1];
                if (!part_inside(p, q, column, t0, t1)) continue;
                const double a = p.y + (q.y - p.y) * t0, b = p.y + (q.y - p.y) * t1;
                taken.push_back({std::min(a, b) - box.h - kClear, std::max(a, b) + kClear});
            }
        std::sort(taken.begin(), taken.end());
        // The free height next above and next below the wished one.
        double above = wish, below = wish;
        for (const auto& [lo, hi] : taken)
            if (below > lo && below < hi) below = hi;
        std::sort(taken.begin(), taken.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        for (const auto& [lo, hi] : taken)
            if (above > lo && above < hi) above = lo;
        const bool up = above >= highest, down = below <= lowest;
        if (!up && !down) return wish;
        if (!down || (up && wish - above <= below - wish)) return above;
        return below;
    }

    // -- drawing -----------------------------------------------------------------------------

    /// The colours below the titles of the composite states. An author's
    /// colour lies under the lines and labels of everything inside, so it is
    /// thinned until they can be read on it.
    void mix_bodies() {
        for (const state::Composite& composite : model_.composites) {
            std::optional<Color> tint = model_.sheet.resolve(model_.states[composite.state].id, false).fill;
            if (!tint) tint = colors_.body;
            bodies_.push_back(tint ? cplot::composite(backdrop_tint(*tint, style_), style_.entity_fill)
                                   : style_.entity_fill);
        }
    }

    /// The frames, drawn first so that everything else stands on them; the
    /// outer ones before those inside.
    void draw_composites() {
        for (std::size_t c = 0; c < model_.composites.size(); ++c) {
            const state::State& state = model_.states[model_.composites[c].state];
            const StyleProps& style = styles_[model_.composites[c].state];
            const RectF frame = frame_rect(c);
            if (options_.regions != nullptr) options_.regions->push_back({state.id, 2 /* HitRole::Group */, frame, {}, {}, {}, model_.composites[c].line});
            if (const LinkDirective* link = find_link(model_.links, {state.id}))
                canvas_.add_link(frame, link->href, link->title, link->target);

            const Color title_fill = style.fill.value_or(style_.header_fill);
            ShapeStyle paint;
            paint.fill = title_fill;
            canvas_.rounded_rect(frame, kFrameRadius, paint);
            // The body below the title: square corners above, round below.
            const double band = title_band(c);
            const RectF body{frame.x, frame.y + band, frame.w, frame.h - band};
            constexpr double kRound = 0.5522847498 * kFrameRadius;
            const double right = body.x + body.w, bottom = body.y + body.h;
            cplot::PathItem path;
            path.style.fill = bodies_[c];
            path.move_to({body.x, body.y})
                .line_to({right, body.y})
                .line_to({right, bottom - kFrameRadius})
                .curve_to({right, bottom - kFrameRadius + kRound}, {right - kFrameRadius + kRound, bottom},
                          {right - kFrameRadius, bottom})
                .line_to({body.x + kFrameRadius, bottom})
                .curve_to({body.x + kFrameRadius - kRound, bottom}, {body.x, bottom - kFrameRadius + kRound},
                          {body.x, bottom - kFrameRadius})
                .close();
            canvas_.path(std::move(path));
            ShapeStyle line;
            line.stroke = style.stroke.value_or(style_.node_stroke);
            line.stroke_width = style.stroke_width.value_or(1.0);
            canvas_.line({frame.x, body.y}, {right, body.y}, line);
            if (style.dash) line.dash = *style.dash;
            canvas_.rounded_rect(frame, kFrameRadius, line);

            if (title_way(c) < 0) continue;
            const RectF place = title_rect(c);
            title_rects_.push_back(place);
            titles_[c].way(title_way(c))
                .draw(canvas_, middle(place),
                      style.text ? *style.text : style.fill ? text_on(*style.fill, style_) : style_.text);
        }
    }

    /// The dashed lines between concurrent regions.
    void draw_dividers() {
        const RectF page{kMargin, kMargin, layout_.width, layout_.height};
        divide(model_.top, page);
        for (std::size_t c = 0; c < model_.composites.size(); ++c) {
            const RectF frame = frame_rect(c);
            const double band = title_band(c);
            divide(model_.composites[c].regions, {frame.x, frame.y + band, frame.w, frame.h - band});
        }
    }
    void divide(const std::vector<int>& regions, const RectF& inside) {
        if (regions.size() < 2) return;
        std::vector<RectF> boxes;
        for (const int r : regions)
            boxes.push_back(shift(layout_.cluster_rects[frames_[region_frame_[r]].cluster]));
        ShapeStyle dashed;
        dashed.stroke = style_.muted;
        dashed.stroke_width = 1.2;
        dashed.dash = cplot::DashPattern{{6.0, 4.0}};
        // Side by side or one below the other, whichever they are.
        for (const bool beside : {true, false}) {
            const auto lo = [&](const RectF& r) { return beside ? r.x : r.y; };
            const auto hi = [&](const RectF& r) { return beside ? r.x + r.w : r.y + r.h; };
            std::sort(boxes.begin(), boxes.end(), [&](const RectF& a, const RectF& b) { return lo(a) < lo(b); });
            bool apart = true;
            for (std::size_t i = 0; i + 1 < boxes.size(); ++i) apart = apart && hi(boxes[i]) <= lo(boxes[i + 1]);
            if (!apart) continue;
            for (std::size_t i = 0; i + 1 < boxes.size(); ++i) {
                const double at = (hi(boxes[i]) + lo(boxes[i + 1])) / 2.0;
                if (beside) canvas_.line({at, inside.y}, {at, inside.y + inside.h}, dashed);
                else canvas_.line({inside.x, at}, {inside.x + inside.w, at}, dashed);
            }
            return;
        }
        // Transitions between the regions pulled them out of line.
        for (const RectF& box : boxes)
            canvas_.rounded_rect({box.x - 6.0, box.y - 6.0, box.w + 12.0, box.h + 12.0}, 4.0, dashed);
    }

    /// The colour of a transition's label: that of labels, or a readable one
    /// where a composite state's own colour lies below it.
    Color label_color(const RectF& rect) const {
        if (colors_.transition.text) return *colors_.transition.text;
        std::optional<Color> behind;
        for (std::size_t c = 0; c < model_.composites.size(); ++c)
            if (meet(frame_rect(c), rect)) behind = bodies_[c];
        return behind && *behind != style_.entity_fill ? cplot::readable_on(*behind, style_.muted, style_.text)
                                                       : style_.muted;
    }

    void draw_transitions() {
        ShapeStyle line;
        line.stroke = colors_.transition.stroke.value_or(style_.edge);
        line.stroke_width = 1.4;
        for (std::size_t k = 0; k < model_.transitions.size(); ++k) {
            const std::vector<Point> route = std::move(routes_[k]);
            if (route.size() < 2) {
                warn(model_.transitions[k].line, "this transition could not be drawn");
                continue;
            }
            const RectF label_rect = shift(layout_.label_rects[k]);
            std::vector<RectF> gaps = title_rects_;
            gaps.push_back(label_rect);
            canvas_.polyline_around(retract_end(route, kArrow - 1.0), gaps, line);
            canvas_.arrow_head(route.back(), route[route.size() - 2], kArrow, 8.0, *line.stroke);
            transition_labels_[k].draw(canvas_, middle(label_rect), label_color(label_rect));
            if (options_.regions != nullptr) add_region(route, k, model_.transitions[k].line);
        }
    }

    /// A connection's clickable region is the box its route occupies, grown so
    /// a one-pixel line is still something a person can hit. Named by ordinal
    /// because connections have no key of their own.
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

    /// The notes, and the dashed lines that tie them to their states.
    void draw_notes() {
        ShapeStyle tie;
        tie.stroke = style_.muted;
        tie.stroke_width = 1.0;
        tie.dash = cplot::DashPattern{{3.0, 3.0}};
        ShapeStyle paper;
        paper.fill = colors_.note.fill.value_or(style_.note_fill);
        paper.stroke = colors_.note.stroke.value_or(style_.note_stroke);
        paper.stroke_width = 1.0;
        const Color ink = colors_.note.text   ? *colors_.note.text
                          : colors_.note.fill ? text_on(*colors_.note.fill, style_)
                                              : style_.text;
        std::size_t ordinal = 0;
        for (const PlacedNote& note : notes_) {
            if (note.state >= 0) canvas_.polyline_around(tie_of(note), title_rects_, tie);
            canvas_.rect(note.box, paper);
            note.label.draw(canvas_, middle(note.box), ink);
            if (options_.regions != nullptr) {
                DrawnRegion region{"#" + std::to_string(ordinal++), 0 /* HitRole::Node */, note.box};
                region.object_kind = "state.note";
                region.line = note.line;
                options_.regions->push_back(std::move(region));
            }
        }
    }

    std::vector<Point> tie_of(const PlacedNote& note) const {
        const Point c = middle(note.box);
        if (note.edge >= 0) {
            std::vector<Point> route = layout_.routes[note.edge];
            for (Point& p : route) p = shift(p);
            const std::vector<Point> paper = box_outline(c, note.box.w, note.box.h), state = outline_of(note.state);
            const bool from_state = graph_.edges[note.edge].to == DagEnd(note.node);
            return clip_route(std::move(route), from_state ? state : paper, from_state ? paper : state);
        }
        // Straight across, at a height both have; above the state's
        // transitions to itself, which lie on its right.
        const RectF box = box_of(note.state);
        const bool left = note.side == Side::Left;
        const double loops = left ? 0.0 : loops_reach(note.state);
        double y = middle(box).y - (loops > 0.0 ? loops + 3.0 : 0.0);
        if (is_composite(note.state)) {
            const double highest = box.y + kFrameRadius, lowest = loops > 0.0 ? y : box.y + box.h - kFrameRadius;
            y = std::clamp(c.y, highest, std::max(highest, lowest));
        }
        const double side = left ? box.x : box.x + box.w;
        const double edge = left ? note.box.x + note.box.w : note.box.x;
        if (y > note.box.y + 2.0 && y < note.box.y + note.box.h - 2.0) return {{side, y}, {edge, y}};
        const double turn = edge + (left ? kNoteGap / 2.0 : -kNoteGap / 2.0);
        return {{side, y}, {turn, y}, {turn, c.y}, {edge, c.y}};
    }

    void draw_states() {
        const Color special = colors_.special.value_or(style_.edge);
        for (std::size_t s = 0; s < model_.states.size(); ++s) {
            const state::State& state = model_.states[s];
            if (state.composite >= 0) continue;
            const StyleProps& style = styles_[s];
            const RectF box = box_of(static_cast<int>(s));
            const Point c = middle(box);
            ShapeStyle ink;
            if (state.kind == Kind::Start) {
                ink.fill = special;
                canvas_.circle(c, kStart, ink);
                continue;
            }
            if (state.kind == Kind::End) {
                ink.stroke = special;
                ink.stroke_width = 1.4;
                canvas_.circle(c, kEnd, ink);
                ShapeStyle dot;
                dot.fill = special;
                canvas_.circle(c, 4.5, dot);
                continue;
            }
            if (options_.regions != nullptr) options_.regions->push_back({state.id, 0 /* HitRole::Node */, box});
            if (const LinkDirective* link = find_link(model_.links, {state.id}))
                canvas_.add_link(box, link->href, link->title, link->target);
            if (state.kind == Kind::Fork || state.kind == Kind::Join) {
                ink.fill = style.fill.value_or(special);
                if (style.stroke) ink.stroke = style.stroke;
                canvas_.rounded_rect(box, 2.0, ink);
                continue;
            }
            ink.fill = style.fill.value_or(style_.node_fill);
            ink.stroke = style.stroke.value_or(style_.node_stroke);
            ink.stroke_width = style.stroke_width.value_or(1.0);
            if (style.dash) ink.dash = *style.dash;
            if (state.kind == Kind::Choice) {
                canvas_.polygon({{c.x, box.y}, {box.x + box.w, c.y}, {c.x, box.y + box.h}, {box.x, c.y}}, ink);
                continue;
            }
            canvas_.rounded_rect(box, kStateRadius, ink);
            draw_texts(static_cast<int>(s), box, ink);
        }
    }

    /// A state's descriptions: the first as its title, and the others under a
    /// line below it.
    void draw_texts(int s, const RectF& box, const ShapeStyle& ink) {
        const std::vector<Label>& texts = texts_[s];
        const StyleProps& style = styles_[s];
        const Color color = style.text ? *style.text : style.fill ? text_on(*style.fill, style_) : style_.text;
        double height = 2.0 * kRule * static_cast<double>(texts.size() > 1);
        for (const Label& text : texts) height += text.height();
        double y = middle(box).y - height / 2.0;
        for (std::size_t i = 0; i < texts.size(); ++i) {
            texts[i].draw(canvas_, {middle(box).x, y}, color, HAlign::Center, VAlign::Top);
            y += texts[i].height();
            if (i > 0 || texts.size() == 1) continue;
            ShapeStyle rule;
            rule.stroke = ink.stroke;
            rule.stroke_width = 1.0;
            canvas_.line({box.x, y + kRule}, {box.x + box.w, y + kRule}, rule);
            y += 2.0 * kRule;
        }
    }

    const RenderOptions& options_;
    const std::string name_;
    const DiagramStyle style_;
    const Font font_;
    DagParams params_;
    const Colors colors_;
    const state::Model model_;

    std::vector<Frame> frames_{};
    std::vector<int> region_frame_{};     ///< per region, -1 = the open page
    std::vector<int> composite_frame_{};  ///< per composite state
    std::vector<FlowDir> directions_{};   ///< per frame

    std::vector<StyleProps> styles_{};        ///< per state
    std::vector<DagNodeSize> sizes_{};        ///< as drawn; the layout may be told more
    std::vector<std::vector<Label>> texts_{};
    std::vector<int> node_of_{};              ///< its node of the layout, -1 = composite
    std::vector<Label> transition_labels_{};
    std::vector<Port> ports_{};               ///< per transition
    std::vector<FrameTitle> titles_{};        ///< per composite state
    std::vector<Color> bodies_{};
    std::vector<PlacedNote> notes_{};

    DagGraph graph_{};
    DagResult layout_{};
    std::vector<std::vector<Point>> routes_{};  ///< per transition, as drawn
    std::vector<RectF> title_rects_{};
    Canvas canvas_{};
};

} // namespace

cplot::Scene build_state(const Document& source, const RenderOptions& options) {
    return Builder(source, options).build();
}

} // namespace cdiagram::detail
