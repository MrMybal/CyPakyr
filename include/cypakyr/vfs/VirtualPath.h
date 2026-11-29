// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Hash.h"
#include "cypakyr/core/Status.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace cypakyr {

/// Canonical virtual path: UTF-8, '/'-separated, always absolute ("/engine/shaders/agx.spv"), no trailing slash
/// (except the root "/"), case-sensitive.
///
/// Security rules enforced by `parse()` (and by every mount on its relative keys, defense in depth):
///  * `..` segments are rejected (ErrorCode::PathTraversal) — never resolved, even if they would stay inside;
///  * NUL / control characters, ':' (drive letters, NTFS streams, URL schemes), and the Windows-invalid
///    characters `< > " | ? *` are rejected;
///  * UNC / network prefixes (`//server`, `\\server`) are rejected;
///  * malformed or overlong UTF-8 (which could smuggle '.' or '/') is rejected;
///  * segments ending with '.' or ' ' and Windows device names (CON, NUL, COM1, ...) are rejected so that a path
///    can never alias another file on any OS;
///  * '\' is accepted as a separator, `.` segments and duplicate separators are collapsed.
class VirtualPath {
public:
    static constexpr std::size_t kMaxLength = 1024;
    static constexpr std::size_t kMaxSegmentLength = 255;
    static constexpr std::size_t kMaxDepth = 64;

    /// The root path "/".
    VirtualPath() : path_("/") {}

    [[nodiscard]] static Result<VirtualPath> parse(std::string_view text);

    /// Normalizes a mount-relative key ("a/b/c", no leading slash, "" = mount root) with the same rules.
    [[nodiscard]] static Result<std::string> normalizeRelative(std::string_view text);
    /// Validates that `rel` is already a canonical relative key (fast path used by mounts).
    [[nodiscard]] static Status validateRelative(std::string_view rel);

    [[nodiscard]] const std::string& str() const noexcept { return path_; }
    [[nodiscard]] std::string_view view() const noexcept { return path_; }
    [[nodiscard]] const char* c_str() const noexcept { return path_.c_str(); }
    [[nodiscard]] bool isRoot() const noexcept { return path_.size() == 1; }

    /// Parent directory ("/a/b" -> "/a", "/a" -> "/", "/" -> "/").
    [[nodiscard]] VirtualPath parent() const;
    /// Last segment ("" for root).
    [[nodiscard]] std::string_view filename() const noexcept;
    /// Extension of the last segment including the dot (".png"), or "" if none.
    [[nodiscard]] std::string_view extension() const noexcept;
    /// Appends a relative path (validated with the same rules).
    [[nodiscard]] Result<VirtualPath> join(std::string_view relative) const;
    /// Segment-aware prefix test: "/game/a" is under "/game" and "/", but not under "/ga".
    [[nodiscard]] bool isUnder(const VirtualPath& prefix) const noexcept;
    /// Relative key of this path inside `prefix` ("" if equal). Precondition: isUnder(prefix).
    [[nodiscard]] std::string_view relativeTo(const VirtualPath& prefix) const noexcept;
    [[nodiscard]] std::uint64_t hash() const noexcept { return pathHash64(path_); }

    friend bool operator==(const VirtualPath&, const VirtualPath&) = default;
    friend auto operator<=>(const VirtualPath& a, const VirtualPath& b) noexcept { return a.path_ <=> b.path_; }

private:
    explicit VirtualPath(std::string canonical) : path_(std::move(canonical)) {}
    std::string path_;
};

} // namespace cypakyr

template <>
struct std::hash<cypakyr::VirtualPath> {
    std::size_t operator()(const cypakyr::VirtualPath& p) const noexcept { return static_cast<std::size_t>(p.hash()); }
};
