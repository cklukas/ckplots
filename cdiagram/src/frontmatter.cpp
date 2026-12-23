// ckplots cdiagram — Mermaid front-matter configuration
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT

#include "frontmatter.hpp"

#include <cmath>

#include <cworks/format.hpp>

#include "diagnostics.hpp"
#include "source.hpp"

namespace cdiagram::detail {

FrontMatter::FrontMatter(const Document& document, const RenderOptions& options,
                         std::string_view config_section)
    : document_(&document), section_(config_section), options_(&options) {
    const cworks::YamlNode& root = document.front_matter();
    const auto scalar = [&](const char* key) {
        const cworks::YamlNode* node = root.find(key);
        return node != nullptr && node->is_scalar() ? node->scalar : std::string();
    };
    display_mode_ = scalar("displayMode");
    link_ = scalar("link");
    link_target_ = scalar("linkTarget");
}

const cworks::YamlNode* FrontMatter::entry(std::string_view key) const {
    const cworks::YamlNode* config = document_->front_matter().find("config");
    const cworks::YamlNode* node = config ? config->find(section_) : nullptr;
    if (node != nullptr) document_->mark_section(node);
    // A dotted key walks nested blocks: `xAxis.scale` is the `scale` entry
    // of the `xAxis:` block. Mermaid's own keys never contain a dot.
    while (node != nullptr) {
        const std::size_t dot = key.find('.');
        node = node->find(std::string(key.substr(0, dot)));
        if (dot == std::string_view::npos) break;
        key.remove_prefix(dot + 1);
    }
    if (node != nullptr) document_->mark_used(node);
    return node;
}

const cworks::YamlNode* FrontMatter::shared_entry(std::string_view key) const {
    const cworks::YamlNode* config = document_->front_matter().find("config");
    const cworks::YamlNode* node = config ? config->find(std::string(key)) : nullptr;
    if (node != nullptr) document_->mark_used(node);
    return node;
}

std::optional<std::string> FrontMatter::text_of(const cworks::YamlNode* node,
                                                std::string_view key) const {
    if (node == nullptr) return std::nullopt;
    if (node->type != cworks::YamlNode::Type::Scalar) {
        diagnose_unsupported(*options_, section_, 1, key, "expects a single value");
        return std::nullopt;
    }
    return node->scalar;
}

std::optional<double> FrontMatter::number_of(const cworks::YamlNode* node,
                                             std::string_view key) const {
    const std::optional<std::string> value = text_of(node, key);
    if (!value) return std::nullopt;
    double parsed = 0.0;
    if (!parse_number(*value, parsed) || !std::isfinite(parsed)) {
        diagnose_unsupported(*options_, section_, 1, key,
                             "expects a number, got '" + excerpt(*value) + "'");
        return std::nullopt;
    }
    return parsed;
}

std::optional<bool> FrontMatter::boolean_of(const cworks::YamlNode* node,
                                            std::string_view key) const {
    const std::optional<std::string> value = text_of(node, key);
    if (!value) return std::nullopt;
    if (*value == "true") return true;
    if (*value == "false") return false;
    diagnose_unsupported(*options_, section_, 1, key,
                         "expects true or false, got '" + *value + "'");
    return std::nullopt;
}

std::optional<std::string> FrontMatter::text(std::string_view key) const {
    return text_of(entry(key), key);
}

std::optional<double> FrontMatter::number(std::string_view key) const {
    return number_of(entry(key), key);
}

std::optional<bool> FrontMatter::boolean(std::string_view key) const {
    return boolean_of(entry(key), key);
}

const cworks::YamlNode* FrontMatter::map(std::string_view key) const {
    const cworks::YamlNode* node = entry(key);
    if (node == nullptr || node->is_map()) return node;
    diagnose_unsupported(*options_, section_, 1, key, "expects a block of keys and values");
    return nullptr;
}

std::optional<bool> FrontMatter::shared_boolean(std::string_view key) const {
    return boolean_of(shared_entry(key), key);
}

std::optional<double> FrontMatter::shared_number(std::string_view key) const {
    return number_of(shared_entry(key), key);
}

double FrontMatter::wrap_width(std::string_view key, double fallback) const {
    const std::optional<double> value = number(key);
    if (!value) return fallback;
    if (!(*value > 0.0) || !(*value <= kLargestCanvas)) {
        diagnose_unsupported(*options_, section_, 1, key,
                             "is not a width text can wrap at and was ignored");
        return fallback;
    }
    return *value;
}

std::optional<double> FrontMatter::length(std::string_view key) const {
    const std::optional<double> value = number(key);
    if (!value || (*value >= 0.0 && *value <= kLargestLength)) return value;
    diagnose_unsupported(*options_, section_, 1, key,
                         "it has to lie between 0 and " +
                             cworks::format_double_plain(kLargestLength) + " px");
    return std::nullopt;
}

double FrontMatter::dimension(std::string_view key, double fallback) const {
    const std::optional<double> value = number(key);
    if (!value) return fallback;
    if (*value < 60.0) {
        diagnose_unsupported(*options_, section_, 1, key,
                             "is too small for a canvas and was ignored");
        return fallback;
    }
    if (*value > kLargestCanvas) {
        diagnose_unsupported(*options_, section_, 1, key,
                             "a canvas has at most " +
                                 cworks::format_double_plain(kLargestCanvas) + " px");
        return fallback;
    }
    return *value;
}

} // namespace cdiagram::detail
