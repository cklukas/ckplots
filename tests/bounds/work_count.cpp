// ckplots — how much work the library does: the counter
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#include "work_count.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

constexpr std::uint64_t kHopeless = 20'000'000'000; // a minute or two

std::uint64_t steps = 0;

} // namespace

// The compiler puts a call to this function into every branch of the library.
// This file is not compiled that way, or it would call itself.
extern "C" void __sanitizer_cov_trace_pc();
extern "C" void __sanitizer_cov_trace_pc() {
    if (++steps < kHopeless) return;
    std::fprintf(stderr, "stopped: the library does not come to an end (%.0f million steps)\n",
                 ckplots_bounds::megasteps());
    std::abort();
}

// Searching, comparing and copying happen in the C library, which has no
// counter in it. A search of the whole text at every character would look like
// a few steps. So the program brings its own four functions for that, and each
// 16 bytes are a step. Sanitizers bring theirs, and keep them.
#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(memory_sanitizer) || __has_feature(thread_sanitizer)
#define CKPLOTS_SANITIZED
#endif
#endif
#if !defined(_MSC_VER) && !defined(CKPLOTS_SANITIZED) && !defined(__SANITIZE_ADDRESS__) && \
    !defined(__SANITIZE_THREAD__)

#define CKPLOTS_STRING(x) #x
#define CKPLOTS_LABEL(prefix, name) CKPLOTS_STRING(prefix) name
#define CKPLOTS_INSTEAD_OF(name) __asm__(CKPLOTS_LABEL(__USER_LABEL_PREFIX__, name))
/// Keeps the compiler from making a call to the same function out of the loop.
#define CKPLOTS_KEEP_LOOP() __asm__ volatile("" ::: "memory")

extern "C" {
void* ckplots_find(const void*, int, std::size_t) CKPLOTS_INSTEAD_OF("memchr");
int ckplots_compare(const void*, const void*, std::size_t) CKPLOTS_INSTEAD_OF("memcmp");
void* ckplots_copy(void*, const void*, std::size_t) CKPLOTS_INSTEAD_OF("memcpy");
void* ckplots_move(void*, const void*, std::size_t) CKPLOTS_INSTEAD_OF("memmove");

void* ckplots_find(const void* in, int value, std::size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(in);
    std::size_t i = 0;
    while (i < size && bytes[i] != static_cast<unsigned char>(value)) ++i;
    steps += i / 16;
    return i < size ? const_cast<unsigned char*>(bytes + i) : nullptr;
}

int ckplots_compare(const void* a, const void* b, std::size_t size) {
    const auto* left = static_cast<const unsigned char*>(a);
    const auto* right = static_cast<const unsigned char*>(b);
    std::size_t i = 0;
    while (i < size && left[i] == right[i]) ++i;
    steps += i / 16;
    return i < size ? static_cast<int>(left[i]) - static_cast<int>(right[i]) : 0;
}

void* ckplots_move(void* to, const void* from, std::size_t size) {
    auto* out = static_cast<unsigned char*>(to);
    const auto* in = static_cast<const unsigned char*>(from);
    steps += size / 16;
    if (reinterpret_cast<std::uintptr_t>(out) <= reinterpret_cast<std::uintptr_t>(in))
        for (std::size_t i = 0; i < size; ++i) {
            out[i] = in[i];
            CKPLOTS_KEEP_LOOP();
        }
    else
        for (std::size_t i = size; i > 0; --i) {
            out[i - 1] = in[i - 1];
            CKPLOTS_KEEP_LOOP();
        }
    return to;
}

void* ckplots_copy(void* to, const void* from, std::size_t size) { return ckplots_move(to, from, size); }
}

#endif

namespace ckplots_bounds {

double megasteps() { return static_cast<double>(steps) / 1e6; }

void start_count() { steps = 0; }

} // namespace ckplots_bounds
