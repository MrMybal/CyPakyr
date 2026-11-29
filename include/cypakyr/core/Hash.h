// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace cypakyr {

/// One-shot XXH64 (bit-exact with the reference xxHash 64-bit algorithm, little-endian canonical).
[[nodiscard]] std::uint64_t xxh64(const void* data, std::size_t size, std::uint64_t seed = 0) noexcept;

[[nodiscard]] inline std::uint64_t xxh64(std::span<const std::uint8_t> data, std::uint64_t seed = 0) noexcept {
    return xxh64(data.data(), data.size(), seed);
}

[[nodiscard]] inline std::uint64_t xxh64(std::string_view text, std::uint64_t seed = 0) noexcept {
    return xxh64(text.data(), text.size(), seed);
}

/// Streaming XXH64. `digest()` may be called at any time and does not modify the state.
class Xxh64Hasher {
public:
    explicit Xxh64Hasher(std::uint64_t seed = 0) noexcept { reset(seed); }

    void reset(std::uint64_t seed = 0) noexcept;
    void update(const void* data, std::size_t size) noexcept;
    void update(std::span<const std::uint8_t> data) noexcept { update(data.data(), data.size()); }
    [[nodiscard]] std::uint64_t digest() const noexcept;

private:
    std::uint64_t v_[4]{};
    std::uint64_t seed_ = 0;
    std::uint64_t totalLength_ = 0;
    std::uint8_t buffer_[32]{};
    std::uint32_t bufferSize_ = 0;
};

/// Seed used for virtual path hashing (distinct from content hashing, seed 0).
inline constexpr std::uint64_t kPathHashSeed = 0x43595041'4B595221ull; // "CYPAKYR!"

/// Hash of an already-normalized virtual path (see VirtualPath). Deterministic across platforms.
[[nodiscard]] inline std::uint64_t pathHash64(std::string_view normalizedPath) noexcept {
    return xxh64(normalizedPath, kPathHashSeed);
}

} // namespace cypakyr
