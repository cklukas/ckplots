// ckplots — the registry behind extension diagram types (internal)
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "cdiagram/diagram.hpp"
#include "cdiagram/render.hpp"

namespace cdiagram::detail {

/// The built-in catalogue, in presentation order (catalogue.cpp).
const std::vector<CatalogEntry>& builtin_catalogue();

/// The extension type whose keyword or alias is `token`, else Unknown.
DiagramType extension_type_for(const std::string& token);

/// Refuse `options.extension_options` when they are not for `type`: options
/// for a built-in type (which takes none), or options of a type other than
/// the one the extension declares (DiagramExtension::options_type). The
/// message names the diagram type the options were made for, when one
/// declares them.
void check_extension_options(DiagramType type, const RenderOptions& options);

} // namespace cdiagram::detail
