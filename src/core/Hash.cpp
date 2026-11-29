// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Clean-room implementation of the public XXH64 algorithm specification.
#include "cypakyr/core/Hash.h"

#include <bit>
#include <cstring>

namespace cypakyr {
namespace {

constexpr std::uint64_t P1 = 0x9E3779B185EBCA87ull;
constexpr std::uint64_t P2 = 0xC2B2AE3D27D4EB4Full;
constexpr std::uint64_t P3 = 0x165667B19E3779F9ull;
constexpr std::uint64_t P4 = 0x85EBCA77C2B2AE63ull;
constexpr std::uint64_t P5 = 0x27D4EB2F165667C5ull;

constexpr std::uint64_t rotl(std::uint64_t x, int r) noexcept { return (x << r) | (x >> (64 - r)); }

// Little-endian loads. memcpy compiles to a single unaligned load on every mainstream target.
inline std::uint64_t read64(const std::uint8_t* p) noexcept {
    std::uint64_t v;
    std::memcpy(&v, p, sizeof v);
    if constexpr (std::endian::native == std::endian::big) {
        v = ((v & 0x00000000000000FFull) << 56) | ((v & 0x000000000000FF00ull) << 40) |
            ((v & 0x0000000000FF0000ull) << 24) | ((v & 0x00000000FF000000ull) << 8) |
            ((v & 0x000000FF00000000ull) >> 8) | ((v & 0x0000FF0000000000ull) >> 24) |
            ((v & 0x00FF000000000000ull) >> 40) | ((v & 0xFF00000000000000ull) >> 56);
    }
    return v;
}

inline std::uint32_t read32(const std::uint8_t* p) noexcept {
    std::uint32_t v;
    std::memcpy(&v, p, sizeof v);
    if constexpr (std::endian::native == std::endian::big) {
        v = ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) | ((v & 0x00FF0000u) >> 8) | ((v & 0xFF000000u) >> 24);
    }
    return v;
}

inline std::uint64_t round(std::uint64_t acc, std::uint64_t input) noexcept {
    acc += input * P2;
    acc = rotl(acc, 31);
    return acc * P1;
}

inline std::uint64_t mergeRound(std::uint64_t acc, std::uint64_t val) noexcept {
    acc ^= round(0, val);
    return acc * P1 + P4;
}

std::uint64_t finalize(std::uint64_t h, const std::uint8_t* p, std::size_t len) noexcept {
    while (len >= 8) {
        h ^= round(0, read64(p));
        h = rotl(h, 27) * P1 + P4;
        p += 8;
        len -= 8;
    }
    if (len >= 4) {
        h ^= static_cast<std::uint64_t>(read32(p)) * P1;
        h = rotl(h, 23) * P2 + P3;
        p += 4;
        len -= 4;
    }
    while (len > 0) {
        h ^= static_cast<std::uint64_t>(*p) * P5;
        h = rotl(h, 11) * P1;
        ++p;
        --len;
    }
    h ^= h >> 33;
    h *= P2;
    h ^= h >> 29;
    h *= P3;
    h ^= h >> 32;
    return h;
}

std::uint64_t mergeLanes(const std::uint64_t v[4]) noexcept {
    std::uint64_t h = rotl(v[0], 1) + rotl(v[1], 7) + rotl(v[2], 12) + rotl(v[3], 18);
    for (int i = 0; i < 4; ++i) {
        h = mergeRound(h, v[i]);
    }
    return h;
}

} // namespace

std::uint64_t xxh64(const void* data, std::size_t size, std::uint64_t seed) noexcept {
    static const std::uint8_t kEmpty = 0;
    const auto* p = static_cast<const std::uint8_t*>(data);
    if (p == nullptr) {
        p = &kEmpty;
        size = 0;
    }
    std::size_t len = size;
    std::uint64_t h;
    if (len >= 32) {
        std::uint64_t v[4] = {seed + P1 + P2, seed + P2, seed, seed - P1};
        while (len >= 32) {
            v[0] = round(v[0], read64(p));
            v[1] = round(v[1], read64(p + 8));
            v[2] = round(v[2], read64(p + 16));
            v[3] = round(v[3], read64(p + 24));
            p += 32;
            len -= 32;
        }
        h = mergeLanes(v);
    } else {
        h = seed + P5;
    }
    h += static_cast<std::uint64_t>(size);
    return finalize(h, p, len);
}

void Xxh64Hasher::reset(std::uint64_t seed) noexcept {
    seed_ = seed;
    v_[0] = seed + P1 + P2;
    v_[1] = seed + P2;
    v_[2] = seed;
    v_[3] = seed - P1;
    totalLength_ = 0;
    bufferSize_ = 0;
}

void Xxh64Hasher::update(const void* data, std::size_t size) noexcept {
    if (data == nullptr || size == 0) {
        return;
    }
    const auto* p = static_cast<const std::uint8_t*>(data);
    totalLength_ += size;
    if (bufferSize_ + size < 32) {
        std::memcpy(buffer_ + bufferSize_, p, size);
        bufferSize_ += static_cast<std::uint32_t>(size);
        return;
    }
    if (bufferSize_ > 0) {
        const std::size_t fill = 32 - bufferSize_;
        std::memcpy(buffer_ + bufferSize_, p, fill);
        v_[0] = round(v_[0], read64(buffer_));
        v_[1] = round(v_[1], read64(buffer_ + 8));
        v_[2] = round(v_[2], read64(buffer_ + 16));
        v_[3] = round(v_[3], read64(buffer_ + 24));
        p += fill;
        size -= fill;
        bufferSize_ = 0;
    }
    while (size >= 32) {
        v_[0] = round(v_[0], read64(p));
        v_[1] = round(v_[1], read64(p + 8));
        v_[2] = round(v_[2], read64(p + 16));
        v_[3] = round(v_[3], read64(p + 24));
        p += 32;
        size -= 32;
    }
    if (size > 0) {
        std::memcpy(buffer_, p, size);
        bufferSize_ = static_cast<std::uint32_t>(size);
    }
}

std::uint64_t Xxh64Hasher::digest() const noexcept {
    std::uint64_t h;
    if (totalLength_ >= 32) {
        h = mergeLanes(v_);
    } else {
        h = seed_ + P5;
    }
    h += totalLength_;
    return finalize(h, buffer_, bufferSize_);
}

} // namespace cypakyr
