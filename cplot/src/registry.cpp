// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include <cworks/app_error.hpp>

#include "cplot/registry.hpp"

#include <algorithm>
#include <map>
#include <mutex>
#include <shared_mutex>

#include <cworks/text.hpp>

#include "cplot/figure.hpp"

namespace cplot {

namespace {

// Meyers singletons: safe for registration from static initializers
// in host translation units. One shared_mutex covers both maps —
// registration is a startup-time rarity, lookups take it shared, and
// stored callbacks are copied out and invoked with the lock released,
// so a factory or builder may itself call back into the registry.
std::shared_mutex& registry_mutex() {
    static std::shared_mutex m;
    return m;
}
std::map<std::string, std::function<Theme()>>& theme_map() {
    static std::map<std::string, std::function<Theme()>> m;
    return m;
}
std::map<std::string, ScaleTransform>& scale_map() {
    static std::map<std::string, ScaleTransform> m;
    return m;
}

using ThemeFactory = Theme (*)();

struct BuiltinTheme {
    const char* name;
    ThemeFactory factory;
};
constexpr BuiltinTheme kBuiltinThemes[] = {
    {"print", Theme::print},   {"paper", Theme::paper},
    {"dark", Theme::dark},     {"presentation", Theme::presentation},
    {"monochrome", Theme::monochrome}, {"high-contrast", Theme::high_contrast},
    {"terminal", Theme::terminal},
};

ThemeFactory builtin_theme(const std::string& name) {
    for (const auto& t : kBuiltinThemes)
        if (name == t.name) return t.factory;
    return nullptr;
}

void reject_reserved(bool reserved, const std::string& kind, const std::string& name) {
    if (reserved) {
        // The name is well-formed and already taken by a built-in — a
        // collision, not a malformed argument, so Conflict is the category.
        cworks::AppError e = cworks::constraint_violated(kind + " '" + name + "'",
                                                         "the name is reserved for a built-in");
        e.summary = "registry: cannot replace built-in " + kind + " '" + name + "'";
        throw Error(std::move(e));
    }
}

template <class Map>
std::vector<std::string> sorted_keys(const Map& map) {
    std::vector<std::string> names;
    names.reserve(map.size());
    for (const auto& [name, value] : map) names.push_back(name);
    return names; // std::map iterates in sorted order
}

std::string suggestion_suffix(const std::string& name,
                              const std::vector<std::string>& names) {
    const std::string close = cworks::closest_match(name, names);
    return close.empty() ? std::string{} : "\nhelp: did you mean '" + close + "'?";
}

} // namespace

// -- themes -------------------------------------------------------------

void register_theme(const std::string& name, std::function<Theme()> factory) {
    reject_reserved(builtin_theme(name) != nullptr, "theme", name);
    std::unique_lock lock(registry_mutex());
    theme_map()[name] = std::move(factory);
}

bool theme_registered(const std::string& name) {
    if (builtin_theme(name) != nullptr) return true;
    std::shared_lock lock(registry_mutex());
    return theme_map().count(name) > 0;
}

Theme theme_by_name(const std::string& name) {
    if (const auto factory = builtin_theme(name)) return factory();
    std::function<Theme()> factory;
    {
        std::shared_lock lock(registry_mutex());
        const auto it = theme_map().find(name);
        if (it != theme_map().end()) factory = it->second;
    }
    if (factory) return factory();
    const std::vector<std::string> names = theme_names();
    std::string all;
    for (const auto& n : names) all += " " + n;
    cworks::AppError e = cworks::object_not_found("theme", name);
    e.summary = "unknown theme '" + name + "'\navailable themes:\n " + all +
                suggestion_suffix(name, names);
    throw Error(std::move(e));
}

std::vector<std::string> theme_names() {
    std::vector<std::string> names;
    for (const auto& t : kBuiltinThemes) names.push_back(t.name);
    {
        std::shared_lock lock(registry_mutex());
        for (const auto& [name, factory] : theme_map()) names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    return names;
}

// -- scales -----------------------------------------------------------------

void register_scale(const std::string& name, ScaleTransform transform) {
    reject_reserved(name == "linear" || name == "log10" || name == "log" ||
                        name == "log2" || name == "ln" || name == "symlog" ||
                        name == "datetime",
                    "scale", name);
    if (!transform.forward || !transform.inverse) {
        throw Error(cworks::validation_failed("registry: scale '" + name +
                                              "' needs both forward and inverse"));
    }
    std::unique_lock lock(registry_mutex());
    scale_map()[name] = std::move(transform);
}

bool scale_registered(const std::string& name) {
    std::shared_lock lock(registry_mutex());
    return scale_map().count(name) > 0;
}

ScaleTransform scale_transform(const std::string& name) {
    {
        std::shared_lock lock(registry_mutex());
        const auto it = scale_map().find(name);
        if (it != scale_map().end()) return it->second;
    }
    const std::vector<std::string> names = registered_scales();
    cworks::AppError e = cworks::object_not_found("custom scale", name);
    e.summary = "unknown custom scale '" + name + "'" + suggestion_suffix(name, names);
    throw Error(std::move(e));
}

std::vector<std::string> registered_scales() {
    std::shared_lock lock(registry_mutex());
    return sorted_keys(scale_map());
}

} // namespace cplot
