// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Private helpers: UTF-8 <-> std::filesystem::path conversion and containment checks.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace cypakyr::detail {

inline std::filesystem::path pathFromUtf8(std::string_view utf8) {
    std::u8string u8;
    u8.reserve(utf8.size());
    for (char c : utf8) {
        u8.push_back(static_cast<char8_t>(c));
    }
    return std::filesystem::path(u8);
}

inline std::string utf8FromPath(const std::filesystem::path& p) {
    const std::u8string u8 = p.generic_u8string();
    std::string out;
    out.reserve(u8.size());
    for (char8_t c : u8) {
        out.push_back(static_cast<char>(c));
    }
    return out;
}

/// True if `candidate` (absolute, normalized) is `root` or lies below it, component-wise.
inline bool isWithinRoot(const std::filesystem::path& candidate, const std::filesystem::path& root) {
    auto c = candidate.begin();
    for (auto r = root.begin(); r != root.end(); ++r, ++c) {
        if (r->empty()) {
            continue; // trailing separator component
        }
        if (c == candidate.end() || *c != *r) {
            return false;
        }
    }
    return true;
}

} // namespace cypakyr::detail
