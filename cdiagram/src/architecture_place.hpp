// ckplots cdiagram — where the services of an architecture diagram stand
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Internal: an architecture diagram states its layout indirectly. The line
// `a:R -- L:b` leaves `a` on the right and arrives at `b` on the left, so `b`
// is on the right of `a`. This module finds a grid on which every such
// statement holds, every group is a rectangle that contains its own members
// and nobody else, and no two services share a cell.
//
// The statements are constraints ("this column is before that one"). The ones
// that contradict earlier ones are left out and named in the result, for the
// caller to report; all the others hold, whatever else happens. Where the
// statements leave a choice, the grid is the one with the shortest lines and
// the fewest bends.
#pragma once

#include <cstddef>
#include <vector>

#include "ortho_layout.hpp"  // Side

namespace cdiagram::detail {

/// One end of a connection: a service, or the group around it (`{group}`).
struct PlaceEnd {
    int service = 0;
    Side side = Side::Right;
    bool group = false;
};

struct PlaceEdge {
    PlaceEnd from{};
    PlaceEnd to{};
};

/// `align row a b c`: in one row, in this order; or in one column.
struct PlaceAlign {
    std::vector<int> services;
    bool row = true;
};

struct PlaceInput {
    std::vector<int> service_group;  ///< per service its innermost group, -1 for none
    std::vector<int> group_parent;   ///< per group the one around it, listed before it
    std::vector<PlaceEdge> edges;
    std::vector<PlaceAlign> aligns;
};

struct GridSpot {
    int col = 0;
    int row = 0;
};

/// The cells a group covers.
struct GridArea {
    int col_lo = 0, col_hi = -1;
    int row_lo = 0, row_hi = -1;
};

/// An edge one of whose sides does not agree with the places.
struct BrokenEdge {
    int edge = 0;
    bool arriving = false;  ///< the side at its second end, not the first
};

struct PlaceResult {
    std::vector<GridSpot> services;
    std::vector<GridArea> groups;  ///< an empty area for a group without services
    int cols = 0;
    int rows = 0;
    std::vector<BrokenEdge> broken_edges;
    std::vector<int> broken_aligns;  ///< which do not hold
};

PlaceResult place_services(const PlaceInput& input);

} // namespace cdiagram::detail
