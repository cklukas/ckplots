// ckplots — what a call takes: time, and memory from the heap
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The bounds tests replace the global operator new by one that keeps count
// (work_meter.cpp). Unlike the time, the memory a call takes is the same on a
// busy machine, so its limits can be close.
#pragma once

#include <cstddef>
#include <ctime>
#include <functional>
#include <string>

namespace ckplots_bounds {

/// Bytes in use now, and the most there were since the last reset_peak().
std::size_t heap_in_use();
std::size_t heap_peak();
void reset_peak();

struct Work {
    double seconds = 0.0;    ///< of the processor, so other programs do not count (on Windows they do)
    double megabytes = 0.0;  ///< the most that was in use at one time, beyond what was before
};

inline Work work_of(const std::function<void()>& call) {
    const std::size_t before = heap_in_use();
    reset_peak();
    const std::clock_t started = std::clock();
    call();
    return {static_cast<double>(std::clock() - started) / CLOCKS_PER_SEC,
            static_cast<double>(heap_peak() - before) / 1e6};
}

/// `count` pieces made by `piece(i)`, one after the other.
template <class Piece>
std::string repeated(int count, Piece piece) {
    std::string out;
    for (int i = 0; i < count; ++i) out += piece(i);
    return out;
}

} // namespace ckplots_bounds
