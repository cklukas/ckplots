// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: what a class diagram says, between its parser (class_parse.cpp)
// and its drawing (class.cpp). Texts are kept as the author wrote them unless
// a comment says otherwise; the drawing reads them with parse_label.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "box_graph.hpp"
#include "dag_layout.hpp"
#include "links.hpp"
#include "source.hpp"
#include "styleprops.hpp"

namespace cdiagram::detail::uml {

/// An attribute or a method: its line in the box, visibility mark included,
/// with `~T~` already written as `&lt;T&gt;`.
struct Member {
    std::string text;
    bool is_static = false;
    bool is_abstract = false;
    std::size_t line = 0;
};

struct Class {
    std::string name;     ///< what relations call it
    std::string generic;  ///< between its outer tildes, as written
    std::optional<std::string> label{};
    std::vector<std::string> annotations{};  ///< without `<<` and `>>`
    std::vector<Member> attributes{};
    std::vector<Member> methods{};
    int space = -1;  ///< its namespace
    std::size_t line = 0;
    std::size_t mentions = 0;
};

/// The ring of a lollipop. Every `()--` makes one of its own, so the same
/// interface can hang on several classes without joining them.
struct Interface {
    std::string name;
    bool is_from = false;  ///< which end of its relation it is
    int space = -1;
    std::size_t line = 0;
};

struct End {
    bool is_interface = false;
    std::size_t index = 0;
};

struct Relation {
    End from{}, to{};
    EndMark from_mark = EndMark::None;
    EndMark to_mark = EndMark::None;
    bool dashed = false;
    std::string label{};
    std::string from_label{};  ///< cardinality or role at that end
    std::string to_label{};
    std::size_t line = 0;
};

struct Note {
    std::string text;
    int target = -1;  ///< the class it is about, -1 = the diagram
    int space = -1;
    std::size_t line = 0;
};

struct Namespace {
    std::string path;   ///< the names of all around it and its own, with dots
    std::string name;   ///< what its frame is called without a label
    std::optional<std::string> label{};
    int parent = -1;    ///< an earlier one
    std::size_t line = 0;
};

struct Model {
    FlowDir dir = FlowDir::Down;
    std::vector<Class> classes;
    std::vector<Interface> interfaces;
    std::vector<Relation> relations;
    std::vector<Note> notes;
    std::vector<Namespace> spaces;
    StyleSheet styles;        ///< by class name
    StyleSheet space_styles;  ///< by namespace path
    LinkTable links;          ///< by class name
};

/// Read the statements of `document`. `nested` is Mermaid's
/// `hierarchicalNamespaces`: whether a dot in the name of a namespace, or one
/// namespace inside another, puts a frame into a frame.
Model parse(const Document& document, const RenderOptions& options, bool nested);

/// `text` with the tildes of generic types as angle brackets: `List~List~int~~`
/// becomes `List<List<int>>`, with `open` and `close` for the brackets. A tilde
/// that encloses nothing stays one.
std::string with_generics(std::string_view text, std::string_view open, std::string_view close);

/// Read one member as it stands in a class body; `is_method` tells which of
/// the two compartments it belongs to.
Member parse_member(std::string_view text, std::size_t line, bool& is_method);

} // namespace cdiagram::detail::uml
