// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "cplot/limits.hpp"

#include <cworks/app_error.hpp>
#include <cworks/error.hpp>

#include "cplot/error.hpp"

namespace cplot {

RenderLimits RenderLimits::from_yaml(const cworks::YamlNode& node) {
    return from_yaml(node, RenderLimits{});
}

RenderLimits RenderLimits::from_yaml(const cworks::YamlNode& node, const RenderLimits& base) {
    RenderLimits limits = base;
    if (node.is_null()) return limits;
    if (!node.is_map())
        throw Error(cworks::validation_failed("limits: expected a mapping of bounds"));
    try {
        for (const auto& [key, value] : node.map) {
            if (key == "series_points")
                cworks::Limits::bound_from_yaml(limits.series_points, value, "series_points");
            else if (key == "figure_points")
                cworks::Limits::bound_from_yaml(limits.figure_points, value, "figure_points");
            else if (key == "raster_pixels")
                cworks::Limits::bound_from_yaml(limits.raster_pixels, value, "raster_pixels");
            else if (key == "raster_layer_pixels")
                cworks::Limits::bound_from_yaml(limits.raster_layer_pixels, value,
                                                "raster_layer_pixels");
            else if (key == "picture_pixels")
                cworks::Limits::bound_from_yaml(limits.picture_pixels, value, "picture_pixels");
            else
                throw Error(cworks::validation_failed(
                    "limits: unknown limit '" + key +
                    "' (series_points, figure_points, raster_pixels, raster_layer_pixels, "
                    "picture_pixels)"));
        }
    } catch (const Error&) {
        throw;
    } catch (const cworks::Error& e) {
        // bound_from_yaml throws the base type. It sets no code today, so keep
        // whatever it does set and fall back on this site's own knowledge:
        // a bound the config author wrote is out of range.
        cworks::AppError err = e.structured() != nullptr ? *e.structured()
                                                         : cworks::validation_failed({});
        err.summary = e.what();
        throw Error(std::move(err));
    }
    return limits;
}


} // namespace cplot
