// ckplots — how much work the library does, counted instead of timed
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The tests in this directory use a copy of the library whose every branch
// calls a counter (-fsanitize-coverage=trace-pc; tests/CMakeLists.txt). The
// number of these steps depends on the input and a little on the compiler. It
// does not depend on the machine, or on what else that has to do. (Where a
// table is ordered by addresses, it can change by a thousandth.) GCC counts two
// to three times as many as Clang; the limits in the tests are about two and a
// half times what GCC counts. Set CKPLOTS_SHOW_WORK to see the numbers.
#pragma once

namespace ckplots_bounds {

/// Million steps the library has taken since the last start_count(). Always 0
/// where the compiler cannot count them (CKPLOTS_COUNTS_STEPS is not defined):
/// Microsoft's.
double megasteps();

/// Counts from 0 again. When the library takes far more steps than any test
/// allows, the program ends with a message: a lost limit could let it run for
/// hours.
void start_count();

} // namespace ckplots_bounds
