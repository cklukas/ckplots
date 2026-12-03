// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Static plugin registry: link-time extension points for the chart
// engine. A host registers its extensions once (from main() or a
// static initializer) and they become available everywhere a name is
// looked up:
//
//   * themes      — theme_by_name("corporate")
//   * scales      — Axis::custom_scale("sqrt") (monotone transforms)
//
// All registries are process-global; re-registering a name replaces
// the entry (last registration wins). Built-in names are reserved and
// cannot be replaced. Name listings are sorted, so error messages and
// docs stay deterministic.
//
// Every function here is thread-safe: registration takes an exclusive
// lock, lookups a shared one, and stored callbacks are copied out and
// invoked with the lock released — a factory or builder may itself
// call back into the registry. Registered callbacks must be safe to
// invoke from any thread that renders (see the thread model in
// <cplot/cplot.hpp>).
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "axes.hpp"
#include "scene.hpp"
#include "theme.hpp"

namespace cplot {

// -- themes -------------------------------------------------------------

/// Register a theme factory under `name`. Throws cplot::Error when the
/// name collides with a built-in theme (print, paper, dark,
/// presentation, monochrome, terminal).
void register_theme(const std::string& name, std::function<Theme()> factory);
bool theme_registered(const std::string& name);
/// Theme by name — built-ins first, then the registry. Throws
/// cplot::Error with the available names and a did-you-mean
/// suggestion when unknown.
Theme theme_by_name(const std::string& name);
/// All theme names (built-ins + registered), sorted.
std::vector<std::string> theme_names();

// -- scales ----------------------------------------------------------------

/// A strictly monotone transform pair defining a custom axis scale:
/// pixel positions interpolate linearly in forward() space; ticks are
/// chosen in data space. forward/inverse must be exact inverses over
/// the axis domain.
struct ScaleTransform {
    std::function<double(double)> forward;
    std::function<double(double)> inverse;
};

/// Register a scale under `name` for axis `scale: <name>` (and
/// Axis::custom_scale). Built-in scale names (linear, log10, log,
/// datetime) are reserved.
void register_scale(const std::string& name, ScaleTransform transform);
bool scale_registered(const std::string& name);
/// The registered transform, by value: re-registration may replace
/// the entry at any time, so callers get a stable copy rather than a
/// reference into the registry. Throws cplot::Error when unknown.
ScaleTransform scale_transform(const std::string& name);
/// Registered scale names, sorted.
std::vector<std::string> registered_scales();

} // namespace cplot
