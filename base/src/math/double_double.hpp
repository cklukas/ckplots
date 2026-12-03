// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Copied from the author's ckmath library (include/ckmath/double_double.hpp, revision 480c3497a459)
// and relicensed under MIT. ckplots keeps this private copy of the
// deterministic kernels it needs instead of depending on that library.
//
// Double-double arithmetic: a real number carried as the unevaluated sum of
// two doubles, about 106 significant bits, with every operation built from
// IEEE `+`, `-`, `*`, `/` and `sqrt` in a fixed order. The same bits
// on every platform, like the kernels in ckplots/math.hpp, and part of
// the same dependency-free target, `ckplots::math`.
//
// WHAT IT IS FOR. A computation that accumulates — a position advanced by
// millions of steps, an orientation multiplied by rotation after rotation —
// loses up to an ulp per step in plain double, and the losses add up. Kept
// in double-double, the per-step error is about 2^-104 relative, and the
// result is rounded to double once, when it is stored. It is not a general
// extended-precision library: no transcendental beyond the square root and
// the degree sine and cosine below, no I/O, no parsing.
//
// THE REPRESENTATION. A `DoubleDouble` denotes the real number hi + lo and
// is always NORMALIZED: hi == RN(hi + lo), the sum rounded to nearest, ties
// to even. Hence |lo| <= ulp(hi)/2, and hi alone is the correctly rounded
// double of the value, so `to_double()` returns hi. Every value this header
// produces is normalized; the representation of a finite value is unique
// (apart from the sign of a zero low part), which is what makes the
// comparison below a plain lexicographic one.
//
// ERROR BOUNDS. u = 2^-53, the unit roundoff of double. For each operation
// the comment states the bound on the RELATIVE error of the result and
// whether that bound is PROVEN in the literature for the exact sequence of
// operations used here, or MEASURED by this library's oracle
// (tools/oracle/verify_double_double.py, exact rational references) because
// the literature proves it for a different sequence or not at all. The
// sources are: T. J. Dekker, "A floating-point technique for extending the
// available precision", Numer. Math. 18 (1971); D. E. Knuth, TAOCP vol. 2,
// §4.2.2; J. R. Shewchuk, "Adaptive precision floating-point arithmetic and
// fast robust geometric predicates", DCG 18 (1997); Y. Hida, X. S. Li,
// D. H. Bailey, "Algorithms for quad-double precision floating point
// arithmetic", ARITH 15 (2001) — the QD library; M. Joldes, J.-M. Muller,
// V. Popescu, "Tight and rigorous error bounds for basic building blocks of
// double-word arithmetic", ACM TOMS 44(2) (2017), cited as JMP below.
//
// RANGE. The bounds hold while no intermediate overflows or underflows:
// Dekker's product splits its operands, which overflows above about 2^996,
// and an error term below the smallest normal double is no longer exact.
// Coordinates and angles stay many orders of magnitude inside that range.
//
// CONTRACTION-SAFE AND FMA-FREE. The error-free product is Dekker's
// splitting, not a fused multiply-add, and every function is compiled out
// of line inside `ckplots::math`, whose flags forbid contraction
// (`-ffp-contract=off`; MSVC `/fp:strict`). A consumer's own compiler
// settings therefore cannot change a single bit: nothing here is inline
// arithmetic.
#pragma once

#include <compare>

namespace ckplots::math::detail {
struct DoubleDoubleAccess;
}

namespace ckplots::math {

class DoubleDouble {
public:
    /// Zero.
    constexpr DoubleDouble() noexcept = default;

    /// `value` exactly, with a zero low part. Implicit: every double is a
    /// double-double, and mixed expressions read naturally.
    constexpr DoubleDouble(double value) noexcept : hi_(value) {}

    /// a + b EXACTLY (Knuth's two-sum, TAOCP §4.2.2, Theorem B): hi is
    /// RN(a + b) and lo the rounding error, which is itself a double.
    /// Proven exact for finite operands without overflow.
    [[nodiscard]] static DoubleDouble sum(double a, double b) noexcept;

    /// a * b EXACTLY (Dekker 1971, splitting by 2^27 + 1): hi is RN(a * b)
    /// and lo the rounding error. Proven exact while |a|, |b| < 2^996 and no
    /// part underflows. No fused multiply-add is used.
    [[nodiscard]] static DoubleDouble product(double a, double b) noexcept;

    /// The normalized double-double of the real number hi + lo, exactly
    /// (two-sum). For any finite pair, so it is also how a value written as
    /// two parts — a committed constant, a test fixture — is constructed.
    [[nodiscard]] static DoubleDouble from_parts(double hi, double lo) noexcept;

    [[nodiscard]] constexpr double hi() const noexcept { return hi_; }
    [[nodiscard]] constexpr double lo() const noexcept { return lo_; }

    /// The value rounded to the nearest double — hi, by normalization. Exact
    /// (no rounding at all) when lo is zero.
    [[nodiscard]] constexpr double to_double() const noexcept { return hi_; }

    DoubleDouble& operator+=(const DoubleDouble& other) noexcept;
    DoubleDouble& operator-=(const DoubleDouble& other) noexcept;
    DoubleDouble& operator*=(const DoubleDouble& other) noexcept;
    DoubleDouble& operator*=(double other) noexcept;
    DoubleDouble& operator/=(const DoubleDouble& other) noexcept;

private:
    // The library's own operations build results whose normalization they
    // establish themselves (each ends in a renormalizing fast two-sum), and
    // set the parts directly through this one access point.
    friend struct ckplots::math::detail::DoubleDoubleAccess;

    double hi_ = 0.0;
    double lo_ = 0.0;
};

/// The exact negation. Exact by construction.
[[nodiscard]] DoubleDouble operator-(const DoubleDouble& a) noexcept;

/// The absolute value. Exact by construction.
[[nodiscard]] DoubleDouble abs(const DoubleDouble& a) noexcept;

/// a + b by two two-sums and two renormalizations — JMP's
/// AccurateDWPlusDW, QD's IEEE addition. PROVEN: relative error at most
/// 3u^2 + 13u^3 (JMP), including massive cancellation. A double operand is a double-double with a zero
/// low part and takes the same algorithm.
[[nodiscard]] DoubleDouble operator+(const DoubleDouble& a, const DoubleDouble& b) noexcept;
[[nodiscard]] DoubleDouble operator-(const DoubleDouble& a, const DoubleDouble& b) noexcept;

/// a * b with a plain double: JMP's DWTimesFP2 — exact product of the high
/// parts, the low part's product added in double, one renormalization.
/// PROVEN: relative error at most 2u^2 (JMP).
[[nodiscard]] DoubleDouble operator*(const DoubleDouble& a, double b) noexcept;
[[nodiscard]] DoubleDouble operator*(double a, const DoubleDouble& b) noexcept;

/// a * b: JMP's DWTimesDW1 without fused multiply-add — the exact product
/// of the high parts, the two cross products summed in double and added,
/// lo*lo omitted, one renormalization. PROVEN: relative error at most 7u^2
/// (JMP).
[[nodiscard]] DoubleDouble operator*(const DoubleDouble& a, const DoubleDouble& b) noexcept;

/// a / b: QD's accurate division — three double quotients, each correcting
/// the residue the previous one left, the residues formed in double-double.
/// MEASURED: the literature proves bounds for other sequences (JMP's
/// DWDivDW1-3, 15u^2 + 56u^3 at worst), not for this one. MEASURED worst
/// 1.81u^2 over 3000 random operands; the oracle gates it at 4u^2. b == 0
/// yields a non-finite result.
[[nodiscard]] DoubleDouble operator/(const DoubleDouble& a, const DoubleDouble& b) noexcept;

/// The square root of a non-negative value: the correctly rounded double
/// root r of hi, then one Newton correction (a - r^2) / (2r) with the
/// residue a - r^2 formed exactly in double-double (Karp and Markstein's
/// step, as in QD). MEASURED worst 2.31u^2 over 3000 random operands,
/// gated at 4u^2; not claimed proven. sqrt(0) is 0; a negative or NaN
/// argument yields NaN.
[[nodiscard]] DoubleDouble sqrt(const DoubleDouble& a) noexcept;

/// Comparison consistent with the real values: for normalized operands it
/// is exact, because the representation of each real is unique and hi
/// already decides every case where the reals differ by more than the gap
/// between the low parts. NaN in either operand compares unordered.
[[nodiscard]] bool operator==(const DoubleDouble& a, const DoubleDouble& b) noexcept;
[[nodiscard]] std::partial_ordering operator<=>(const DoubleDouble& a,
                                                const DoubleDouble& b) noexcept;

/// a*b + c*d from plain doubles: both products are exact (Dekker), so the
/// only error is that of one AccurateDWPlusDW. PROVEN: relative error at
/// most 3u^2 + 13u^3 of the exact result, cancellation included — the
/// building block of a 2D cross product or a rotation of a coordinate pair.
[[nodiscard]] DoubleDouble sum_of_products(double a, double b, double c, double d) noexcept;

/// a*b + c*d from double-doubles: two DWTimesDW1 products and one
/// AccurateDWPlusDW. The error is at most 7u^2 (|ab| + |cd|) plus 3u^2 of
/// the result, from the proven bounds of the three steps (JMP); relative to
/// the result itself it is unbounded when the two products cancel, as for
/// any rounded product.
[[nodiscard]] DoubleDouble sum_of_products(const DoubleDouble& a, const DoubleDouble& b,
                                           const DoubleDouble& c, const DoubleDouble& d) noexcept;

/// A sine and a cosine of one angle.
struct SineCosine {
    DoubleDouble sin;
    DoubleDouble cos;
};

/// The sine and cosine of `degrees`, in double-double.
///
/// The argument is reduced EXACTLY — modulo 360 by Sterbenz subtractions,
/// then folded into [0, 45] degrees — as `sincos_deg` in ckplots/math.hpp
/// does. The reduced angle is converted to radians as a double-double
/// (pi/180 carried to about 106 bits) and both series are evaluated in
/// double-double to the term x^27/27! and x^28/28!, so their truncation is
/// below 2^-110 relative.
///
/// EXACT VALUES: every multiple of 90 degrees gives exactly 0 and ±1 with
/// zero low parts; 30, 45 and 60 degrees and their reflections give 0.5
/// exactly (zero low part) and sqrt(3)/2, sqrt(2)/2 as the correctly
/// rounded double-doubles, so their high parts are the correctly rounded
/// doubles and equal `sin_deg`/`cos_deg`. No result has a negative zero
/// part.
///
/// ACCURACY: MEASURED, not proven: worst relative error 2.02u^2 (about
/// 2^-105) for each of the sine and the cosine over 4,500 angles against an
/// exact reduction modulo 360 and an 80-digit series; the oracle gates it
/// at 2^-100. It holds while the radian argument's low part is a normal
/// double, i.e. for |degrees| above about 1e-290 or zero; below that the
/// high part is still within an ulp. The high part is NOT promised to equal `sin_deg`/`cos_deg`
/// elsewhere: those are a separately versioned double kernel whose bits
/// are pinned, and the two may round a near-midpoint value differently.
/// Non-finite input yields NaN in both parts.
[[nodiscard]] SineCosine sincos_deg_dd(double degrees) noexcept;

} // namespace ckplots::math
