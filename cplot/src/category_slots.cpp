// ckplots cplot — which band of a category axis each row of a series takes
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "category_slots.hpp"

#include <cworks/app_error.hpp>

#include "cplot/error.hpp"
#include "cplot/scale.hpp"
#include "cplot/series.hpp"
#include "cplot/ticks.hpp"

namespace cplot::detail {

CategoryAxis::CategoryAxis(const std::vector<std::string>& names) { place(names); }

std::vector<std::size_t> CategoryAxis::place(const std::vector<std::string>& rows) {
    std::vector<std::size_t> out;
    out.reserve(rows.size());
    std::unordered_map<std::string, std::size_t> used; // how often this series said the name
    for (const std::string& name : rows) {
        const std::size_t occurrence = used[name]++;
        std::vector<std::size_t>& bands = bands_[name];
        if (occurrence == bands.size()) {
            bands.push_back(names_.size());
            names_.push_back(name);
        }
        out.push_back(bands[occurrence]);
    }
    return out;
}

std::optional<std::vector<std::size_t>> CategoryAxis::find(const std::vector<std::string>& rows,
                                                           std::string& missing) const {
    std::vector<std::size_t> out;
    out.reserve(rows.size());
    std::unordered_map<std::string, std::size_t> used;
    for (const std::string& name : rows) {
        const std::size_t occurrence = used[name]++;
        const auto bands = bands_.find(name);
        if (bands == bands_.end() || occurrence >= bands->second.size()) {
            missing = name;
            return std::nullopt;
        }
        out.push_back(bands->second[occurrence]);
    }
    return out;
}

SeriesSlots slots_on(const Series& series, const Scale& x, const Scale& y) {
    SeriesSlots slots;
    const auto resolve = [](const Scale& scale, const std::vector<std::string>& rows,
                            const char* which) {
        if (scale.kind() != ScaleKind::Category)
            throw Error(cworks::validation_failed(std::string("a series with categories needs a "
                                                              "category scale on its ") +
                                                  which + " axis"));
        std::string missing;
        const CategoryAxis bands(scale.categories());
        std::optional<std::vector<std::size_t>> found = bands.find(rows, missing);
        if (!found)
            throw Error(cworks::validation_failed(std::string("the ") + which +
                                                  " axis has no category '" + missing +
                                                  "', which a series on it uses"));
        return std::move(*found);
    };
    if (series.wants_category_x()) slots.x = resolve(x, series.x_category_names(), "x");
    if (series.wants_category_y()) slots.y = resolve(y, series.y_category_names(), "y");
    return slots;
}

void check_places(const Series& series, const Scale& x, const Scale& y) {
    const auto logarithmic = [](const Scale& scale) {
        return scale.kind() == ScaleKind::Log10 || scale.kind() == ScaleKind::Log2 ||
               scale.kind() == ScaleKind::Ln;
    };
    const auto check = [&](const Scale& scale, double lowest, const char* which) {
        if (scale.has_position(lowest)) return;
        if (logarithmic(scale)) throw_not_positive(lowest);
        throw Error(cworks::validation_failed("custom scale '" + scale.transform_name() +
                                              "' of the " + which +
                                              " axis is not defined at the value " +
                                              format_value(lowest)));
    };
    const Extent data = logarithmic(x) || logarithmic(y) ? series.log_extent() : series.extent();
    if (!data.valid) return;
    if (!series.wants_category_x())
        for (const double v : {data.x_lo, data.x_hi}) check(x, v, "x");
    if (!series.wants_category_y())
        for (const double v : {data.y_lo, data.y_hi}) check(y, v, "y");
}

void throw_not_positive(double lowest) {
    throw Error(cworks::validation_failed(
        "log axis requires positive values; the data minimum is " + format_value(lowest) +
        " (use a symlog axis for signed data)"));
}

} // namespace cplot::detail
