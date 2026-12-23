// ckplots cdiagram — what a flowchart says
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: the model a flowchart source is read into, and the parser that
// reads it. The parser knows the grammar and nothing about drawing; the
// builder (flowchart.cpp) knows drawing and never looks at source text, except
// through parse_label for the text of a label.
//
// The grammar is Mermaid's. In short, a statement is one of
//
//     A[Text] --> B & C -- label --> D@{ shape: doc, label: "…" }:::name
//     subgraph id [Title]  …  end        direction LR
//     classDef a,b fill:#eee             class A,B a
//     style A stroke:#333                linkStyle 0,2 stroke:red
//     click A href "https://…" "tip"     e1@{ curve: linear }
//
// Whatever is left over in a statement is reported with its line, so that no
// part of a source disappears without a word.
#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "dag_layout.hpp"
#include "flow_shapes.hpp"
#include "links.hpp"
#include "source.hpp"
#include "styleprops.hpp"

namespace cdiagram::detail::flow {

struct Node {
    std::string id;
    std::string text; ///< source text of its label; the id when it has none
    Shape shape = Shape::Rect;
    std::size_t line = 0;
    int cluster = -1; ///< innermost subgraph, -1 for none
    bool titled = false; ///< the source gives it a text
    std::optional<Picture> picture{};
};

enum class Stroke { Normal, Thick, Dotted, Invisible };
enum class Marker { None, Arrow, Circle, Cross };

/// What a link says once for all the edges it makes: `a & b --> c & d` is one
/// link and four edges. Copied into each of them, a text of 20 KB would be 80 MB.
struct LinkWords {
    std::string id;   ///< `e1@-->`, empty for most
    std::string text; ///< source text of its label
    std::size_t line = 0;
};

struct Edge {
    std::size_t words = 0; ///< in Model::link_words
    DagEnd from{};
    DagEnd to{};
    Stroke stroke = Stroke::Normal;
    Marker start = Marker::None;
    Marker end = Marker::None;
    int length = 1; ///< ranks it spans: one more for every extra dash
    std::optional<DagCurve> curve{};
    StyleProps style{};
};

struct Cluster {
    std::string id;
    std::string text; ///< source text of its title
    std::size_t line = 0;
    int parent = -1;
    std::optional<FlowDir> dir{};
};

struct Model {
    FlowDir dir = FlowDir::Down;
    std::vector<Node> nodes{};
    std::vector<LinkWords> link_words{}; ///< in the order of the source
    std::vector<Edge> edges{};
    std::vector<Cluster> clusters{}; ///< every one has members; parents first
    StyleSheet sheet{};              ///< by node, subgraph and edge id
    std::map<std::string, LinkDirectivePtr> links{};  ///< by node and subgraph id
};

/// Read the statements of a flowchart. Throws cdiagram::Error for a node whose bracket
/// or whose properties are never closed; everything else that cannot be read is reported.
Model parse(const Document& document, const RenderOptions& options);

/// The curve Mermaid calls `name`, or nothing when it has none of that name.
/// All its smooth curves are drawn alike, rounded: the layout already keeps an
/// edge clear of everything, which the differences between them are about.
std::optional<DagCurve> curve_by_name(std::string_view name);

} // namespace cdiagram::detail::flow
