// ckplots cplot — professional charts for modern C++
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

namespace cplot {

/// One axis tick: position in data space plus rendered label.
struct Tick {
    double value = 0.0;
    std::string label;
    bool minor = false;
};

/// A resolved tick set for an axis.
struct TickSet {
    std::vector<Tick> ticks;       ///< major ticks with labels
    std::vector<double> minor;     ///< minor tick positions (no labels)
    double step = 0.0;             ///< major step (linear scales)
};

namespace detail {

/// "Nice" rounded interval covering [lo, hi].
struct NiceRange {
    double lo = 0.0;
    double hi = 1.0;
    double step = 1.0;
};

/// The most ticks a caller can ask an axis for. More would only print labels
/// over one another, and each costs scene items.
inline constexpr int kMaxTargetTicks = 200;

/// Choose a nice step for the given raw interval targeting ~target_count ticks.
double nice_step(double range, int target_count);

/// Expand [lo, hi] to nice tick boundaries. Data that is constant to within
/// rounding error (1e-13 of its magnitude) is given a tenth of its own size
/// around it; any wider spread is resolved, however small its numbers are.
NiceRange nice_range(double lo, double hi, int target_count);

/// Generate linear major/minor ticks covering [lo, hi] (inclusive, with tolerance).
/// If format is non-empty it is used as a number format for labels (see
/// format_with); otherwise the labels are tick_labels().
TickSet linear_ticks(double lo, double hi, int target_count, const std::string& format,
                     bool minor_ticks);

/// Generate log ticks for [lo, hi] in data space (lo > 0) at the given
/// base (10 for log10, 2 for log2, e for natural log). Base-10 keeps its
/// decimal 2·/5· sub-labels and 2..9 minor ticks; other bases place ticks
/// only at integer powers of the base. A range too narrow to hold two such
/// ticks is given evenly spaced ones; a range of very many powers labels
/// every second, fifth, ... of them. Throws cplot::Error when the range is
/// not positive.
TickSet log_ticks(double lo, double hi, const std::string& format, bool minor_ticks,
                  double base = 10.0);

/// Generate symmetric-log ticks for [lo, hi] with linear threshold
/// `linthresh`: zero, ±linthresh, and base-10 decades beyond, so a signed
/// range crossing zero gets legible, deterministic ticks.
TickSet symlog_ticks(double lo, double hi, double linthresh, const std::string& format,
                     bool minor_ticks);

/// Labels for ticks that lie on a grid of `step`: together exact enough to
/// tell every tick from its neighbour, in one notation for the whole axis.
/// Numbers of a million and more, or below 0.0001, are written with an
/// exponent while that is short ("2e+06"), and in full otherwise
/// ("1000001").
std::vector<std::string> tick_labels(const std::vector<double>& values, double step);

/// Labels for values that lie on no grid (fixed ticks, the ends of a colour
/// bar): each as format_value() writes it, with as many more digits as it
/// takes to tell neighbours apart.
std::vector<std::string> value_labels(const std::vector<double>& values);

/// One tick value on a grid of `step`, as tick_labels() writes it; a step of
/// 0 means the value lies on no grid, which is format_value().
std::string format_tick_value(double value, double step);

/// A measured value as a label: six significant digits, more only where the
/// integer part has more, trailing zeros dropped (12.5, 0.25, 1234567).
/// Magnitudes below 0.0001 or from 1e15 on use an exponent, as do round
/// millions ("2e+06").
std::string format_value(double value);

/// Format a number with a caller's format: a printf format holding one
/// conversion ("%.1f", "$%.2f", "%d"), its brace form ("{:.1f} km"), or the
/// word "compact" (1.2k). Throws cplot::Error naming the fault for any other
/// text; user text never reaches the C library's printf.
std::string format_with(const std::string& format, double value);

/// Generate date/time ticks for [lo, hi] given as Unix timestamps (UTC).
/// Chooses a calendar-aware step (fractions of a second → years). If format is
/// non-empty it is used as an strftime format for labels. Throws cplot::Error
/// for instants outside the years -9999 to 9999.
TickSet datetime_ticks(double lo, double hi, int target_count, const std::string& format);

/// Format a Unix timestamp with an strftime format (UTC, English names; the
/// same text on every platform). Throws cplot::Error for an unknown
/// conversion or an instant outside the years -9999 to 9999.
std::string format_datetime(double timestamp, const std::string& format);

} // namespace detail

} // namespace cplot
