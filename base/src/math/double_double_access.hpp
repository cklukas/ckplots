// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Copied from the author's ckmath library (src/num/double_double_access.hpp, revision 480c3497a459)
// and relicensed under MIT. ckplots keeps this private copy of the
// deterministic kernels it needs instead of depending on that library.
#pragma once
#include "double_double.hpp"

namespace ckplots::math::detail {
// Private publication boundary. Callers must establish nearest-even
// normalization of the exact sum before setting finite parts directly.
struct DoubleDoubleAccess {
    static math::DoubleDouble make(double hi, double lo) noexcept {
        math::DoubleDouble result;
        result.hi_ = hi;
        result.lo_ = lo;
        return result;
    }
};
} // namespace ckplots::math::detail
