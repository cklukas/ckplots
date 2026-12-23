// ckplots cdiagram — Diagram Renderer
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: what every diagram source has in common, read once before any
// parser sees it. A Mermaid source is more than its statements: it may begin
// with YAML front matter, hold `%%` comments and `%%{init: …}%%` directives,
// and say `title`, `accTitle` and `accDescr` in any diagram. A parser that has
// to know all of this forgets some of it and then draws a box called
// "accTitle". So `Document` takes these parts out, and what a parser gets are
// the statements of its own grammar and nothing else.
//
// The statements are already split the way the type's Mermaid grammar splits
// them: at line ends, at `;` where the grammar has it as a separator (never
// inside quotes, brackets or an entity such as `#59;`), and never at a line
// end inside a quoted text that runs over several lines.
//
// To walk them, use for_each_statement: it reports every statement no rule of
// the parser claimed, with its line number, so nothing is dropped in silence.
#pragma once

#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <cworks/yaml.hpp>

#include "cdiagram/diagram.hpp"
#include "cdiagram/render.hpp"
#include "diagnostics.hpp"

namespace cdiagram::detail {

/// One statement: its trimmed text, the 1-based number of the line it begins
/// on, and the column of its first character in that line (for an indented
/// line, its indentation). The text of a statement that runs over several
/// lines has a line feed where each line ends.
struct SourceLine {
    std::string text;
    std::size_t number = 0;
    std::size_t indent = 0;
};

/// The common parts of a source and the statements that remain.
class Document {
public:
    /// Read `source` as a diagram of `type`. Whatever is malformed in the
    /// common parts is reported to `options` and never fatal.
    Document(std::string_view source, DiagramType type, const RenderOptions& options);

    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    DiagramType type() const { return type_; }
    /// The type's name as messages use it ("flowchart", "gitGraph").
    const std::string& type_name() const { return name_; }

    /// The source as the author wrote it, with bytes no text may hold
    /// replaced. Line numbers and columns refer to this.
    const std::string& text() const { return text_; }
    /// The same text with comments, directives and the statements read here
    /// blanked out, every other byte in its place: for a parser that does not
    /// use statements().
    const std::string& body() const { return body_; }

    /// The statements of the diagram, the header (`flowchart TD`) first.
    const std::vector<SourceLine>& statements() const { return statements_; }

    /// The diagram's title: its `title` statement, else the front matter's.
    /// Source text, to be read with parse_label.
    const std::string& title() const { return title_; }
    /// `accTitle` and `accDescr`, for the document's accessible name and
    /// description; source text as well.
    const std::string& accessible_title() const { return acc_title_; }
    const std::string& accessible_description() const { return acc_description_; }

    /// The front matter as parsed, with the `config` of all directives merged
    /// into its `config`, later ones over earlier ones.
    const cworks::YamlNode& front_matter() const { return front_matter_; }

    /// Note that `node`, a part of front_matter(), was read. What nobody read
    /// has no effect, and report_unused_config says so.
    void mark_used(const cworks::YamlNode* node) const { used_.insert(node); }
    /// `node` is the section this diagram reads its own keys from: what is
    /// unknown in it is one of its keys, not the section.
    void mark_section(const cworks::YamlNode* node) const { sections_.insert(node); }
    void report_unused_config(const RenderOptions& options) const;

private:
    void read_front_matter(const std::string& block, const RenderOptions& options);
    void read_directive(const std::string& directive, std::size_t line,
                        const RenderOptions& options);

    DiagramType type_;
    std::string name_;
    std::string text_;
    std::string body_;
    std::vector<SourceLine> statements_;
    std::string title_;
    std::string acc_title_;
    std::string acc_description_;
    cworks::YamlNode front_matter_;
    mutable std::set<const cworks::YamlNode*> used_;
    mutable std::set<const cworks::YamlNode*> sections_;
};

/// The statements of `document` (its header first).
inline const std::vector<SourceLine>& significant_lines(const Document& document) {
    return document.statements();
}

/// The first word of the first statement: what names the diagram type. Reads
/// no further than it has to.
std::string leading_keyword(std::string_view source);

/// The raw text of a leading YAML front-matter block ("---" … "---"),
/// without the fence lines; empty when the source has no front matter. For
/// code that edits the block (placement.hpp); a builder reads Document.
std::string frontmatter(std::string_view source);

/// Walk every statement after the header. `rule` returns true when it knows
/// the statement and has dealt with it, and false otherwise; what it returns
/// false for is reported as an unrecognized statement, with the closest of
/// `known` as a suggestion. A parser written with this cannot drop a line
/// silently by forgetting to say so.
template <class Rule>
void for_each_statement(const Document& document, const RenderOptions& options,
                        const std::vector<std::string>& known, Rule&& rule) {
    const std::vector<SourceLine>& statements = document.statements();
    for (std::size_t i = 1; i < statements.size(); ++i) {
        const SourceLine& statement = statements[i];
        if (!rule(statement))
            diagnose_unrecognized(options, document.type_name(), statement.number,
                                  statement.text, known);
    }
}

/// Remove a single pair of surrounding double quotes if present, else
/// return the input unchanged.
std::string unquote(std::string_view text);

/// `text` with its ASCII letters in lower case, for keywords and values that
/// Mermaid reads in either.
std::string lowercase(std::string text);

/// Whether `line` is the word `word` alone or followed by white space.
bool starts_word(std::string_view line, std::string_view word);
/// The same without regard to the case of ASCII letters.
bool starts_word_ci(std::string_view line, std::string_view word);

/// Parse a strict decimal number (cworks rules). Returns false when the
/// whole string is not a number.
bool parse_number(std::string_view text, double& out);

/// Split `text` on literal "\n", "<br>", "<br/>" and "<br />" into
/// display lines (Mermaid's label line breaks). Never returns empty:
/// an empty input yields one empty line. Superseded by label.hpp, which also
/// reads entities, styles and Markdown.
std::vector<std::string> label_lines(std::string_view text);

} // namespace cdiagram::detail
