// ckplots — what a call takes: the counting operator new
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "work_meter.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>

namespace {

std::atomic<std::size_t> in_use{0};
std::atomic<std::size_t> peak{0};

/// In front of every block its size, in as much room as operator new promises
/// to align to, which can be more than std::max_align_t needs.
constexpr std::size_t kHead = __STDCPP_DEFAULT_NEW_ALIGNMENT__ < sizeof(std::size_t)
                                  ? sizeof(std::size_t)
                                  : __STDCPP_DEFAULT_NEW_ALIGNMENT__;

void* take(std::size_t size) noexcept {
    void* const block = std::malloc(size + kHead);
    if (block == nullptr) return nullptr;
    *static_cast<std::size_t*>(block) = size;
    const std::size_t now = in_use.fetch_add(size) + size;
    std::size_t most = peak.load();
    while (most < now && !peak.compare_exchange_weak(most, now)) {
    }
    return static_cast<char*>(block) + kHead;
}

void give_back(void* memory) noexcept {
    if (memory == nullptr) return;
    void* const block = static_cast<char*>(memory) - kHead;
    in_use.fetch_sub(*static_cast<std::size_t*>(block));
    std::free(block);
}

} // namespace

void* operator new(std::size_t size) {
    if (void* const memory = take(size)) return memory;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    if (void* const memory = take(size)) return memory;
    throw std::bad_alloc();
}
void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return take(size); }
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return take(size); }
void operator delete(void* memory) noexcept { give_back(memory); }
void operator delete[](void* memory) noexcept { give_back(memory); }
void operator delete(void* memory, std::size_t) noexcept { give_back(memory); }
void operator delete[](void* memory, std::size_t) noexcept { give_back(memory); }
void operator delete(void* memory, const std::nothrow_t&) noexcept { give_back(memory); }
void operator delete[](void* memory, const std::nothrow_t&) noexcept { give_back(memory); }

namespace ckplots_bounds {

std::size_t heap_in_use() { return in_use.load(); }
std::size_t heap_peak() { return peak.load(); }
void reset_peak() { peak.store(in_use.load()); }

void show(const Work& work) {
    if (std::getenv("CKPLOTS_SHOW_WORK") == nullptr) return;
    std::fprintf(stderr, "    %.3f million steps, %.1f MB\n", work.megasteps, work.megabytes);
}

} // namespace ckplots_bounds
