// ckplots cdiagram — where the title of a frame stands among the lines
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: the one rule for it, for all layouts that draw frames. A title and
// the lines that come into its frame share the strip along the frame's top.
#pragma once

#include <vector>

namespace cdiagram::detail {

constexpr double kBesideTitle = 6.0;  ///< between a title and a line that passes it

/// What a line takes of the strip a title stands in.
struct Stretch {
    double lo = 0.0;
    double hi = 0.0;
};

struct TitleSpot {
    int way = -1;          ///< the index of its length, -1 without any
    double at = 0.0;       ///< where it begins
    bool crossed = false;  ///< a line runs through it wherever it stands
};

/// Where in its strip, from `lo` to `hi`, a title stands that is as long as one
/// of `lengths`, those with fewer lines first. It has as few lines as the strip
/// allows, and stands as near to `lo` as the `lines` crossing the strip leave
/// room beside them; one line more is accepted for that. Where there is no
/// room it stands where it meets the fewest of them.
TitleSpot place_title(const std::vector<double>& lengths, const std::vector<Stretch>& lines, double lo,
                      double hi);

} // namespace cdiagram::detail
