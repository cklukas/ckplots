// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: a sequence diagram as its statements say it, before any layout.
// sequence_parse.cpp reads it, sequence.cpp lays it out and draws it;
// zenuml.cpp reads another language into the same model.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include <cplot/scene.hpp>

#include "cdiagram/render.hpp"
#include "frontmatter.hpp"
#include "links.hpp"
#include "source.hpp"
#include "style.hpp"

namespace cdiagram::detail::sequence {

/// A text of the diagram: its source, to be read with parse_label, and
/// whether `wrap:` or `nowrap:` stood in front of it.
struct Text {
    std::string source{};
    std::optional<bool> wrap{};
    std::size_t line = 0;
    std::string remark{}; ///< source text as well: a comment, shown over it in italics
};

/// The picture a participant stands under.
enum class ActorKind {
    Box,
    Person,
    Boundary,
    Control,
    Entity,
    Database,
    Collections,
    Queue,
    Outside, ///< whoever calls in from outside: no head and no lifeline
};

struct Participant {
    std::string id;
    Text label;
    ActorKind kind = ActorKind::Box;
};

/// What a message's line ends in, at either end.
enum class Head {
    None,
    Filled,     ///< a triangle: ->>
    Open,       ///< two strokes: -)
    Cross,      ///< -x
    TopHalf,    ///< the upper half of the triangle: -|\ .
    BottomHalf, ///< -|/
    TopStick,   ///< the upper stroke alone: -\\ .
    BottomStick ///< -//
};

struct Arrow {
    Head start = Head::None;
    Head end = Head::None;
    bool dashed = false;
};

enum class NotePlace { LeftOf, RightOf, Over };

enum class StepKind {
    Message,
    Note,
    BlockStart,
    BlockDivider,
    BlockEnd,
    Activate,
    Deactivate,
    Create,  ///< the next message brings `actor` into being
    Destroy, ///< the next message is the last of `actor`
};

enum class BlockType { Alt, Opt, Loop, Par, Critical, Break, Try, Band }; // Band = `rect <colour>`

/// One statement that takes its place on the way from top to bottom.
struct Step {
    StepKind kind = StepKind::Message;
    std::size_t line = 0; ///< in the source
    Text text;            ///< of a message, a note, a block or its divider

    // Message
    std::size_t from = 0;
    std::size_t to = 0;
    Arrow arrow;
    bool activates = false;    ///< `+`: the receiver is active from here on
    bool deactivates = false;  ///< `-`: the sender no longer is
    bool central_from = false; ///< `()` at the sender's lifeline
    bool central_to = false;   ///< `()` at the receiver's
    std::string number;        ///< its number, when messages are numbered

    // Note: the first and last participant it spans
    NotePlace place = NotePlace::Over;
    std::size_t first = 0;
    std::size_t last = 0;

    // Block
    BlockType block = BlockType::Alt;
    std::optional<Color> color; ///< of a band

    // Activate, Deactivate, Create, Destroy
    std::size_t actor = 0;
};

/// `box <colour> <name> … end`: participants that belong together.
struct Group {
    std::optional<Color> fill;
    Text label;
    std::size_t first = 0;
    std::size_t last = 0;
    bool has_members = false;
};

struct Model {
    std::vector<Participant> participants;
    std::vector<Step> steps;
    std::vector<Group> groups;
    LinkTable links; ///< participant id → its hyperlink
};

/// Read the statements. Whatever is wrong in one of them is reported and
/// costs that statement only; a source that names no participant at all is
/// an error. `numbered` numbers the messages without an `autonumber`.
Model parse(const Document& source, const RenderOptions& options, bool numbered);

/// Lay `model` out and draw it. `matter` holds the settings of the type that
/// was read, `type` is its name in messages.
cplot::Scene draw(Model model, const FrontMatter& matter, const RenderOptions& options,
                  const char* type);

} // namespace cdiagram::detail::sequence
