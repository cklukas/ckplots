// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Publication presets: named bundles of figure size, theme, and font
// scaling for common output targets. Apply via fig.preset("thesis") or
// `preset: thesis` in a config; list with `ckplot presets`.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace cplot {

class Figure;

struct PresetInfo {
    std::string name;
    std::string description;
};

/// All built-in presets.
const std::vector<PresetInfo>& presets();

/// Apply a preset to a figure. Throws cplot::Error for unknown names.
/// Settings applied afterwards (size, theme, ...) override the preset.
void apply_preset(Figure& figure, std::string_view name);

} // namespace cplot
