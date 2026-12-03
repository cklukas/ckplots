// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Copied from the author's ckmath library (src/num/rounded_sqrt.hpp, revision 480c3497a459)
// and relicensed under MIT. ckplots keeps this private copy of the
// deterministic kernels it needs instead of depending on that library.
//
// the one square root of a double in this library.
//
// IEEE 754 requires the square root to be correctly rounded, and every
// processor instruction for it is. A C library function need not be: the
// `sqrt` of MinGW-w64 computes with the x87 instruction at 64 significant
// bits and rounds that result again to 53, which is one unit in the last
// place off for one argument in a few thousand (0x1.0000000021ab7p+0 gives
// ...10d5c instead of ...10d5b). Whether `std::sqrt` becomes the processor
// instruction or a call of the library is the optimizer's choice per call
// site, so the same source gave different bits on that platform.
//
// On x86-64 the SSE2 instruction is therefore named directly. Elsewhere
// `std::sqrt` is the instruction or a correctly rounded library function
// (arm64; glibc and Apple's library). No other file of src/, include/ or
// cli/ may call the host square root:
// tests/architecture/test_owned_arithmetic.cpp scans for it.
#pragma once

#if defined(__x86_64__) || defined(_M_X64)
#include <emmintrin.h>
#else
#include <cmath>
#endif

namespace ckplots::math::detail {

/// The correctly rounded (nearest-even) square root; NaN for a negative
/// argument, -0 for -0. Never sets errno.
[[nodiscard]] inline double rounded_sqrt(double x) noexcept {
#if defined(__x86_64__) || defined(_M_X64)
    const __m128d value = _mm_set_sd(x);
    return _mm_cvtsd_f64(_mm_sqrt_sd(value, value));
#else
    return std::sqrt(x);
#endif
}

} // namespace ckplots::math::detail
