// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include <atomic>
#include <memory>

namespace cypakyr {

/// Thread-safe, copyable cancellation flag. Copies share the same state. A default-constructed token can never be
/// cancelled (zero cost); use `CancelToken::create()` to get a cancellable one.
class CancelToken {
public:
    CancelToken() noexcept = default;

    [[nodiscard]] static CancelToken create() {
        CancelToken token;
        token.state_ = std::make_shared<std::atomic<bool>>(false);
        return token;
    }

    /// Requests cancellation (idempotent). No-op on a non-cancellable token.
    void cancel() const noexcept {
        if (state_) {
            state_->store(true, std::memory_order_release);
        }
    }

    [[nodiscard]] bool isCancelled() const noexcept {
        return state_ && state_->load(std::memory_order_acquire);
    }

    [[nodiscard]] bool canBeCancelled() const noexcept { return static_cast<bool>(state_); }

private:
    std::shared_ptr<std::atomic<bool>> state_;
};

} // namespace cypakyr
