// ckplots — diagram types a host adds to the built-in ones
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// One merged catalogue serves every lookup: the built-in entries in their
// order with each extension entry inserted where it asked to stand. It is
// rebuilt when an extension is registered, which happens at start-up, so the
// reference catalogue() hands out stays valid for the rest of the run.

#include "cdiagram/extension.hpp"

#include <algorithm>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <utility>

#include <cworks/app_error.hpp>

#include "cdiagram/error.hpp"
#include "extension_registry.hpp"

namespace cdiagram {
namespace {

struct Registry {
    std::shared_mutex mutex;
    std::map<int, DiagramExtension> extensions; // by type, in type order
    std::vector<CatalogEntry> merged = detail::builtin_catalogue();
};

Registry& registry() {
    static Registry r;
    return r;
}

/// The built-in entries with every extension inserted after its anchor, or
/// at the end of its family. Extensions are placed in type order, so the
/// result does not depend on the order of registration.
std::vector<CatalogEntry> merge(const std::map<int, DiagramExtension>& extensions) {
    std::vector<CatalogEntry> out = detail::builtin_catalogue();
    for (const auto& [type, extension] : extensions) {
        const CatalogEntry& entry = extension.entry;
        auto at = out.end();
        if (!extension.after.empty()) {
            at = std::find_if(out.begin(), out.end(),
                              [&](const CatalogEntry& e) { return e.name == extension.after; });
            if (at != out.end()) ++at;
        }
        if (at == out.end()) {
            // After the last entry of the same family, or where that family
            // would begin in display order.
            const auto& order = families();
            const auto rank = [&](DiagramFamily f) {
                return std::find(order.begin(), order.end(), f) - order.begin();
            };
            at = std::find_if(out.begin(), out.end(), [&](const CatalogEntry& e) {
                return rank(e.family) > rank(entry.family);
            });
        }
        out.insert(at, entry);
    }
    return out;
}

[[noreturn]] void refuse(const std::string& what) {
    throw Error(cworks::validation_failed("register_diagram_type: " + what));
}

} // namespace

void register_diagram_type(DiagramExtension extension) {
    const int type = static_cast<int>(extension.entry.type);
    if (type < static_cast<int>(DiagramType::FirstExtension))
        refuse("an extension type must be at or above DiagramType::FirstExtension");
    if (extension.entry.keyword.empty()) refuse("an extension type needs a keyword");
    if (!extension.render) refuse("extension type '" + extension.entry.keyword + "' has no renderer");
    std::vector<std::string> keywords = extension.aliases;
    keywords.push_back(extension.entry.keyword);
    Registry& r = registry();
    std::unique_lock lock(r.mutex);
    for (const std::string& keyword : keywords) {
        const bool builtin = std::any_of(
            detail::builtin_catalogue().begin(), detail::builtin_catalogue().end(),
            [&](const CatalogEntry& e) { return e.keyword == keyword; });
        bool taken = builtin;
        for (const auto& [other, registered] : r.extensions) {
            if (other == type) continue;
            taken = taken || registered.entry.keyword == keyword ||
                    std::find(registered.aliases.begin(), registered.aliases.end(), keyword) !=
                        registered.aliases.end();
        }
        if (taken) refuse("the keyword '" + keyword + "' already names another diagram type");
    }
    r.extensions[type] = std::move(extension);
    r.merged = merge(r.extensions);
}

const DiagramExtension* diagram_extension(DiagramType type) {
    Registry& r = registry();
    std::shared_lock lock(r.mutex);
    const auto it = r.extensions.find(static_cast<int>(type));
    return it == r.extensions.end() ? nullptr : &it->second;
}

const std::vector<CatalogEntry>& catalogue() {
    Registry& r = registry();
    std::shared_lock lock(r.mutex);
    return r.merged;
}

const CatalogEntry* catalog_entry(DiagramType type) {
    for (const CatalogEntry& e : catalogue())
        if (e.type == type) return &e;
    return nullptr;
}

namespace detail {

DiagramType extension_type_for(const std::string& token) {
    Registry& r = registry();
    std::shared_lock lock(r.mutex);
    for (const auto& [type, extension] : r.extensions) {
        if (extension.entry.keyword == token ||
            std::find(extension.aliases.begin(), extension.aliases.end(), token) !=
                extension.aliases.end())
            return static_cast<DiagramType>(type);
    }
    return DiagramType::Unknown;
}

void check_extension_options(DiagramType type, const RenderOptions& options) {
    if (!options.extension_options.has_value() || type == DiagramType::Unknown) return;
    const std::type_index given(options.extension_options.type());
    std::string owner;
    {
        Registry& r = registry();
        std::shared_lock lock(r.mutex);
        const auto own = r.extensions.find(static_cast<int>(type));
        if (own != r.extensions.end() && own->second.options_type == given) return;
        for (const auto& [other, extension] : r.extensions) {
            if (extension.options_type == given) {
                owner = extension.entry.keyword;
                break;
            }
        }
    }
    const std::string target = "a " + type_keyword(type) + " diagram";
    throw Error(cworks::validation_failed(
        owner.empty() ? "these render options belong to another diagram type; " + target +
                            " does not take them"
                      : "these render options apply to " + owner + " diagrams only; " + target +
                            " does not take them"));
}

} // namespace detail
} // namespace cdiagram
