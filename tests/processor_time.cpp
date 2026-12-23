// ckplots — the time a test takes, without that of other programs
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "processor_time.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <ctime>
#endif

namespace ckplots_test {

double processor_seconds() {
#if defined(_WIN32)
    // std::clock() gives the time that has passed, in which other programs ran as well.
    FILETIME created, ended, system, user;
    if (GetProcessTimes(GetCurrentProcess(), &created, &ended, &system, &user) == 0) return 0.0;
    const auto seconds = [](const FILETIME& time) { // counted in steps of 100 ns
        return (static_cast<double>(time.dwHighDateTime) * 4294967296.0 +
                static_cast<double>(time.dwLowDateTime)) * 1e-7;
    };
    return seconds(system) + seconds(user);
#else
    return static_cast<double>(std::clock()) / CLOCKS_PER_SEC;
#endif
}

} // namespace ckplots_test
