// ckplots — what a call takes: steps, and memory from the heap
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The bounds tests replace the global operator new by one that keeps count
// (work_meter.cpp), and count the steps of the library (work_count.hpp). Both
// are the same on a busy machine, which the time is not.
#pragma once

#include <cstddef>
#include <functional>
#include <string>

#include "work_count.hpp"

namespace ckplots_bounds {

/// Bytes in use now, and the most there were since the last reset_peak().
std::size_t heap_in_use();
std::size_t heap_peak();
void reset_peak();

struct Work {
    double megasteps = 0.0;  ///< million steps, see work_count.hpp
    double megabytes = 0.0;  ///< the most that was in use at one time, beyond what was before
};

/// Prints `work` when CKPLOTS_SHOW_WORK is set.
void show(const Work& work);

inline Work work_of(const std::function<void()>& call) {
    const std::size_t before = heap_in_use();
    reset_peak();
    start_count();
    call();
    const Work work{megasteps(), static_cast<double>(heap_peak() - before) / 1e6};
    show(work);
    return work;
}

/// `count` pieces made by `piece(i)`, one after the other.
template <class Piece>
std::string repeated(int count, Piece piece) {
    std::string out;
    for (int i = 0; i < count; ++i) out += piece(i);
    return out;
}

} // namespace ckplots_bounds
