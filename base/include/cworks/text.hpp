// ckplots base — shared utilities
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace cworks {

/// Strict Unicode scalar UTF-8 validation: rejects overlong sequences,
/// surrogates, truncated sequences, and code points above U+10FFFF.
bool valid_utf8(std::string_view text) noexcept;

/// `text` with everything an XML 1.0 document cannot hold replaced by U+FFFD:
/// control characters other than tab, line feed and carriage return, the
/// noncharacters U+FFFE and U+FFFF, and each maximal invalid part of malformed
/// UTF-8. One such byte makes a whole SVG file unreadable, so the SVG writer
/// passes all text through this. `replaced`, when given, receives how many
/// replacements were made; text that is already safe comes back unchanged.
std::string xml_safe_text(std::string_view text, std::size_t* replaced = nullptr);

/// Suggestion helper for error messages ("did you mean ...?").
/// Returns the entry of `candidates` closest to `needle` by edit
/// distance, or an empty string when nothing is reasonably close
/// (distance greater than max(2, |needle|/3)). Equally close entries
/// are ranked by the length of the prefix they share with `needle`
/// (`sn` suggests `sin` over `ln`), then by their order in
/// `candidates`.
std::string closest_match(const std::string& needle,
                          const std::vector<std::string>& candidates);

/// `names` joined with `separator` ("a, b, c" by default) — how a refusal
/// lists the legal spellings.
std::string joined(const std::vector<std::string>& names, std::string_view separator = ", ");

/// Trim ASCII whitespace (space, tab, CR) from both ends.
std::string trim(const std::string& text);

/// Number of Unicode code points in UTF-8 `text` (continuation bytes
/// are not counted; malformed sequences count their lead bytes) —
/// the user-facing notion of text length (layout and length rules).
std::size_t code_points(std::string_view text);

/// Strip control bytes so untrusted text is safe to print to a terminal.
/// Drops every C0 control byte (0x00–0x1F) and DEL (0x7F) — which removes
/// the ESC that introduces every CSI/OSC/DCS escape sequence (window-title
/// spoofing, OSC-52 clipboard writes, cursor moves) as well as CR/BS/BEL/NUL
/// that corrupt a line. Printable ASCII and all UTF-8 multibyte bytes
/// (>= 0x80) pass through unchanged. Note this also removes TAB and newline:
/// it is meant for single-line, terminal-bound cells (e.g. the `--to pretty`
/// table), where an embedded newline or tab would break the layout anyway.
/// Deterministic and locale-free.
std::string sanitize_terminal(std::string_view text);

/// Percent-encode a URL query-component value (RFC 3986). The unreserved
/// set `A-Z a-z 0-9 - . _ ~` passes through; every other byte becomes
/// `%HH` (uppercase hex). A space becomes `%20`, not `+`. Use it for a
/// query-string parameter value; a path-segment value that must keep `/`
/// should not be encoded. Deterministic and locale-free.
std::string percent_encode(std::string_view value);

/// A two-line excerpt of `source` with a caret under the code point at byte
/// `offset`, ready to append to a message:
///
///     \n  F+F--@F+F
///       \n       ^
///
/// Only the line containing `offset` is shown. A long line is windowed
/// around the caret to 72 code points, with a horizontal-ellipsis marker on
/// each truncated side — successors run to hundreds of symbols and a
/// wrapped terminal line hides the very column the caret is for. Columns
/// are counted in code points, not bytes, so the caret lands under the
/// character the author typed. An `offset` at or past the end of `source`
/// points just past the last character; an empty `source` yields an empty
/// string.
std::string source_caret(std::string_view source, std::size_t offset);

/// " — did you mean 'nearest'?", or an empty string when no candidate is
/// close enough (cworks::closest_match decides). Appending the result
/// unconditionally is therefore correct, which is the point: a call site
/// never has to branch to keep a message grammatical.
std::string did_you_mean(const std::string& needle, const std::vector<std::string>& candidates);

} // namespace cworks
