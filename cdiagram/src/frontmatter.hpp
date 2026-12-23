// ckplots cdiagram — Mermaid front-matter configuration
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Mermaid's official front-matter surface is exactly three top-level
// keys: `title`, `displayMode` (a gantt-only legacy alias), and `config`
// — a per-diagram override of the render configuration, which a
// `%%{init: …}%%` directive can also give. The Document has parsed and
// merged both; this helper offers typed lookups into the diagram's
// `config.<section>` block. Wrong-typed values are diagnosed and ignored:
// front matter never breaks a diagram, exactly as in Mermaid. Every value
// looked up here counts as used; what is left over is reported after the
// diagram is built (Document::report_unused_config).
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <cworks/yaml.hpp>

#include "cdiagram/render.hpp"
#include "source.hpp"

namespace cdiagram::detail {

/// The largest size and distance a diagram may be told, and the largest
/// canvas and width of a text, in pixels. More is a typing error: it would make
/// a picture that nobody can open, and beyond the range of the coordinates none.
inline constexpr double kLargestLength = 10000.0;
inline constexpr double kLargestCanvas = 100000.0;

class FrontMatter {
public:
    /// `config_section` names the diagram's block under `config:` (e.g.
    /// "sankey", "xyChart"). The document must outlive this view.
    FrontMatter(const Document& document, const RenderOptions& options,
                std::string_view config_section);

    /// The top-level `displayMode:` (empty when absent).
    const std::string& display_mode() const { return display_mode_; }
    /// The top-level `link:` — a whole-diagram hyperlink (a cworks extension
    /// over Mermaid's front matter). Empty when absent.
    const std::string& link() const { return link_; }
    /// The optional `linkTarget:` for `link` (e.g. `_blank`). Empty when absent.
    const std::string& link_target() const { return link_target_; }

    /// config.<section>.<key> as text / number / boolean. A dotted key
    /// names an entry of a nested block (`xAxis.scale`). Absent keys
    /// return nullopt silently (Mermaid ignores unknown keys the same
    /// way); present keys of the wrong shape are diagnosed and skipped.
    std::optional<std::string> text(std::string_view key) const;
    std::optional<double> number(std::string_view key) const;
    std::optional<bool> boolean(std::string_view key) const;
    /// The block at config.<section>.<key>, for keys the author names (a
    /// colour per node); null when it is absent or no block.
    const cworks::YamlNode* map(std::string_view key) const;

    /// The same for a key that stands directly under `config:` and applies to
    /// every diagram type (`wrap`, `markdownAutoWrap`).
    std::optional<bool> shared_boolean(std::string_view key) const;
    std::optional<double> shared_number(std::string_view key) const;

    /// config.<section>.<key> as a width text wraps at, in pixels: `fallback`
    /// when the key is absent or not a positive number.
    double wrap_width(std::string_view key, double fallback) const;

    /// config.<section>.<key> as the size of something in the picture or the
    /// distance between two things, in pixels: nothing when the key is absent,
    /// or, with a message, when no picture can have it.
    std::optional<double> length(std::string_view key) const;

    /// config.<section>.<key> as a canvas dimension in pixels: `fallback`
    /// when the key is absent, non-numeric, or too small to lay out.
    double dimension(std::string_view key, double fallback) const;

private:
    const cworks::YamlNode* entry(std::string_view key) const;
    const cworks::YamlNode* shared_entry(std::string_view key) const;
    std::optional<std::string> text_of(const cworks::YamlNode* node, std::string_view key) const;
    std::optional<double> number_of(const cworks::YamlNode* node, std::string_view key) const;
    std::optional<bool> boolean_of(const cworks::YamlNode* node, std::string_view key) const;

    const Document* document_ = nullptr;
    std::string display_mode_;
    std::string link_;
    std::string link_target_;
    std::string section_;
    const RenderOptions* options_ = nullptr;
};

} // namespace cdiagram::detail
