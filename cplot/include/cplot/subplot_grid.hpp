// ckplots cplot — checked subplot grid dimensions
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
#include <limits>
#include <cplot/error.hpp>
#include <cworks/app_error.hpp>

namespace cplot {
/// The renderer indexes panels with int. Validate before multiplication or
/// allocating axes; returns the exact representable panel count.
inline std::size_t checked_subplot_grid(int rows, int columns) {
    if (rows < 1 || columns < 1)
        throw Error(cworks::validation_failed("subplots: rows and cols must be >= 1"));
    if (rows > std::numeric_limits<int>::max() / columns)
        throw Error(cworks::validation_failed("the subplot grid exceeds the panel index range"));
    return static_cast<std::size_t>(rows) * static_cast<std::size_t>(columns);
}
} // namespace cplot
