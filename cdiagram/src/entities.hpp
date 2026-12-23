// ckplots cdiagram — character references in label text
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: Mermaid text writes a character it cannot hold as itself — a
// quote, a semicolon, a symbol — as an entity, in HTML's spelling (`&quot;`,
// `&#59;`, `&#x3B;`) or in Mermaid's own, which begins with `#` (`#quot;`,
// `#59;`). Two places need to know where one stands: the label text that
// decodes it, and the statement splitter, for which the `;` that ends an
// entity does not end a statement.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cdiagram::detail {

/// The character HTML calls `name` ("quot", "hearts"), if it has that name.
std::optional<char32_t> named_entity(std::string_view name);

/// The length of what is written like an entity at `at` — `&` or `#`, a name
/// or a number, `;` — or 0 when nothing there is. The name need not exist.
std::size_t entity_length(std::string_view text, std::size_t at);

/// The character the entity at `at` stands for, and its `length`. Nothing
/// when there is no entity or its name is unknown. A number no text may hold
/// (a surrogate, a control character) gives U+FFFD, a line end a space.
std::optional<char32_t> read_entity(std::string_view text, std::size_t at, std::size_t& length);

/// Append `code`, a Unicode scalar value, in UTF-8.
void append_utf8(std::string& out, char32_t code);

} // namespace cdiagram::detail
