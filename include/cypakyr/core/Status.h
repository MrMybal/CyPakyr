// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace cypakyr {

/// Stable error codes shared by every CyPakyr module. Values are part of the public ABI.
enum class ErrorCode : std::uint32_t {
    Ok = 0,
    InvalidArgument = 1,
    InvalidPath = 2,
    PathTraversal = 3,
    NotFound = 4,
    AlreadyExists = 5,
    IoError = 6,
    Corrupt = 7,
    ChecksumMismatch = 8,
    Truncated = 9,
    Unsupported = 10,
    OutOfBudget = 11,
    Cancelled = 12,
    DependencyCycle = 13,
    DependencyFailed = 14,
    TypeMismatch = 15,
    LimitExceeded = 16,
    Busy = 17,
    Timeout = 18,
    Internal = 19,
};

[[nodiscard]] const char* toString(ErrorCode code) noexcept;

/// Lightweight status: an error code plus an optional human readable message.
class [[nodiscard]] Status {
public:
    Status() noexcept = default;
    Status(ErrorCode code, std::string message = {}) : code_(code), message_(std::move(message)) {}

    [[nodiscard]] static Status success() noexcept { return Status{}; }

    [[nodiscard]] bool ok() const noexcept { return code_ == ErrorCode::Ok; }
    explicit operator bool() const noexcept { return ok(); }
    [[nodiscard]] ErrorCode code() const noexcept { return code_; }
    [[nodiscard]] const std::string& message() const noexcept { return message_; }
    [[nodiscard]] std::string toString() const;

private:
    ErrorCode code_ = ErrorCode::Ok;
    std::string message_;
};

/// Value-or-error. `Result<T>` never throws: accessing `value()` on an error is a programming error
/// (asserted in debug builds).
template <class T>
class [[nodiscard]] Result {
public:
    Result(T value) : value_(std::move(value)) {}
    Result(Status status) : status_(std::move(status)) {
        if (status_.ok()) {
            status_ = Status(ErrorCode::Internal, "Result constructed from an OK status without a value");
        }
    }
    Result(ErrorCode code, std::string message = {}) : Result(Status(code, std::move(message))) {}

    [[nodiscard]] bool ok() const noexcept { return value_.has_value(); }
    explicit operator bool() const noexcept { return ok(); }
    [[nodiscard]] const Status& status() const noexcept { return status_; }
    [[nodiscard]] ErrorCode code() const noexcept { return status_.code(); }

    [[nodiscard]] T& value() & { return *value_; }
    [[nodiscard]] const T& value() const& { return *value_; }
    /// By value on rvalues: `for (auto& e : vfs.list(dir).value())` must not dangle on the temporary Result.
    [[nodiscard]] T value() && { return std::move(*value_); }
    [[nodiscard]] T* operator->() { return &*value_; }
    [[nodiscard]] const T* operator->() const { return &*value_; }
    [[nodiscard]] T& operator*() & { return *value_; }
    [[nodiscard]] const T& operator*() const& { return *value_; }

    template <class U>
    [[nodiscard]] T valueOr(U&& fallback) const& {
        return value_ ? *value_ : static_cast<T>(std::forward<U>(fallback));
    }

private:
    std::optional<T> value_;
    Status status_;
};

namespace detail {
inline const Status& statusOf(const Status& s) noexcept { return s; }
template <class T>
const Status& statusOf(const Result<T>& r) noexcept {
    return r.status();
}
} // namespace detail

} // namespace cypakyr

/// Propagates a non-OK Status (or Result) from the current function.
#define CYPAKYR_RETURN_IF_ERROR(expr)                                                                       \
    do {                                                                                                    \
        auto&& cypakyrStatus_ = (expr);                                                                     \
        if (!cypakyrStatus_.ok()) {                                                                         \
            return ::cypakyr::detail::statusOf(cypakyrStatus_);                                                       \
        }                                                                                                   \
    } while (0)
