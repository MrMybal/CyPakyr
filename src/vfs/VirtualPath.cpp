// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "cypakyr/vfs/VirtualPath.h"

#include <array>

namespace cypakyr {
namespace {

bool isSeparator(char c) noexcept { return c == '/' || c == '\\'; }

/// Strict UTF-8 validation (RFC 3629): rejects overlong forms, surrogates, > U+10FFFF and truncation.
bool isValidUtf8(std::string_view s) noexcept {
    std::size_t i = 0;
    const std::size_t n = s.size();
    while (i < n) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            ++i;
            continue;
        }
        std::size_t len = 0;
        std::uint32_t cp = 0;
        if (c >= 0xC2 && c <= 0xDF) {
            len = 2;
            cp = c & 0x1Fu;
        } else if (c >= 0xE0 && c <= 0xEF) {
            len = 3;
            cp = c & 0x0Fu;
        } else if (c >= 0xF0 && c <= 0xF4) {
            len = 4;
            cp = c & 0x07u;
        } else {
            return false; // continuation byte, overlong lead (C0/C1) or > F4
        }
        if (i + len > n) {
            return false;
        }
        for (std::size_t k = 1; k < len; ++k) {
            const auto cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) {
                return false;
            }
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        if ((len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
            (cp >= 0xD800 && cp <= 0xDFFF)) {
            return false;
        }
        i += len;
    }
    return true;
}

char asciiUpper(char c) noexcept { return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c; }

bool isWindowsDeviceName(std::string_view segment) noexcept {
    // Device names are reserved with any extension: "con", "CON.txt", "com1.tar.gz".
    const std::size_t dot = segment.find('.');
    const std::string_view base = segment.substr(0, dot);
    if (base.size() != 3 && base.size() != 4) {
        return false;
    }
    std::array<char, 4> up{};
    for (std::size_t i = 0; i < base.size(); ++i) {
        up[i] = asciiUpper(base[i]);
    }
    const std::string_view u(up.data(), base.size());
    if (u == "CON" || u == "PRN" || u == "AUX" || u == "NUL") {
        return true;
    }
    if (base.size() == 4 && (u.substr(0, 3) == "COM" || u.substr(0, 3) == "LPT") && u[3] >= '1' && u[3] <= '9') {
        return true;
    }
    return false;
}

Status checkSegment(std::string_view seg) {
    if (seg == "..") {
        return Status(ErrorCode::PathTraversal, "'..' segments are forbidden");
    }
    if (seg.size() > VirtualPath::kMaxSegmentLength) {
        return Status(ErrorCode::InvalidPath, "path segment too long");
    }
    for (char ch : seg) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F) {
            return Status(ErrorCode::InvalidPath, "control or NUL character in path");
        }
        switch (ch) {
        case ':':
        case '<':
        case '>':
        case '"':
        case '|':
        case '?':
        case '*':
            return Status(ErrorCode::InvalidPath, std::string("forbidden character '") + ch + "' in path");
        default: break;
        }
    }
    if (seg.back() == '.' || seg.back() == ' ') {
        return Status(ErrorCode::InvalidPath, "path segment may not end with '.' or ' '");
    }
    if (isWindowsDeviceName(seg)) {
        return Status(ErrorCode::InvalidPath, "reserved device name in path");
    }
    return Status::success();
}

/// Core normalizer: produces "a/b/c" (no leading slash). Rejects UNC prefixes when `rejectUnc`.
Result<std::string> normalizeCore(std::string_view text, bool rejectUnc) {
    if (text.size() > VirtualPath::kMaxLength) {
        return Status(ErrorCode::InvalidPath, "path too long");
    }
    if (!isValidUtf8(text)) {
        return Status(ErrorCode::InvalidPath, "path is not valid UTF-8");
    }
    if (rejectUnc && text.size() >= 2 && isSeparator(text[0]) && isSeparator(text[1])) {
        return Status(ErrorCode::InvalidPath, "UNC/network paths are forbidden");
    }
    std::string out;
    out.reserve(text.size());
    std::size_t depth = 0;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && isSeparator(text[i])) {
            ++i;
        }
        std::size_t j = i;
        while (j < text.size() && !isSeparator(text[j])) {
            ++j;
        }
        if (j == i) {
            break;
        }
        const std::string_view seg = text.substr(i, j - i);
        i = j;
        if (seg == ".") {
            continue;
        }
        CYPAKYR_RETURN_IF_ERROR(checkSegment(seg));
        if (++depth > VirtualPath::kMaxDepth) {
            return Status(ErrorCode::InvalidPath, "path too deep");
        }
        if (!out.empty()) {
            out.push_back('/');
        }
        out.append(seg);
    }
    return out;
}

} // namespace

Result<VirtualPath> VirtualPath::parse(std::string_view text) {
    auto rel = normalizeCore(text, true);
    if (!rel) {
        return rel.status();
    }
    std::string canonical;
    canonical.reserve(rel->size() + 1);
    canonical.push_back('/');
    canonical += *rel;
    if (canonical.size() > kMaxLength) {
        return Status(ErrorCode::InvalidPath, "path too long");
    }
    return VirtualPath(std::move(canonical));
}

Result<std::string> VirtualPath::normalizeRelative(std::string_view text) { return normalizeCore(text, true); }

Status VirtualPath::validateRelative(std::string_view rel) {
    if (rel.empty()) {
        return Status::success();
    }
    if (rel.front() == '/' || rel.back() == '/') {
        return Status(ErrorCode::InvalidPath, "relative key must not start or end with '/'");
    }
    auto normalized = normalizeCore(rel, true);
    if (!normalized) {
        return normalized.status();
    }
    if (*normalized != rel) {
        return Status(ErrorCode::InvalidPath, "relative key is not canonical");
    }
    return Status::success();
}

VirtualPath VirtualPath::parent() const {
    if (isRoot()) {
        return *this;
    }
    const std::size_t slash = path_.rfind('/');
    if (slash == 0) {
        return VirtualPath();
    }
    return VirtualPath(path_.substr(0, slash));
}

std::string_view VirtualPath::filename() const noexcept {
    if (isRoot()) {
        return {};
    }
    return std::string_view(path_).substr(path_.rfind('/') + 1);
}

std::string_view VirtualPath::extension() const noexcept {
    const std::string_view name = filename();
    const std::size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0) {
        return {};
    }
    return name.substr(dot);
}

Result<VirtualPath> VirtualPath::join(std::string_view relative) const {
    if (!relative.empty() && isSeparator(relative.front())) {
        return Status(ErrorCode::InvalidPath, "join() expects a relative path");
    }
    auto rel = normalizeCore(relative, true);
    if (!rel) {
        return rel.status();
    }
    if (rel->empty()) {
        return *this;
    }
    return parse(isRoot() ? "/" + *rel : path_ + "/" + *rel);
}

bool VirtualPath::isUnder(const VirtualPath& prefix) const noexcept {
    if (prefix.isRoot()) {
        return true;
    }
    if (path_.size() < prefix.path_.size() || path_.compare(0, prefix.path_.size(), prefix.path_) != 0) {
        return false;
    }
    return path_.size() == prefix.path_.size() || path_[prefix.path_.size()] == '/';
}

std::string_view VirtualPath::relativeTo(const VirtualPath& prefix) const noexcept {
    const std::string_view self(path_);
    if (prefix.isRoot()) {
        return self.substr(1);
    }
    if (self.size() == prefix.path_.size()) {
        return {};
    }
    return self.substr(prefix.path_.size() + 1);
}

} // namespace cypakyr
