// ckplots — the time a test takes, without that of other programs
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once

namespace ckplots_test {

/// Seconds of the processor this program has used so far. A limit on them
/// holds on a busy machine too, where the time that passes says little.
double processor_seconds();

} // namespace ckplots_test
