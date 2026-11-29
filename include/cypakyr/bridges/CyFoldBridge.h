// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Optional bridge (CYPAKYR_ENABLE_CYFOLD=ON, target CyPakyr::CyFoldBridge): CyFold block codecs as IPakCompressor.
// CyPakyr itself never depends on CyFold; this header is only usable when the bridge target is linked.
#pragma once

#include "cypakyr/pak/PakCompressor.h"

#include <cstdint>

namespace cypakyr {

namespace CyFoldCodecIds {
inline constexpr std::uint32_t Fast = pak::CompressorIds::CyFoldFirst + 0;     ///< LZ, fastest decode
inline constexpr std::uint32_t Balanced = pak::CompressorIds::CyFoldFirst + 1; ///< LZ + rANS
} // namespace CyFoldCodecIds

/// CyFold block codecs work on independent blocks of at most 64 KiB, which is exactly the default .cypak block
/// size (PakWriteOptions::blockSize). Larger blocks make compress() fail and the writer stores them raw.
inline constexpr std::size_t kCyFoldMaxBlockSize = 64u * 1024u;

class CyFoldFastCompressor final : public IPakCompressor {
public:
    explicit CyFoldFastCompressor(std::uint8_t level = 1) : level_(level) {}
    [[nodiscard]] std::uint32_t id() const noexcept override { return CyFoldCodecIds::Fast; }
    [[nodiscard]] std::string_view name() const noexcept override { return "CyFold.Fast"; }
    [[nodiscard]] std::size_t maxCompressedSize(std::size_t n) const noexcept override { return n + n / 2 + 1024; }
    [[nodiscard]] Result<std::size_t> compress(ByteSpan src, MutableByteSpan dst) const override;
    [[nodiscard]] Status decompress(ByteSpan src, MutableByteSpan dst) const override;

private:
    std::uint8_t level_;
};

class CyFoldBalancedCompressor final : public IPakCompressor {
public:
    explicit CyFoldBalancedCompressor(std::uint8_t level = 6) : level_(level) {}
    [[nodiscard]] std::uint32_t id() const noexcept override { return CyFoldCodecIds::Balanced; }
    [[nodiscard]] std::string_view name() const noexcept override { return "CyFold.Balanced"; }
    [[nodiscard]] std::size_t maxCompressedSize(std::size_t n) const noexcept override { return n + n / 2 + 1024; }
    [[nodiscard]] Result<std::size_t> compress(ByteSpan src, MutableByteSpan dst) const override;
    [[nodiscard]] Status decompress(ByteSpan src, MutableByteSpan dst) const override;

private:
    std::uint8_t level_;
};

/// Registers CyFold.Fast and CyFold.Balanced into `registry`.
Status registerCyFoldCompressors(PakCompressorRegistry& registry, std::uint8_t fastLevel = 1,
                                 std::uint8_t balancedLevel = 6);

} // namespace cypakyr
