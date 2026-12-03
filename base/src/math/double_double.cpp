// ckplots — the public double-double type, out of line
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// Copied from the author's ckmath library (src/num/double_double.cpp, revision 480c3497a459)
// and relicensed under MIT. ckplots keeps this private copy of the
// deterministic kernels it needs instead of depending on that library.
//
// Every operation is one routine of the private dd.hpp, the same code the
// kernels use, compiled here under the strict build (`-ffp-contract=off`) so that no consumer's
// compiler settings can contract a multiply and an add inside it. This file
// adds conversions and nothing else: there is one implementation of each
// operation in the library.
#include "double_double.hpp"

#include <cmath> // isnan
#include <limits>

#include "dd.hpp"
#include "double_double_access.hpp"

namespace ckplots::math {

namespace {

using ckplots::math::detail::Two;

Two two(const DoubleDouble& a) noexcept { return {a.hi(), a.lo()}; }

/// A result of the private routines. Each of them — two-sum, Dekker's
/// product, and every compound operation, which ends in a fast two-sum —
/// returns a normalized pair, so the parts are taken as they are; the
/// oracle checks every result it sees for the invariant.
DoubleDouble from(Two t) noexcept { return ckplots::math::detail::DoubleDoubleAccess::make(t.hi, t.lo); }

} // namespace

DoubleDouble DoubleDouble::sum(double a, double b) noexcept {
    return from(ckplots::math::detail::two_sum(a, b));
}

DoubleDouble DoubleDouble::product(double a, double b) noexcept {
    return from(ckplots::math::detail::two_product(a, b));
}

DoubleDouble DoubleDouble::from_parts(double hi, double lo) noexcept { return sum(hi, lo); }

DoubleDouble& DoubleDouble::operator+=(const DoubleDouble& other) noexcept {
    return *this = *this + other;
}

DoubleDouble& DoubleDouble::operator-=(const DoubleDouble& other) noexcept {
    return *this = *this - other;
}

DoubleDouble& DoubleDouble::operator*=(const DoubleDouble& other) noexcept {
    return *this = *this * other;
}

DoubleDouble& DoubleDouble::operator*=(double other) noexcept { return *this = *this * other; }

DoubleDouble& DoubleDouble::operator/=(const DoubleDouble& other) noexcept {
    return *this = *this / other;
}

DoubleDouble operator-(const DoubleDouble& a) noexcept { return from(ckplots::math::detail::negated(two(a))); }

DoubleDouble abs(const DoubleDouble& a) noexcept { return a.hi() < 0.0 ? -a : a; }

DoubleDouble operator+(const DoubleDouble& a, const DoubleDouble& b) noexcept {
    return from(ckplots::math::detail::dd_add(two(a), two(b)));
}

DoubleDouble operator-(const DoubleDouble& a, const DoubleDouble& b) noexcept {
    return from(ckplots::math::detail::dd_add(two(a), ckplots::math::detail::negated(two(b))));
}

DoubleDouble operator*(const DoubleDouble& a, double b) noexcept {
    return from(ckplots::math::detail::dd_scale(two(a), b));
}

DoubleDouble operator*(double a, const DoubleDouble& b) noexcept {
    return from(ckplots::math::detail::dd_scale(two(b), a));
}

DoubleDouble operator*(const DoubleDouble& a, const DoubleDouble& b) noexcept {
    return from(ckplots::math::detail::dd_mul(two(a), two(b)));
}

DoubleDouble operator/(const DoubleDouble& a, const DoubleDouble& b) noexcept {
    return from(ckplots::math::detail::dd_div(two(a), two(b)));
}

DoubleDouble sqrt(const DoubleDouble& a) noexcept {
    if (a.hi() == 0.0) return DoubleDouble{};
    if (!(a.hi() > 0.0)) return DoubleDouble{std::numeric_limits<double>::quiet_NaN()};
    return from(ckplots::math::detail::dd_sqrt(two(a)));
}

bool operator==(const DoubleDouble& a, const DoubleDouble& b) noexcept {
    return a.hi() == b.hi() && a.lo() == b.lo();
}

std::partial_ordering operator<=>(const DoubleDouble& a, const DoubleDouble& b) noexcept {
    if (std::isnan(a.hi()) || std::isnan(a.lo()) || std::isnan(b.hi()) || std::isnan(b.lo()))
        return std::partial_ordering::unordered;
    if (a.hi() != b.hi()) return a.hi() < b.hi() ? std::partial_ordering::less
                                                 : std::partial_ordering::greater;
    if (a.lo() != b.lo()) return a.lo() < b.lo() ? std::partial_ordering::less
                                                 : std::partial_ordering::greater;
    return std::partial_ordering::equivalent;
}

DoubleDouble sum_of_products(double a, double b, double c, double d) noexcept {
    return from(ckplots::math::detail::dd_add(ckplots::math::detail::two_product(a, b), ckplots::math::detail::two_product(c, d)));
}

DoubleDouble sum_of_products(const DoubleDouble& a, const DoubleDouble& b, const DoubleDouble& c,
                             const DoubleDouble& d) noexcept {
    return from(ckplots::math::detail::dd_add(ckplots::math::detail::dd_mul(two(a), two(b)), ckplots::math::detail::dd_mul(two(c), two(d))));
}

} // namespace ckplots::math
