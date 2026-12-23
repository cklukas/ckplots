// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: the non-fatal diagnostics channel. The design rules forbids
// silently coercing or dropping input, so a parser that meets a construct
// it recognises but does not render (an interaction directive, a diagram-
// level control it flattens) must SAY SO rather than skip in silence.
//
// A cdiagram::Error (an exception) is still the right tool for input that
// cannot be laid out at all; these helpers are for the recoverable case —
// the diagram renders, but one line was ignored, and `check()` (the
// surface a `check` command calls) reports it. render() only records when a
// sink is attached (RenderOptions::diagnostics), so the normal render
// path pays nothing and stays allocation-free.
//
// cworks::Diagnostic carries only {severity, message}, so the source line
// is a string convention — "<type> (line N): <what>" — exactly matching
// the shape the throwing paths already use, so a message reads the same
// whether it arrived as an error or a diagnostic.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <cworks/limits.hpp>
#include <cworks/text.hpp>

#include "cdiagram/render.hpp"

namespace cdiagram::detail {

/// "<type> (line N): <what>" — the library's line-anchored message shape.
inline std::string at_line(std::string_view type, std::size_t line, std::string_view what) {
    return std::string(type) + " (line " + std::to_string(line) + "): " +
           std::string(what);
}

/// Append a diagnostic to the render sink, if one is attached. A no-op on
/// the normal render path (options.diagnostics == nullptr).
inline void diagnose(const RenderOptions& options, cworks::Diagnostic::Severity severity,
                     std::string message) {
    if (options.diagnostics)
        options.diagnostics->push_back({severity, std::move(message)});
}

/// Record that `keyword` on `line` is recognised Mermaid but not rendered
/// by this engine. `note` explains what happened ("interactions are not
/// rendered"); the diagram still lays out without it. Warning severity —
/// the output is usable but incomplete.
inline void diagnose_unsupported(const RenderOptions& options, std::string_view type,
                                 std::size_t line, std::string_view keyword,
                                 std::string_view note) {
    if (!options.diagnostics) return;
    std::string what = "'";
    what += keyword;
    what += "' is not supported and was ignored";
    if (!note.empty()) {
        what += " (";
        what += note;
        what += ")";
    }
    diagnose(options, cworks::Diagnostic::Severity::Warning, at_line(type, line, what));
}

/// `text` for a message: its first line, shortened to what a reader needs to
/// find it, never inside a character.
inline std::string excerpt(const std::string& text) {
    constexpr std::size_t kLongest = 60;
    const std::size_t line = text.find('\n');
    std::size_t end = line == std::string::npos ? text.size() : line;
    if (end > kLongest) {
        end = kLongest;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U) --end;
    }
    return end == text.size() ? text : text.substr(0, end) + "…";
}

/// Record a statement the parser could not classify at all. `statement` is
/// its text or its first word; when that word is a near-miss of a known
/// keyword the message says so. Warning severity: the statement was skipped,
/// the rest of the diagram still renders.
inline void diagnose_unrecognized(const RenderOptions& options, std::string_view type,
                                  std::size_t line, const std::string& statement,
                                  const std::vector<std::string>& known) {
    if (!options.diagnostics) return;
    std::string what = "unrecognized statement '";
    what += excerpt(statement);
    what += "'";
    const std::string suggestion =
        cworks::closest_match(statement.substr(0, statement.find_first_of(" \t\n:")), known);
    if (!suggestion.empty()) {
        what += " — did you mean '";
        what += suggestion;
        what += "'?";
    }
    what += " (ignored)";
    diagnose(options, cworks::Diagnostic::Severity::Warning, at_line(type, line, what));
}

/// Statements that set one thing for the whole diagram, such as `title`. The
/// last one counts, as in Mermaid; when one of them is written twice, the
/// author is told, because the text of the first is gone from the picture.
class OncePerDiagram {
public:
    void operator()(const RenderOptions& options, std::string_view type, std::size_t line,
                    std::string_view keyword) {
        const auto [at, first] = lines_.emplace(std::string(keyword), line);
        if (first) return;
        diagnose(options, cworks::Diagnostic::Severity::Warning,
                 at_line(type, line,
                         "'" + at->first + "' stands in line " + std::to_string(at->second) +
                             " already; where the two differ, this one counts"));
        at->second = line;
    }

private:
    std::map<std::string, std::size_t, std::less<>> lines_;
};

} // namespace cdiagram::detail
