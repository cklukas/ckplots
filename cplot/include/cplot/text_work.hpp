// ckplots cplot — explicit work ownership for text projection
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <exception>
namespace cplot {
enum class TextWorkRefusal : std::uint8_t { None, BudgetExceeded, Cancelled, UnsupportedOperation };
enum class TextExternalBackend : std::uint8_t { HarfBuzz, FreeType, FileSystem };
struct TextExternalStep {
    TextExternalBackend backend;
    std::uint64_t input_codepoints=0;
    /// Zero means unspecified; nonzero counters are reported only for a
    /// backend build whose private counter policy is verified.
    std::uint64_t buffer_length_limit=0;
    std::uint64_t operation_limit=0;
    std::uint64_t input_bytes=0;
};
/// Borrowed only during synchronous projection. The implementation debits its
/// caller's cumulative work/storage allowance and latches refusal. Owned text
/// loops and allocations consult this sink before doing work, including cache
/// additions. No returned object stores the sink or restarts its allowance.
class TextWork {
public:
    virtual ~TextWork()=default;
    virtual bool debit(std::uint64_t nodes,std::uint64_t storage_bytes) noexcept=0;
    virtual TextWorkRefusal refusal() const noexcept=0;
    virtual void refuse(TextWorkRefusal reason) noexcept=0;
    /// Admit one synchronous third-party step. These limits describe the
    /// bundled backend's specific counters, not a hard cap on all external
    /// allocation or wall time. FileSystem steps include synchronous standard-library
    /// stream/discovery internals, whose internal allocations are external to
    /// owned text containers. Cancellation is observed at entry/exit and,
    /// where supported, backend message boundaries. The sink may decline it.
    virtual bool external_step(const TextExternalStep& step) noexcept {
        (void)step;return debit(1,0);
    }
};
/// A synchronous scope for library-owned text allocations. Nested scopes
/// restore the preceding sink; returned containers never retain a sink.
class TextWorkScope final {
public:
    explicit TextWorkScope(TextWork& work) noexcept : previous_(current_) {
        current_=&work;
    }
    ~TextWorkScope() { current_=previous_; }
    TextWorkScope(const TextWorkScope&)=delete;
    TextWorkScope& operator=(const TextWorkScope&)=delete;
    static TextWork* current() noexcept { return current_; }
private:
    TextWork* previous_;
    inline static thread_local TextWork* current_=nullptr;
};
class TextWorkError final : public std::exception {
public:
    explicit TextWorkError(TextWorkRefusal reason) noexcept:reason_(reason){}
    TextWorkRefusal reason() const noexcept{return reason_;}
    const char* what() const noexcept override {
        if(reason_==TextWorkRefusal::UnsupportedOperation)return "operation has no bounded text-storage implementation";
        return reason_==TextWorkRefusal::Cancelled?"text projection cancelled":"text projection allowance exhausted";
    }
private:TextWorkRefusal reason_;
};
/// Outline and font-subset export still own ordinary output containers.
/// They refuse before entering that implementation when text work is active;
/// unlimited export callers retain their existing behavior.
inline void text_require_unlimited_output() {
    if (TextWork* work=TextWorkScope::current()) {
        if(work->refusal()==TextWorkRefusal::None)
            work->refuse(TextWorkRefusal::UnsupportedOperation);
        throw TextWorkError(work->refusal());
    }
}
inline void text_work_debit(std::uint64_t nodes,std::uint64_t bytes=0) {
    if (TextWork* work=TextWorkScope::current();work && !work->debit(nodes,bytes)) {
        TextWorkRefusal reason=work->refusal();
        if (reason==TextWorkRefusal::None) {
            reason=TextWorkRefusal::BudgetExceeded;
            work->refuse(reason);
        }
        throw TextWorkError(reason);
    }
}
inline void text_external_step(const TextExternalStep& step) {
    if (TextWork* work=TextWorkScope::current();work && !work->external_step(step)) {
        TextWorkRefusal reason=work->refusal();
        if (reason==TextWorkRefusal::None) {
            reason=TextWorkRefusal::BudgetExceeded;work->refuse(reason);
        }
        throw TextWorkError(reason);
    }
}

}
