// ckplots cplot — locale-independent number formatting (internal, not installed)
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The library's determinism invariant requires byte-identical output on every
// host. Chart text and SVG/PDF coordinates are rendered with printf
// `%f`/`%g`/`%e` conversions, which honour LC_NUMERIC for the decimal
// separator. A process that adopts the user's locale with setlocale(LC_ALL,
// "") under a comma-radix locale (e.g. de_DE.UTF-8) then makes a plain
// snprintf("%.2f", 0.5) yield "0,5" — corrupting label
// text AND the SVG geometry itself (points="12,5,3,5"). These helpers pin the
// "C" locale so output is identical in every locale, and do their own
// rounding so it is identical with every C runtime. The base solves the
// same problem for its own scalar formatting via std::to_chars / strtod_l
// (base/src/format.cpp); this is the printf-shaped equivalent for the
// chart backends.
#pragma once

#include <string>

namespace cplot::detail {

/// snprintf-into-string with printf's format language, formatted by this
/// library rather than the C runtime: the radix is always '.', whatever the
/// process LC_NUMERIC, and every floating conversion (`%f %e %g`, upper case,
/// flags, width and precision, `*` included) is EXACTLY rounded from the
/// binary value through std::to_chars — C runtimes disagree on a halfway case
/// (1.125 at two places: "1.12" or "1.13"), and the library's bytes may not
/// depend on which one a host links. Integers (`%d %i %u %x %X %o` with
/// `l`, `ll`, `z`), `%c`, `%s` and `%%` follow printf. Thread-safe and
/// allocation-only; no locale is consulted.
std::string format_c(const char* fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

/// strtod pinned to the "C" locale: parses a leading double from `str` and,
/// like std::strtod, advances `*end` past the consumed text. Immune to
/// LC_NUMERIC so "1.5" parses to 1.5 in every locale.
double strtod_c(const char* str, char** end);

} // namespace cplot::detail
