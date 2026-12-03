// ckplots — deterministic elementary functions and trigonometry
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Copied from the author's ckmath library (include/ckmath/num/kernel.hpp, revision 480c3497a459)
// and relicensed under MIT. ckplots keeps this private copy of the
// deterministic kernels it needs instead of depending on that library.
//
// Deterministic elementary functions and trigonometry: the same
// bits on every platform, built from IEEE double operations in a
// fixed order rather than from the host's libm.
//
// WHY. IEEE-754 requires correct rounding for `+`, `-`, `*`, `/` and `sqrt`
// only. Every transcendental — and `hypot` — is quality of implementation:
// glibc, musl, Apple's libm and the Microsoft CRT each round differently,
// and a value that differs in its last bit breaks byte-identical canonical
// serialization. So this module owns these routines: built from
// exactly specified double operations that call no libm function with any
// freedom in how it rounds, they are bit-identical everywhere BY
// CONSTRUCTION rather than by measurement or by hope.
//
// DETERMINISM IS THE REQUIREMENT; CORRECT ROUNDING IS TAKEN WHERE IT IS
// CHEAP. `pow10`/`floor_log10` read a committed table (no rounding decision
// exists to disagree about); `hypot` decides its last bit with 192-bit
// integer arithmetic on the exact value of x^2 + y^2, so it is correctly
// rounded by construction. `exp`/`log`/`log2`/`log10`, the radian
// `sin`/`cos`/`tan`/`atan`/`atan2`/`asin`/`acos` and the degree
// `sin_deg`/`cos_deg`/`sincos_deg`/`atan2_deg` reduce their argument
// exactly and evaluate a double-double series accurate to roughly 2^-88
// relative; they are FAITHFULLY ROUNDED with a very large margin — on
// every argument measured against a high-precision reference, the worst
// distance observed was zero ulp — but this is NOT claimed to be proven:
// the hardest arguments sit closer to a rounding boundary than a
// fixed-precision kernel can resolve. `pow` carries the same one-ulp
// contract and is additionally versioned (`kKernelVersion`), because a
// future accuracy change to it is a decision that needs a paper trail.
// Determinism holds regardless: the answer is the same on every platform
// whichever side of a boundary it falls.
//
// EXACT WHERE AN EXACT ANSWER EXISTS: `pow10(3)` is 1000, `hypot(3,4)` is
// 5, `exp(0)` is 1, `log(1)` is +0, `log2`/`log10` are exact on every power
// of their base a double can hold, `pow(2,10)` is 1024, `sin`/`cos` return
// the exact value at 0 and every multiple of pi/2 a double can express —
// decided algebraically before any kernel runs.
//
// RADIANS FOR MATHEMATICS, DEGREES FOR GEOMETRY. `sin`/`cos`/`tan`
// and the arc functions take radian arguments, matching universal
// mathematical convention — the calculus identities (d/dx sin(x) = cos(x))
// and series expansions this library's calc/ module needs hold only in
// radians, and every symbolic trigonometric function is radian-only. The
// radian argument reduction is Payne and Hanek's method against a
// committed 1536-bit expansion of 2/pi, so accuracy does not degrade for a
// large argument: `sin(1e300)` is as accurate as `sin(1)`.
//
// The degree entry points exist for a numeric caller whose angle is stated
// in degrees in the first place — a drawing's rotation, a sector sweep, a
// heading. They share the radian series, but not the reduction: degrees
// fold modulo 360 EXACTLY, so `cos_deg(90)` is exactly 0 and `sin_deg(30)`
// exactly 0.5, while no radian argument can give either, because no double
// is pi/2 or pi/6. Converting degrees to radians in order to call the
// radian functions throws that property away and is a defect, not a style
// choice: `cos(89 * pi / 180)` has lost about 25 ulp to the rounding of
// its argument before any kernel sees it.
//
// NEGATIVE ZERO IS NORMALIZED AWAY in every trigonometric result and in
// the operands of both `atan2`s: `-0` differs from `0` in printed output
// while being the same number. This is the one place these functions
// deliberately depart from Annex F, which would have `atan2(-0.0, -1.0)`
// be -pi and `sin(-0.0)` be -0.
//
// Real kernels generate the positive quiet NaN 0x7ff8000000000000 for
// domain errors. A result propagated from an input NaN preserves its sign
// and payload and sets the quiet bit. Binary kernels select the first NaN
// in argument order when their documented special cases yield no number.
//
// NO STATE, NO ALLOCATION, NO LOCALE, NO ERRNO, NOTHING THAT CAN THROW.
// Round-to-nearest, ties-to-even is assumed throughout.
#pragma once

#include <cstdint>

namespace ckplots::math {

/// 10^k. Exact for 0 <= k <= 22 — the whole range in which a power of ten
/// is a double — and the correctly rounded double for every other k.
/// Saturates: +0 below 10^-323, +inf above 10^308.
double pow10(int k) noexcept;

/// The unique integer k with 10^k <= x < 10^(k+1), decided by exact
/// comparison against a committed table of decade boundaries — no
/// logarithm is evaluated. `INT_MIN` for x <= 0 and for a non-finite x.
int floor_log10(double x) noexcept;

/// sqrt(x^2 + y^2), without the intermediate overflow/underflow that
/// writing it that way would bring. Correctly rounded by construction.
/// `hypot(±inf, y)` is +inf for every y, including a NaN; otherwise a NaN
/// operand yields NaN. Never negative, never a negative zero.
double hypot(double x, double y) noexcept;

/// e^x. `exp(0)` is exactly 1. Overflows to +inf, underflows through the
/// subnormal range to +0.
double exp(double x) noexcept;

/// e^x - 1, to full RELATIVE accuracy near zero — where computing
/// `exp(x) - 1` would keep none of the digits: e^(1e-15) is 1 + 1e-15, and
/// subtracting 1 from its double leaves an error of about 11%. Faithful
/// (one ulp), from the same double-double series as `exp`. `expm1(±0)` is
/// ±0; below about -38 the answer rounds to exactly -1; overflows to +inf
/// with `exp`.
double expm1(double x) noexcept;

/// The hyperbolic sine, cosine and tangent, faithful (one ulp).
///
/// These are kernels, not formulas over `exp`, because the formulas are
/// wrong exactly where they look harmless. `(exp(x) - exp(-x)) / 2`
/// subtracts two numbers that agree in almost every digit near zero, so it
/// returned 1.0547e-15 for sinh(1e-15) — five percent off while reporting
/// a valid status — and the quotient form of tanh turned into inf/inf, NaN,
/// for |x| above 709. Each kernel here combines only terms of one sign in
/// double-double arithmetic and rounds once: sinh(a) = (E + E/(E + 1))/2
/// and tanh(a) = E/(E + 2) with E = e^a - 1 (or e^(2a) - 1), cosh(a) =
/// (e^a + e^-a)/2. For large |x|, sinh and cosh are e^|x|/2 taken by
/// lowering the power-of-two scale rather than by halving an overflowed
/// e^|x|, so sinh(710) is the finite 1.117e308 it is, and they overflow only
/// past |x| = 710.47 where the true value leaves the double range.
///
/// `sinh` and `tanh` are odd and return x itself below 2^-26 and 2^-27
/// respectively, where the next term of the series is below half an ulp;
/// `cosh` is even and returns exactly 1 there. `tanh` saturates to exactly
/// ±1 from |x| = 20 (1 - tanh(20) is 8.5e-18, below half the gap under 1).
/// NaN propagates.
double sinh(double x) noexcept;
double cosh(double x) noexcept;
double tanh(double x) noexcept;

/// The natural logarithm. `log(1)` is exactly +0; `log(0)` is -inf; a
/// negative argument yields NaN.
double log(double x) noexcept;

/// The binary logarithm, exact on every power of two down to the subnormal
/// ones — stronger than dividing `log(x)` by ln(2).
double log2(double x) noexcept;

/// The decimal logarithm, exact on every power of ten a double can hold.
double log10(double x) noexcept;

/// x raised to the power y. Deterministic and faithful (one ulp); the
/// exact and special cases (Annex F) are decided algebraically before the
/// kernel runs, including every case a power of two or an exact tie can
/// produce. See `kKernelVersion`.
double pow(double x, double y) noexcept;

/// Sine of `radians`. Non-finite input yields NaN.
double sin(double radians) noexcept;

/// Cosine of `radians`. Non-finite input yields NaN.
double cos(double radians) noexcept;

/// Tangent of `radians`, formed as the quotient of the sine and cosine of
/// one reduced argument carried at twice the working precision, so the
/// quotient is rounded once. Non-finite input yields NaN.
double tan(double radians) noexcept;

/// The arctangent in radians, in [-pi/2, pi/2]. `atan(1)` is the correctly
/// rounded pi/4, `atan(±inf)` the correctly rounded ±pi/2.
double atan(double x) noexcept;

/// The angle of the vector (`x`, `y`) in radians, in (-pi, pi], with the
/// argument order and quadrant conventions of `atan2`. A NaN operand
/// yields NaN; infinities follow the IEEE limiting cases.
double atan2(double y, double x) noexcept;

/// The arcsine in radians, in [-pi/2, pi/2]. NaN outside [-1, 1].
/// `asin(0)` is exactly 0, `asin(±1)` the correctly rounded ±pi/2.
double asin(double x) noexcept;

/// The arccosine in radians, in [0, pi]. NaN outside [-1, 1]. `acos(1)` is
/// exactly 0, `acos(-1)` the correctly rounded pi.
double acos(double x) noexcept;

// -- degrees ------------------------------------------------------------------
//
// Faithful (one ulp) and measured correctly rounded on nearly every
// argument; the reduction modulo 360 and the quadrant folding are exact
// (Sterbenz), so the only error is the series' own. Exact values are
// returned exactly where one exists: 0, 30, 45, 60 and 90 degrees and every
// reflection of them, so every multiple of 90 gives exactly 0 or ±1.

/// Sine of `degrees`. Non-finite input yields NaN.
double sin_deg(double degrees) noexcept;

/// Cosine of `degrees`. Non-finite input yields NaN.
double cos_deg(double degrees) noexcept;

/// Both at once — one reduction, one kernel evaluation, and a pair that is
/// consistent because it comes from one and the same reduced argument.
void sincos_deg(double degrees, double& sin_out, double& cos_out) noexcept;

/// The angle of the vector (`x`, `y`) in degrees, in (-180, 180], with the
/// argument order and quadrant conventions of `atan2`. Exact on the axes
/// and the diagonals (0, ±45, ±90, ±135, 180). A NaN operand yields NaN;
/// infinities follow the IEEE limiting cases.
double atan2_deg(double y, double x) noexcept;

/// The version of the faithful (not correctly-rounded) kernels: `pow` here,
/// the radian and degree trigonometry, and the hyperbolic functions. A correctly
/// rounded function needs no such number — there is only one right answer.
/// A faithful one has two admissible answers wherever the true value sits
/// within an ulp of a boundary, and a better kernel may legitimately pick
/// the other one, which changes bytes in every persisted result that
/// reached it. Bump this in the same change that alters what any faithful
/// kernel returns, never for anything else.
///
/// Version 2: sinh/cosh/tanh became kernels. Before, numeric
/// programs formed them from `exp` differences and returned values that
/// were wrong far beyond an ulp near zero and NaN or +inf for large |x|;
/// every persisted numeric value that reached them changes.
inline constexpr int kKernelVersion = 2;

} // namespace ckplots::math
