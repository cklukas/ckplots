// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: what class and ER diagrams have in common besides their boxes.
// Both are graphs of boxes joined by relations, in frames that may lie in each
// other; a relation carries a text in its middle, a small text at either end
// and an end mark of its notation — UML's triangles, diamonds and rings, or
// the crow's feet of an ER diagram. A builder states the boxes, relations and
// frames; this lays them out, draws everything except the boxes, and says
// where each box goes.
//
// No end mark is filled with the colour of the page: the page is transparent,
// so that colour is unknown. A line stops where its mark begins instead.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "canvas.hpp"
#include "dag_layout.hpp"
#include "frame_title.hpp"
#include "frontmatter.hpp"
#include "label.hpp"
#include "style.hpp"
#include "styleprops.hpp"

namespace cdiagram::detail {

/// What stands at one end of a relation.
enum class EndMark {
    None,
    Arrow,          ///< association, dependency
    Triangle,       ///< inheritance, realization: hollow
    DiamondFilled,  ///< composition
    DiamondHollow,  ///< aggregation
    OnlyOne,        ///< two bars
    ZeroOrOne,      ///< a bar and a ring
    OneOrMore,      ///< a crow's foot and a bar
    ZeroOrMore,     ///< a crow's foot and a ring
};

struct BoxGraph {
    struct Box {
        std::string key;   ///< its name in the source, for RenderOptions::regions
        std::string kind{}; ///< DrawnRegion::object_kind
        DagNodeSize size{};
        int frame = -1;    ///< the innermost frame around it
        std::size_t line = 0;  ///< where the source has it
    };
    struct Relation {
        std::string key;  ///< as Box::key
        std::string kind{};
        DagEnd from{};
        DagEnd to{};
        EndMark from_mark = EndMark::None;
        EndMark to_mark = EndMark::None;
        std::optional<cplot::DashPattern> dash{};
        Label label{};       ///< in the middle
        Label from_label{};  ///< beside the ends
        Label to_label{};
        std::size_t line = 0;  ///< where the source has it
    };
    struct Frame {
        std::string key;
        int parent = -1;  ///< an earlier frame, or -1
        FrameTitle title{};
        StyleProps style{};
        std::optional<FlowDir> dir{};
        std::size_t line = 0;
    };

    std::vector<Box> boxes;
    std::vector<Relation> relations;
    std::vector<Frame> frames;
};

/// Spacing of the whole drawing, in px.
struct BoxGraphStyle {
    FlowDir dir = FlowDir::Down;
    double margin = 24.0;  ///< around the diagram
    double node_sep = 36.0;
    double rank_sep = 60.0;
};

/// The laid-out graph. Constructing it draws the frames and the relations into
/// `canvas`; the caller then draws every box into the rectangle box(i) names.
class BoxGraphDrawing {
public:
    BoxGraphDrawing(BoxGraph graph, const BoxGraphStyle& style, const RenderOptions& options,
                    std::string_view type);

    Canvas canvas;
    RectF box(std::size_t i) const;

private:
    void size_frames(DagGraph& dag, FlowDir dir) const;
    void lay_out(DagGraph& dag, const DagParams& params);
    void draw_frames();
    void draw_relation(std::size_t k);

    BoxGraph graph_;
    const RenderOptions& options_;
    std::string_view type_;
    DiagramStyle colors_;
    double margin_ = 0.0;
    DagResult layout_;
    std::vector<std::vector<Point>> routes_;
};

/// config.<section>.<key> as a distance in px, 0 included: `fallback` when the
/// key is absent, or no distance and reported.
double spacing(const FrontMatter& matter, std::string_view key, double fallback,
               const RenderOptions& options, std::string_view type);

/// The words of `direction`; nothing for anything else.
std::optional<FlowDir> parse_direction(std::string_view word);

/// The font of an element with a style: `usual`, with the author's size, weight
/// and slant where he gives them.
Font styled_font(const StyleProps& style, Font usual);

/// Text for a box the author may have coloured: the author's own colour, else
/// one that can be read on the author's fill, else `usual`.
Color text_color(const StyleProps& style, Color usual, const DiagramStyle& colors);

} // namespace cdiagram::detail
