// ckplots — diagram types a host adds to the built-in ones
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The built-in diagram types are the Mermaid-compatible set this library
// parses and lays out itself. An application with a notation of its own can
// add it as an extension type: it then classifies, appears in the catalogue
// and renders through cdiagram::render like any built-in type, so callers do
// not need a second code path for it.
//
// An extension names its DiagramType value itself, at or above
// DiagramType::FirstExtension, so that the host can use that value in its own
// switch statements as a constant. Register every extension once at start-up,
// before the catalogue or the renderer is used from other threads.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <typeindex>
#include <typeinfo>
#include <vector>

#include <cplot/scene.hpp>

#include "diagram.hpp"
#include "render.hpp"

namespace cdiagram {

struct DiagramExtension {
    /// The type's catalogue entry. `entry.type` must be at or above
    /// DiagramType::FirstExtension; `entry.keyword` is the keyword that
    /// classifies a source as this type.
    CatalogEntry entry;
    /// Further keywords that classify a source as this type.
    std::vector<std::string> aliases;
    /// Where the entry stands in the catalogue: right after the entry with
    /// this `name` (a slug of the same family), or at the end of its family
    /// when empty.
    std::string after;
    /// The type of RenderOptions::extension_options this diagram type reads,
    /// when it reads any. cdiagram::render refuses options of another type
    /// for it, and options of this type for every other diagram type, naming
    /// this type's keyword in the message. Leave it empty for a type that
    /// takes no options of its own.
    std::optional<std::type_index> options_type;
    /// Lays the source out. Called by cdiagram::render for sources of this
    /// type; errors are reported by throwing cdiagram::Error as built-in
    /// types do.
    std::function<cplot::Scene(std::string_view source, const RenderOptions& options)> render;
};

/// Add `extension`, or replace the extension registered for the same type.
/// Throws cdiagram::Error when the type is below FirstExtension, when it has
/// no keyword or no renderer, or when a keyword is taken by another type.
void register_diagram_type(DiagramExtension extension);

/// The extension registered for `type`, or nullptr.
const DiagramExtension* diagram_extension(DiagramType type);

} // namespace cdiagram
