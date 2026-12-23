// ckplots cdiagram — shared Mermaid style-directive vocabulary
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The `style` / `classDef` / `class` / `:::` directives share one
// property vocabulary across every diagram type that supports them
// (flowchart, class, state, ER, requirement, block, quadrant). This
// module owns that vocabulary once: the CSS colour parser and the
// comma-separated `key:value` property-list parser. Builders keep their
// own statement grammar and apply the parsed properties to their model.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <cplot/color.hpp>
#include <cplot/scene.hpp>

#include "cdiagram/render.hpp"

namespace cdiagram::detail {

/// The widest line a style may ask for, in pixels. Beyond it a typing error.
inline constexpr double kWidestStroke = 100.0;

/// Parsed style properties (each optional so overlays merge last-wins).
struct StyleProps {
    std::optional<cplot::Color> fill;
    std::optional<cplot::Color> stroke;
    std::optional<cplot::Color> text;  ///< the CSS `color:` property
    std::optional<double> stroke_width;
    std::optional<cplot::DashPattern> dash;  ///< SVG stroke-dasharray
    // Only read where the vocabulary has them (StyleVocabulary::WithFont).
    std::optional<double> font_size;  ///< px
    std::optional<bool> bold;
    std::optional<bool> italic;
    /// Layer `o` on top of this (last-wins per property).
    void merge(const StyleProps& o) {
        if (o.fill) fill = o.fill;
        if (o.stroke) stroke = o.stroke;
        if (o.text) text = o.text;
        if (o.stroke_width) stroke_width = o.stroke_width;
        if (o.dash) dash = o.dash;
        if (o.font_size) font_size = o.font_size;
        if (o.bold) bold = o.bold;
        if (o.italic) italic = o.italic;
    }
};

/// Which properties a diagram type applies. A property outside its vocabulary
/// is reported, so a type asks for the font only if it sets text in it.
enum class StyleVocabulary {
    Shapes,    ///< fill / stroke / color / stroke-width / stroke-dasharray
    WithFont,  ///< and font-size / font-weight / font-style
};

/// Parse a comma-separated `key:value` style list. A comma inside a value is
/// written `\,`, as Mermaid has it (`stroke-dasharray: 5\,5`). Unparseable
/// values and unknown keys are reported as diagnostics (never silently
/// dropped) and skipped.
StyleProps parse_style_props(std::string_view text, const RenderOptions& options,
                             std::string_view what, std::size_t line,
                             StyleVocabulary vocabulary = StyleVocabulary::Shapes);

/// The style classes one statement gives. Every element the statement names
/// refers to the same list: a list of its own for each would take the number
/// of elements times the number of classes.
struct StyleClasses {
    std::vector<std::string> names;
    std::size_t line = 0;  ///< of the source, for the report of a class nobody defines
};
using StyleClassesPtr = std::shared_ptr<const StyleClasses>;

/// The classDef registry plus per-element assignments — one resolution
/// model for the `classDef` / `class` / `:::` / `style` directives, shared
/// by the id-keyed builders (class, state, ER, requirement, block; the
/// quadrant chart keeps its own point vocabulary and only shares the
/// colour parser). Resolution order matches Mermaid: the `default` class
/// first, then assigned classes in application order, then the direct
/// `style` override (last wins per property).
class StyleSheet {
public:
    void define(const std::string& name, const StyleProps& props);   ///< classDef
    void assign(const std::string& element, StyleClassesPtr classes); ///< class / :::
    /// The same for a single class, written on source line `line`.
    void assign(const std::string& element, std::string cls, std::size_t line = 0);
    void style(const std::string& element, const StyleProps& props); ///< style
    /// `with_default` is off for what the `default` class is not about: in a
    /// flowchart it styles nodes, neither links nor subgraphs.
    StyleProps resolve(const std::string& element, bool with_default = true) const;
    /// Report the classes that elements are given but no classDef defines:
    /// they change nothing, which the author should know.
    void report_undefined(const RenderOptions& options, std::string_view what) const;

private:
    std::map<std::string, StyleProps> defs_;
    const StyleProps& of_classes(const std::string& element,
                                 const std::vector<StyleClassesPtr>& given) const;

    std::map<std::string, std::vector<StyleClassesPtr>> classes_;
    std::map<std::string, std::size_t> class_lines_; ///< where each was first used
    StyleClassesPtr last_;  ///< the list class_lines_ was filled from last
    std::map<std::string, StyleProps> direct_;
    // What the classes of a list, and all those of an element, come to. Both
    // are worked out once, when they are asked for, and forgotten when a class
    // or an assignment is added.
    mutable std::map<const StyleClasses*, StyleProps> merged_lists_;
    mutable std::map<std::string, StyleProps> merged_;
};

/// Split a comma-separated list, trimming each entry (the id lists of
/// `classDef a,b` / `class x,y name` / `linkStyle 0,2`).
std::vector<std::string> split_commas(std::string_view text);

/// Where the names at the start of `text` end: at the first white space that
/// is not beside a comma (`a, b fill:#fff`), npos when nothing follows them.
std::size_t end_of_names(std::string_view text);

/// Split a style property list at commas OUTSIDE parentheses and not escaped
/// with a backslash, so `fill:rgb(1,2,3),stroke:#000` yields two entries. Entries are trimmed;
/// empties are dropped.
std::vector<std::string> split_style_entries(std::string_view text);

/// Parse one of the three shared styling statements when `line` is one:
///   classDef <name[,name]> k:v,...
///   <assign_keyword> <id[,id]> <class[,class]>   (either `class` or `cssClass`)
///   style <id[,id]> k:v,...
/// Records the result in `sheet` and returns true; returns false when the
/// line is none of these. Malformed statements are diagnosed and consumed
/// (returns true) — they must never fall through to a builder's node
/// grammar and fabricate elements.
bool parse_style_statement(const std::string& line, StyleSheet& sheet,
                           const RenderOptions& options, std::string_view what,
                           std::size_t number, const char* assign_keyword = "class",
                           StyleVocabulary vocabulary = StyleVocabulary::Shapes);

/// Give an element the classes of `Foo:::a:::b`: its name, and an annotation
/// for each class.
void assign_annotations(std::string_view token, StyleSheet& sheet, std::size_t line);

} // namespace cdiagram::detail
