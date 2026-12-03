// cworks — cooperative cancellation
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
//
// The token long-running work polls at safe points: a renderer checks it
// between scene items and while it encodes a picture, and throws the
// structured Cancelled error when cancellation was requested.
#ifndef CWORKS_CANCEL_TOKEN_HPP
#define CWORKS_CANCEL_TOKEN_HPP

#include <atomic>
#include <memory>

namespace cworks {

/// Cooperative cancellation, shared between the submitter and the worker
/// running a task body: the body polls cancelled() at safe points and
/// returns early. Copyable (it shares one flag); cancelling is
/// idempotent and thread-safe.
class CancelToken {
public:
    CancelToken() : state_(std::make_shared<std::atomic<State>>(State::Active)) {}

    void request() const noexcept {
        State expected = State::Active;
        state_->compare_exchange_strong(expected, State::Requested,
                                        std::memory_order_relaxed);
    }

    bool cancelled() const noexcept {
        return state_->load(std::memory_order_relaxed) == State::Requested;
    }

    /// Claim a fully staged publication exactly once. A false result means
    /// cancellation or an earlier publication already consumed this token.
    /// All fallible work must precede this boundary; never seal nested work.
    bool try_complete() const noexcept {
        State expected = State::Active;
        return state_->compare_exchange_strong(expected, State::Completed,
                                               std::memory_order_relaxed);
    }

    bool completed() const noexcept {
        return state_->load(std::memory_order_relaxed) == State::Completed;
    }

    /// Mark the operation's result committed. A later cancellation request is
    /// ignored; an already-requested cancellation remains requested. Bodies
    /// with an irreversible commit point call this immediately afterwards.
    bool complete() const noexcept {
        State expected = State::Active;
        return state_->compare_exchange_strong(expected, State::Completed,
                                               std::memory_order_relaxed) ||
               expected == State::Completed;
    }

private:
    enum class State : unsigned char { Active, Requested, Completed };
    std::shared_ptr<std::atomic<State>> state_;
};

} // namespace cworks

#endif
