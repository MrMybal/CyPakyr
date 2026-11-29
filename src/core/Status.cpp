// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "cypakyr/core/Status.h"

namespace cypakyr {

const char* toString(ErrorCode code) noexcept {
    switch (code) {
    case ErrorCode::Ok: return "Ok";
    case ErrorCode::InvalidArgument: return "InvalidArgument";
    case ErrorCode::InvalidPath: return "InvalidPath";
    case ErrorCode::PathTraversal: return "PathTraversal";
    case ErrorCode::NotFound: return "NotFound";
    case ErrorCode::AlreadyExists: return "AlreadyExists";
    case ErrorCode::IoError: return "IoError";
    case ErrorCode::Corrupt: return "Corrupt";
    case ErrorCode::ChecksumMismatch: return "ChecksumMismatch";
    case ErrorCode::Truncated: return "Truncated";
    case ErrorCode::Unsupported: return "Unsupported";
    case ErrorCode::OutOfBudget: return "OutOfBudget";
    case ErrorCode::Cancelled: return "Cancelled";
    case ErrorCode::DependencyCycle: return "DependencyCycle";
    case ErrorCode::DependencyFailed: return "DependencyFailed";
    case ErrorCode::TypeMismatch: return "TypeMismatch";
    case ErrorCode::LimitExceeded: return "LimitExceeded";
    case ErrorCode::Busy: return "Busy";
    case ErrorCode::Timeout: return "Timeout";
    case ErrorCode::Internal: return "Internal";
    }
    return "Unknown";
}

std::string Status::toString() const {
    std::string text = ::cypakyr::toString(code_);
    if (!message_.empty()) {
        text += ": ";
        text += message_;
    }
    return text;
}

} // namespace cypakyr
