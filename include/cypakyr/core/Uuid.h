// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace cypakyr {

/// 128-bit asset identifier (RFC 4122 / RFC 9562 layout, big-endian byte order as printed).
/// Stable across renames and moves: scenes reference assets by AssetUuid, never by path.
class AssetUuid {
public:
    using Bytes = std::array<std::uint8_t, 16>;

    constexpr AssetUuid() noexcept = default;
    constexpr explicit AssetUuid(const Bytes& bytes) noexcept : bytes_(bytes) {}

    /// Random (version 4) UUID from the OS entropy source.
    [[nodiscard]] static AssetUuid generateV4();
    /// Deterministic name-based (version 5, SHA-1) UUID: same namespace + name => same UUID everywhere.
    [[nodiscard]] static AssetUuid fromNameV5(const AssetUuid& namespaceId, std::string_view name);
    /// Parses "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" (case-insensitive, optional surrounding braces).
    [[nodiscard]] static std::optional<AssetUuid> parse(std::string_view text) noexcept;
    /// Builds a UUID from two 64-bit halves (hi = bytes 0..7 big-endian).
    [[nodiscard]] static constexpr AssetUuid fromHalves(std::uint64_t hi, std::uint64_t lo) noexcept {
        Bytes b{};
        for (int i = 0; i < 8; ++i) {
            b[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(hi >> (56 - 8 * i));
            b[static_cast<std::size_t>(8 + i)] = static_cast<std::uint8_t>(lo >> (56 - 8 * i));
        }
        return AssetUuid(b);
    }

    /// Well-known namespace for CyPakyr asset names (deterministic v5 generation from virtual paths).
    [[nodiscard]] static AssetUuid assetNamespace() noexcept;
    /// RFC 4122 DNS namespace (6ba7b810-9dad-11d1-80b4-00c04fd430c8), handy for interop tests.
    [[nodiscard]] static AssetUuid dnsNamespace() noexcept;

    [[nodiscard]] std::string toString() const;
    [[nodiscard]] constexpr const Bytes& bytes() const noexcept { return bytes_; }
    [[nodiscard]] constexpr bool isNil() const noexcept {
        for (auto b : bytes_) {
            if (b != 0) {
                return false;
            }
        }
        return true;
    }
    [[nodiscard]] constexpr int version() const noexcept { return bytes_[6] >> 4; }
    [[nodiscard]] constexpr std::uint64_t high() const noexcept { return half(0); }
    [[nodiscard]] constexpr std::uint64_t low() const noexcept { return half(8); }

    friend constexpr bool operator==(const AssetUuid&, const AssetUuid&) = default;
    friend constexpr auto operator<=>(const AssetUuid&, const AssetUuid&) = default;

private:
    [[nodiscard]] constexpr std::uint64_t half(std::size_t at) const noexcept {
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < 8; ++i) {
            v = (v << 8) | bytes_[at + i];
        }
        return v;
    }

    Bytes bytes_{};
};

} // namespace cypakyr

template <>
struct std::hash<cypakyr::AssetUuid> {
    std::size_t operator()(const cypakyr::AssetUuid& id) const noexcept {
        const std::uint64_t mixed = id.high() ^ (id.low() * 0x9E3779B97F4A7C15ull);
        return static_cast<std::size_t>(mixed ^ (mixed >> 29));
    }
};
