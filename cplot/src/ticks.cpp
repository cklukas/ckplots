// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "cplot/ticks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include <cworks/app_error.hpp>

#include "calendar_time.hpp"
#include "cplot/error.hpp"
#include "decade.hpp"
#include "format_c.hpp"
#include "number_format.hpp"
#include "reach.hpp"

namespace cplot::detail {

namespace {

constexpr double kEps = 1e-9;

/// Spread below which data counts as one value: accumulated rounding error
/// stays well under it, and a double still resolves a thousand steps in it.
constexpr double kConstantSpread = 1e-13;

/// Hard stop of every tick loop, far above what kMaxTargetTicks produces.
constexpr int kMaxTicks = 1000;

/// The multiple of `step` at or above `value` (or below it), as a whole
/// number, forgiving the rounding error of the division.
double steps_up(double value, double step) {
    const double q = value / step;
    return std::ceil(q - std::max(kEps, std::abs(q) * 4e-16));
}
double steps_down(double value, double step) {
    const double q = value / step;
    return std::floor(q + std::max(kEps, std::abs(q) * 4e-16));
}

/// Decimals needed to print a value that lives on a grid of `step`.
///
/// This is `ceil(-log10(step))` with the logarithm taken out: the answer is
/// the negated decade of the step, and asking libm for a decade that a
/// `ceil` then turns into an integer is exactly the pattern decade.hpp
/// exists to remove — one ulp either way relabels every tick on the axis.
int decimals_for_step(double step) {
    if (!(step > 0) || !std::isfinite(step)) return 0;
    return std::max(-decade_floor(step), 0);
}

std::string trim_number(std::string s) {
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

std::string fixed_label(double value, int decimals) {
    return value == 0.0 ? "0" : trim_number(format_c("%.*f", decimals, value));
}

/// Exponent notation with at most `digits` significant digits, trailing
/// zeros dropped: 1.5e-13.
std::string scientific_label(double value, int digits) {
    if (value == 0.0) return "0";
    std::string s = format_c("%.*e", std::clamp(digits, 1, 17) - 1, value);
    const std::size_t e = s.find('e');
    return trim_number(s.substr(0, e)) + s.substr(e);
}

/// Values this large read better with an exponent, when it is a short one.
constexpr double kLargeLabel = 1e6;
constexpr double kSmallLabel = 1e-4;
/// From here on an integer is written with an exponent in any case.
constexpr double kLongLabel = 1e15;

bool wants_exponent(double value) {
    const double a = std::abs(value);
    return value != 0.0 && (a >= kLargeLabel || a < kSmallLabel);
}

} // namespace

double nice_step(double range, int target_count) {
    target_count = std::clamp(target_count, 2, kMaxTargetTicks);
    if (!(range > 0) || !std::isfinite(range)) return 1.0;
    const double raw = range / target_count;
    if (!(raw > 0)) return 1.0; // the quotient underflowed; no decade exists
    // THE decade decision of the chart engine, and the reason decade.hpp
    // exists: the ladder below amplifies one ulp in `mag` into a different
    // factor, hence a different step, tick count, axis domain and label set.
    // Real ranges land on its boundaries exactly — 30 across 10 ticks gives
    // raw == 3.0 — so `mag` must be the same double everywhere by
    // construction, not by the local libm's choice of rounding.
    const double mag = ckplots::math::pow10(ckplots::math::floor_log10(raw));
    const double norm = raw / mag; // in [1, 10)
    double factor;
    if (norm < 1.5)
        factor = 1.0;
    else if (norm < 3.0)
        factor = 2.0;
    else if (norm < 7.0)
        factor = 5.0;
    else
        factor = 10.0;
    return factor * mag;
}

NiceRange nice_range(double lo, double hi, int target_count) {
    if (!std::isfinite(hi - lo)) return {0.0, 1.0, 0.2};
    if (lo > hi) std::swap(lo, hi);
    const double magnitude = std::max(std::abs(lo), std::abs(hi));
    if (magnitude < kNegligible) {
        lo = -1.0;
        hi = 1.0;
    } else if (hi - lo <= magnitude * kConstantSpread) {
        // Constant data: expand around the value, by its own size.
        lo -= magnitude * 0.1;
        hi += magnitude * 0.1;
    }
    const double step = nice_step(hi - lo, target_count);
    NiceRange r;
    r.step = step;
    r.lo = steps_down(lo, step) * step;
    r.hi = steps_up(hi, step) * step;
    return r;
}

std::string format_value(double value) {
    if (value == 0.0) return "0";
    if (!std::isfinite(value)) return format_c("%g", value);
    constexpr int kDigits = 6;
    const double a = std::abs(value);
    if (wants_exponent(value)) {
        // A round number stays short; one with more digits is written out
        // rather than losing them.
        const std::string rounded = scientific_label(value, 4);
        if (a < kSmallLabel || a >= kLongLabel) return scientific_label(value, kDigits);
        if (std::abs(strtod_c(rounded.c_str(), nullptr) - value) <= a * 1e-12) return rounded;
        return fixed_label(value, 0);
    }
    return fixed_label(value, std::max(0, kDigits - 1 - decade_floor(a)));
}

std::vector<std::string> tick_labels(const std::vector<double>& values, double step) {
    std::vector<std::string> labels;
    labels.reserve(values.size());
    if (!(step > 0.0) || !std::isfinite(step)) {
        for (const double v : values) labels.push_back(format_value(v));
        return labels;
    }
    const int decimals = decimals_for_step(step);
    double largest = 0.0;
    bool exponents = false; // some label would carry an exponent
    int digits = 1;         // significant digits those labels need
    for (const double v : values) {
        if (!std::isfinite(v)) continue;
        largest = std::max(largest, std::abs(v));
        if (!wants_exponent(v)) continue;
        exponents = true;
        digits = std::max(digits, decade_floor(std::abs(v)) - decade_floor(step) + 1);
    }
    // Four digits keep "1.25e+06" shorter than the number written out.
    const bool short_exponents = digits <= 4;
    const bool in_full = exponents && !short_exponents && largest < kLongLabel &&
                         largest >= kSmallLabel;
    const bool all_exponents = exponents && !short_exponents && !in_full;
    const int all_digits =
        largest > 0.0 ? std::max(1, decade_floor(largest) - decade_floor(step) + 1) : 1;
    for (const double v : values) {
        if (!std::isfinite(v)) labels.push_back(format_value(v));
        else if (all_exponents) labels.push_back(scientific_label(v, all_digits));
        else if (!in_full && wants_exponent(v)) labels.push_back(scientific_label(v, digits));
        else labels.push_back(fixed_label(v, decimals));
    }
    return labels;
}

std::vector<std::string> value_labels(const std::vector<double>& values) {
    std::vector<std::string> labels;
    labels.reserve(values.size());
    for (const double v : values) labels.push_back(format_value(v));
    // Neighbours whose six digits agree although the values differ: write
    // the decimals their distance needs.
    std::vector<double> sorted;
    for (const double v : values)
        if (std::isfinite(v)) sorted.push_back(v);
    std::sort(sorted.begin(), sorted.end());
    double gap = std::numeric_limits<double>::infinity();
    for (std::size_t i = 1; i < sorted.size(); ++i)
        if (sorted[i] > sorted[i - 1] && format_value(sorted[i]) == format_value(sorted[i - 1]))
            gap = std::min(gap, sorted[i] - sorted[i - 1]);
    if (!std::isfinite(gap)) return labels;
    const int decimals = decimals_for_step(gap) + 1;
    const bool fixed = std::abs(sorted.front()) < kLongLabel &&
                       std::abs(sorted.back()) < kLongLabel && decimals <= 17;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (!std::isfinite(values[i])) continue;
        labels[i] = fixed ? fixed_label(values[i], decimals) : scientific_label(values[i], 17);
    }
    return labels;
}

std::string format_tick_value(double value, double step) {
    return tick_labels({value}, step).front();
}

std::string format_with(const std::string& format, double value) {
    return parse_number_format(format)(value);
}

namespace {

/// Label every major tick: with the caller's format, or on the grid of
/// `step` (0: on no grid).
void label_ticks(TickSet& set, const std::string& format, double step) {
    if (!format.empty()) {
        const NumberFormat number = parse_number_format(format);
        for (Tick& t : set.ticks) t.label = number(t.value);
        return;
    }
    std::vector<double> values;
    values.reserve(set.ticks.size());
    for (const Tick& t : set.ticks) values.push_back(t.value);
    std::vector<std::string> labels = step > 0.0 ? tick_labels(values, step) : value_labels(values);
    for (std::size_t i = 0; i < labels.size(); ++i) set.ticks[i].label = std::move(labels[i]);
}

} // namespace

TickSet linear_ticks(double lo, double hi, int target_count, const std::string& format,
                     bool minor_ticks) {
    TickSet set;
    // Two finite ends may still be farther apart than a number can say.
    if (!std::isfinite(hi - lo)) return set;
    if (lo > hi) std::swap(lo, hi);
    const double step = nice_step(hi - lo, target_count);
    set.step = step;
    // Each tick is a whole multiple of the step, computed from its number:
    // adding the step up would drift, and would stop moving altogether where
    // the values are large against it.
    const double first = steps_up(lo, step);
    for (int i = 0; i < kMaxTicks; ++i) {
        const double value = (first + i) * step;
        if (value > hi + step * 1e-6) break;
        set.ticks.push_back({value, {}, false});
    }
    label_ticks(set, format, step);
    if (minor_ticks && !set.ticks.empty()) {
        const double minor_step = step / 5.0;
        const double minor_first = steps_up(lo, minor_step);
        for (int i = 0; i < kMaxTicks * 5; ++i) {
            const double number = minor_first + i;
            const double value = number * minor_step;
            if (value > hi + step * 1e-6) break;
            // Every fifth coincides with a major tick.
            if (std::fmod(number, 5.0) == 0.0) continue;
            set.minor.push_back(value);
        }
    }
    return set;
}

namespace {

/// Every how many powers a log axis over `decades` of them is labelled.
int decade_stride(int decades) {
    constexpr int kMaxLabelled = 24;
    for (const int stride : {1, 2, 5, 10, 20, 50})
        if (decades / stride <= kMaxLabelled) return stride;
    return 100;
}

/// True for a power that carries a label at this stride: counted from 1, so
/// 1e0 is always among them.
bool on_stride(int exponent, int stride) { return exponent % stride == 0; }

} // namespace

TickSet log_ticks(double lo, double hi, const std::string& format, bool minor_ticks,
                  double base) {
    TickSet set;
    if (lo > hi) std::swap(lo, hi);
    if (!(lo > 0.0) || !std::isfinite(hi))
        throw Error(cworks::validation_failed("a log axis needs a finite range above zero"));
    if (!(base > 1.0)) base = 10.0;
    const bool decimal = base == 10.0; // keep the base-10 look exactly
    // How many decades the axis spans is a discrete decision — it fixes the
    // number of ticks — so it is settled by comparison against the decade
    // boundaries rather than by flooring a logarithm (see decade.hpp).
    const int e_lo = decade_floor(lo, base);
    const int e_hi = decade_ceil(hi, base);
    const int decades = e_hi - e_lo;
    const int stride = decade_stride(decades);

    const double tol_lo = lo * (1.0 - 1e-9);
    const double tol_hi = hi * (1.0 + 1e-9);
    const auto inside = [&](double v) { return v >= tol_lo && v <= tol_hi; };
    for (int e = e_lo; e <= e_hi; ++e) {
        const double decade = decade_value(e, base);
        if (inside(decade)) {
            if (on_stride(e, stride)) set.ticks.push_back({decade, {}, false});
            else set.minor.push_back(decade);
        }
        if (stride > 1) continue; // no room between the powers either
        if (decimal && decades <= 1) {
            // Few decades: label 2 and 5 as well.
            for (double m : {2.0, 5.0})
                if (inside(m * decade)) set.ticks.push_back({m * decade, {}, false});
        }
        if (decimal && (minor_ticks || decades <= 6)) {
            for (int m = 2; m <= 9; ++m)
                if (inside(m * decade)) set.minor.push_back(m * decade);
        } else if (!decimal && minor_ticks) {
            // Non-decimal bases: minor ticks at the integer multiples that
            // fall below the next power (e.g. 3·, 5·, 7· for base 2).
            for (int m = 2; static_cast<double>(m) < base + 0.5; ++m)
                if (inside(m * decade)) set.minor.push_back(m * decade);
        }
    }
    // A stated range inside one decade can hold a single power or none; an
    // axis needs two labelled values to be read, so it is divided evenly.
    if (set.ticks.size() < 2 && hi > lo) return linear_ticks(lo, hi, 5, format, minor_ticks);
    std::sort(set.ticks.begin(), set.ticks.end(),
              [](const Tick& a, const Tick& b) { return a.value < b.value; });
    std::sort(set.minor.begin(), set.minor.end());
    // Remove minor positions that duplicate major ticks.
    std::erase_if(set.minor, [&](double v) {
        return std::any_of(set.ticks.begin(), set.ticks.end(),
                           [&](const Tick& t) { return std::abs(v - t.value) <= v * 1e-9; });
    });
    label_ticks(set, format, 0.0);
    return set;
}

TickSet symlog_ticks(double lo, double hi, double linthresh, const std::string& format,
                     bool minor_ticks) {
    TickSet set;
    if (!std::isfinite(lo) || !std::isfinite(hi)) return set;
    if (lo > hi) std::swap(lo, hi);
    if (!(linthresh > 0) || !std::isfinite(linthresh)) linthresh = 1.0;

    const double tolerance = std::max((hi - lo) * 1e-12, 0.0);
    const auto inside = [&](double v) {
        return v >= lo - std::abs(lo) * 1e-9 - tolerance &&
               v <= hi + std::abs(hi) * 1e-9 + tolerance;
    };
    const auto add_major = [&](double v) {
        if (inside(v)) set.ticks.push_back({v, {}, false});
    };

    add_major(0.0);
    add_major(linthresh);
    add_major(-linthresh);
    // Base-10 decades on the positive and negative log-compressed wings,
    // thinned together so both sides carry the same magnitudes.
    const double reach = std::max(std::abs(lo), std::abs(hi));
    int decades = 0;
    for (double d = linthresh * 10.0; d <= reach * (1.0 + 1e-9) && decades < 700; d *= 10.0)
        ++decades;
    const int stride = decade_stride(decades * 2);
    double d = linthresh;
    for (int k = 1; k <= decades; ++k) {
        d *= 10.0;
        for (const double sign : {1.0, -1.0}) {
            if (on_stride(k, stride)) add_major(sign * d);
            else if (inside(sign * d)) set.minor.push_back(sign * d);
            if (!minor_ticks || stride > 1) continue;
            for (int m = 2; m <= 9; ++m) {
                const double v = sign * m * (d / 10.0);
                if (std::abs(v) > linthresh && inside(v)) set.minor.push_back(v);
            }
        }
    }
    // All of the range inside the linear core: it is a linear axis.
    if (set.ticks.size() < 2 && hi > lo) return linear_ticks(lo, hi, 5, format, minor_ticks);
    std::sort(set.ticks.begin(), set.ticks.end(),
              [](const Tick& a, const Tick& b) { return a.value < b.value; });
    std::sort(set.minor.begin(), set.minor.end());
    label_ticks(set, format, 0.0);
    return set;
}

// -- date/time ticks -----------------------------------------------------------

std::string format_datetime(double timestamp, const std::string& format) {
    return format_civil(civil_time(timestamp), format);
}

namespace {

/// Ticks closer together than a second: the clock time with the decimals the
/// step needs. A timestamp near today resolves a quarter of a microsecond, so
/// more than six decimals would be noise.
TickSet subsecond_ticks(double lo, double hi, int target_count, const std::string& format) {
    TickSet set = linear_ticks(lo, hi, target_count, {}, false);
    const int decimals = std::min(decimals_for_step(set.step), 6);
    for (Tick& t : set.ticks) {
        if (!format.empty()) {
            t.label = format_datetime(t.value, format);
            continue;
        }
        // Round to the shown decimals first, so 11.9999999 is not cut to 11.
        const double unit = ckplots::math::pow10(-decimals);
        const CivilTime time = civil_time(t.value + unit / 2.0);
        const double shown = std::floor(time.fraction / unit) * unit;
        t.label = format_civil(time, "%H:%M:%S") + format_c("%.*f", decimals, shown).substr(1);
    }
    return set;
}

} // namespace

TickSet datetime_ticks(double lo, double hi, int target_count, const std::string& format) {
    TickSet set;
    if (lo > hi) std::swap(lo, hi);
    const CivilTime start = civil_time(lo);
    civil_time(hi); // the same range check for the far end
    const double span = hi - lo;
    target_count = std::clamp(target_count, 2, kMaxTargetTicks);
    const double target_step = span / target_count;
    if (target_step > 0.0 && target_step < 0.5)
        return subsecond_ticks(lo, hi, target_count, format);

    // Fixed-length units in seconds, with allowed step multiples.
    struct Unit {
        double seconds;
        std::array<int, 6> steps; // 0 ends the list
        const char* fmt;
    };
    static constexpr std::array<Unit, 4> units = {{
        {1.0, {1, 2, 5, 10, 15, 30}, "%H:%M:%S"},
        {60.0, {1, 2, 5, 10, 15, 30}, "%H:%M"},
        {3600.0, {1, 2, 3, 6, 12, 0}, "%H:%M"},
        {86400.0, {1, 2, 7, 14, 0, 0}, "%Y-%m-%d"},
    }};

    // Months / years need calendar stepping.
    if (target_step >= 86400.0 * 20.0) {
        const bool years = target_step >= 86400.0 * 365.0 * 0.8;
        const std::string fmt = !format.empty() ? format : years ? "%Y" : "%Y-%m";
        int month = 1; // the first tick's month, counted from January of start.year
        int step = 0;  // in months
        if (years) {
            const double yspan = span / (86400.0 * 365.25);
            step = 12 * std::max(1, static_cast<int>(nice_step(yspan, target_count)));
        } else {
            const double mspan = span / (86400.0 * 30.44);
            step = 6;
            for (const int s : {1, 2, 3, 6}) {
                if (mspan / s <= target_count + 1) {
                    step = s;
                    break;
                }
            }
            month = (start.month - 1) / step * step + 1;
        }
        for (int i = 0; i < kMaxTicks; ++i, month += step) {
            const double v = civil_midnight(start.year, month, 1);
            if (v > hi + 1.0 || v > kMaxTimestamp) break;
            if (v >= lo - 1.0) set.ticks.push_back({v, format_datetime(v, fmt), false});
        }
        return set;
    }

    // Fixed-length units: the smallest step that is at least the target.
    const Unit* unit = &units.back();
    int step = 14;
    bool found = false;
    for (const Unit& u : units) {
        for (const int s : u.steps) {
            if (s == 0 || target_step > u.seconds * s) continue;
            unit = &u;
            step = s;
            found = true;
            break;
        }
        if (found) break;
    }

    const double step_seconds = unit->seconds * step;
    // Align the first tick to a unit boundary.
    double first = 0.0;
    if (unit->seconds >= 86400.0) {
        first = civil_midnight(start.year, start.month, start.day);
        if (first < lo - 1e-9) first += step_seconds;
    } else {
        first = std::ceil(lo / step_seconds) * step_seconds;
    }

    // If days span multiple months the label needs the date; short spans
    // crossing midnight need day context too.
    std::string fmt = format.empty() ? unit->fmt : format;
    if (format.empty() && unit->seconds < 86400.0 && span > 86400.0) fmt = "%m-%d %H:%M";

    for (int i = 0; i < kMaxTicks; ++i) {
        const double v = first + i * step_seconds;
        if (v > hi + step_seconds * 1e-6 || v > kMaxTimestamp) break;
        set.ticks.push_back({v, format_datetime(v, fmt), false});
    }
    set.step = step_seconds;
    return set;
}

} // namespace cplot::detail
