// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: what a state diagram says, before anything is measured or drawn.
// state_parser.cpp fills it from the statements, state.cpp draws it.
//
// The model is a tree. The diagram, and every composite state, consists of one
// region or of several concurrent ones, and every state stands in exactly one
// region. `[*]` is no state of its own name: each region has a start and an
// end, made when a transition first needs them.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "cdiagram/render.hpp"
#include "dag_layout.hpp"
#include "links.hpp"
#include "source.hpp"
#include "styleprops.hpp"

namespace cdiagram::detail::state {

/// A text as the source has it, to be read with parse_label.
struct Text {
    std::string source{};
    /// Written `state "…" as id`: the quotes belong to the notation, and what
    /// is in them may be Markdown.
    bool quoted = false;
    std::size_t line = 0;
};

enum class Kind {
    Plain,
    Start,  ///< `[*]` where a transition comes from
    End,    ///< `[*]` where one goes to
    Fork,
    Join,
    Choice,
};

enum class Side { Left, Right };

struct Note {
    Side side = Side::Right;
    Text text{};
};

struct State {
    std::string id{};  ///< empty for a start or an end
    Kind kind = Kind::Plain;
    /// Its descriptions in the order they were given; the state shows its id
    /// when it has none.
    std::vector<Text> texts{};
    std::vector<Note> notes{};
    int region = 0;      ///< the region it stands in
    int composite = -1;  ///< the composite state it is, -1 for a simple one
    std::size_t line = 0;
};

/// A `direction` statement.
struct Direction {
    FlowDir dir = FlowDir::Down;
    std::size_t line = 0;
};

struct Region {
    int composite = -1;  ///< whose region it is, -1 for the diagram's own
    /// Its own direction. Only a region beside others has one; that of a
    /// single region is the direction of its composite state.
    std::optional<Direction> direction{};
    std::size_t line = 0;  ///< of the `--` or the `{` it begins with
};

/// A state with states inside.
struct Composite {
    int state = 0;
    std::vector<int> regions{};  ///< those that hold a state, in source order
    std::optional<Direction> direction{};
    std::size_t line = 0;        ///< where its block opens
};

struct Transition {
    int from = 0;
    int to = 0;
    std::optional<Text> label{};
    std::size_t line = 0;
};

/// `note "text" as N1`: a note that belongs to no state.
struct LooseNote {
    Text text{};
    int region = 0;
};

struct Model {
    FlowDir dir = FlowDir::Down;
    std::vector<State> states{};
    std::vector<Region> regions{};
    std::vector<int> top{};               ///< the regions of the diagram that hold a state
    std::vector<Composite> composites{};  ///< an outer one before those inside it
    std::vector<Transition> transitions{};
    std::vector<LooseNote> loose_notes{};
    StyleSheet sheet{};  ///< classDef, class, `:::` and style, by state id
    LinkTable links{};   ///< click, by state id
};

/// Read the statements of `document`. Everything that is not understood or has
/// no effect is reported to `options` with its line. Throws cdiagram::Error
/// when the diagram has no state at all, or more than can be laid out.
Model parse(const Document& document, const RenderOptions& options);

} // namespace cdiagram::detail::state
