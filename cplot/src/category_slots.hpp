// ckplots cplot — which band of a category axis each row of a series takes (internal)
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// A category axis is a list of bands, and a band has a position and a name.
// They are not the same thing: `[Mon, Tue, Mon, Tue]` is four bands with two
// names, and a second series that lists the bands' names in another order
// still means the same bands. So the axis owns the list, and every series asks
// it where each of its rows goes, by name. A name a series repeats means the
// bands of that name in turn: its second "Mon" is the axis' second "Mon".
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace cplot {
class Scale;
class Series;
}

namespace cplot::detail {

class CategoryAxis {
public:
    CategoryAxis() = default;
    explicit CategoryAxis(const std::vector<std::string>& names);

    /// The band of every row named in `rows`. A name the axis does not hold
    /// yet, or not that often, gets a new band at the end.
    std::vector<std::size_t> place(const std::vector<std::string>& rows);

    /// The band of every row on the axis as it is; nullopt when a name is
    /// missing, which `missing` then names.
    std::optional<std::vector<std::size_t>> find(const std::vector<std::string>& rows,
                                                 std::string& missing) const;

    const std::vector<std::string>& names() const { return names_; }

private:
    std::vector<std::string> names_;
    std::unordered_map<std::string, std::vector<std::size_t>> bands_; ///< by name, ascending
};

/// The bands of one series' rows on both axes; empty for an axis that is not
/// a category axis of the series.
struct SeriesSlots {
    std::vector<std::size_t> x;
    std::vector<std::size_t> y;
};

/// The bands of `series` on scales that are already settled, such as one shared
/// between panels or one a caller supplies. Throws cplot::Error when the series
/// needs a category scale and gets another, or has a category without a band.
SeriesSlots slots_on(const Series& series, const Scale& x, const Scale& y);

/// Throws cplot::Error when the series has a value that a scale has no place
/// for (Scale::has_position).
void check_places(const Series& series, const Scale& x, const Scale& y);

/// The one refusal every logarithmic axis gives for data it cannot show.
[[noreturn]] void throw_not_positive(double lowest);

} // namespace cplot::detail
