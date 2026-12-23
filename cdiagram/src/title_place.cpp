// ckplots cdiagram — where the title of a frame stands among the lines
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "title_place.hpp"

#include <algorithm>
#include <cstddef>

namespace cdiagram::detail {

TitleSpot place_title(const std::vector<double>& lengths, const std::vector<Stretch>& lines, double lo,
                      double hi) {
    constexpr double kSlack = 1e-6;
    TitleSpot spot;
    if (lengths.empty()) return spot;
    const int count = static_cast<int>(lengths.size());
    const auto length = [&](int way) { return lengths[static_cast<std::size_t>(way)]; };
    spot.way = static_cast<int>(std::min_element(lengths.begin(), lengths.end()) - lengths.begin());
    for (int way = 0; way < count; ++way)
        if (length(way) <= hi - lo + kSlack) {
            spot.way = way;
            break;
        }
    spot.at = lo;

    std::vector<double> begins, ends;
    for (const Stretch& line : lines) {
        begins.push_back(line.lo);
        ends.push_back(line.hi);
    }
    std::vector<Stretch> sorted(lines);
    std::sort(sorted.begin(), sorted.end(), [](const Stretch& a, const Stretch& b) { return a.lo < b.lo; });
    std::sort(begins.begin(), begins.end());
    std::sort(ends.begin(), ends.end());
    for (const int way : {spot.way, std::min(spot.way + 1, count - 1)}) {
        double at = lo;
        for (const Stretch& line : sorted) {
            if (at + length(way) + kBesideTitle <= line.lo + kSlack) break;
            at = std::max(at, line.hi + kBesideTitle);
        }
        if (at + length(way) <= hi + kSlack) return {way, at, false};
    }

    // Every place is taken.
    spot.crossed = true;
    const double last = std::max(lo, hi - length(spot.way));
    const auto met = [&](double at) {
        const auto before = std::lower_bound(begins.begin(), begins.end(),
                                             at + length(spot.way) + kBesideTitle - kSlack) - begins.begin();
        const auto gone = std::upper_bound(ends.begin(), ends.end(), at - kBesideTitle + kSlack) - ends.begin();
        return before - gone;
    };
    auto fewest = met(lo);
    const auto consider = [&](double at) {
        at = std::clamp(at, lo, last);
        const auto here = met(at);
        if (here > fewest || (here == fewest && at >= spot.at)) return;
        fewest = here;
        spot.at = at;
    };
    for (const Stretch& line : sorted) {
        consider(line.lo - kBesideTitle - length(spot.way));
        consider(line.hi + kBesideTitle);
    }
    return spot;
}

} // namespace cdiagram::detail
