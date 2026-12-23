// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: what an entity-relationship diagram says, between its parser
// (er_parse.cpp) and its drawing (er.cpp). Texts are kept as the author wrote
// them; the drawing reads them with parse_label.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "box_graph.hpp"
#include "dag_layout.hpp"
#include "links.hpp"
#include "source.hpp"
#include "styleprops.hpp"

namespace cdiagram::detail::er {

struct Attribute {
    std::string type;
    std::string name;
    std::string keys;     ///< `PK`, `FK`, `UK`, or several as `PK, FK`
    std::string comment;  ///< without its quotes
    std::size_t line = 0;
};

struct Entity {
    std::string name;                     ///< what relations call it
    std::optional<std::string> alias{};   ///< the text shown in its place
    bool quoted = false;                  ///< the name is a text in quotes, which is Markdown
    std::vector<Attribute> attributes{};
    int group = -1;  ///< the subgraph it stands in
    std::size_t line = 0;
};

struct Relation {
    DagEnd from{}, to{};  ///< an entity, or a subgraph as the layout's cluster
    EndMark from_mark = EndMark::OnlyOne;
    EndMark to_mark = EndMark::OnlyOne;
    bool identifying = true;  ///< a solid line, else a dashed one
    std::string label{};
    std::size_t line = 0;
};

struct Subgraph {
    std::string id;
    std::string title;
    int parent = -1;
    std::optional<FlowDir> dir{};
    std::size_t line = 0;
};

struct Model {
    std::optional<FlowDir> dir{};
    std::vector<Entity> entities;
    std::vector<Relation> relations;
    std::vector<Subgraph> groups;
    StyleSheet styles;        ///< by entity name
    StyleSheet group_styles;  ///< by subgraph id
    LinkTable links;          ///< by entity name
};

Model parse(const Document& document, const RenderOptions& options);

} // namespace cdiagram::detail::er
