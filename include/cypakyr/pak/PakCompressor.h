// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"
#include "cypakyr/pak/PakFormat.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string_view>

namespace cypakyr {

/// Pluggable block codec for .cypak entries. Blocks (default 64 KB) are compressed independently, so a ReadRange
/// only decompresses the blocks it touches. CyFold codecs plug in here through CyPakyr::CyFoldBridge.
///
/// Contract:
///  * `compress` must be deterministic (same input => same bytes) to keep archives bit-for-bit reproducible;
///  * `decompress` receives untrusted bytes: it must never read or write out of bounds and must fail with
///    ErrorCode::Corrupt when `src` does not decode to exactly `dst.size()` bytes;
///  * both may be called concurrently from several threads.
class IPakCompressor {
public:
    virtual ~IPakCompressor() = default;

    [[nodiscard]] virtual std::uint32_t id() const noexcept = 0;
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;
    [[nodiscard]] virtual std::size_t maxCompressedSize(std::size_t inputSize) const noexcept = 0;
    /// Returns the compressed size written to `dst` (dst.size() >= maxCompressedSize(src.size())).
    [[nodiscard]] virtual Result<std::size_t> compress(ByteSpan src, MutableByteSpan dst) const = 0;
    [[nodiscard]] virtual Status decompress(ByteSpan src, MutableByteSpan dst) const = 0;
};

/// Built-in identity codec (id 0). Entries using it are stored contiguously without a block table, so they can be
/// memory-mapped and read zero-copy.
class StoredRawCompressor final : public IPakCompressor {
public:
    [[nodiscard]] std::uint32_t id() const noexcept override { return pak::CompressorIds::StoredRaw; }
    [[nodiscard]] std::string_view name() const noexcept override { return "StoredRaw"; }
    [[nodiscard]] std::size_t maxCompressedSize(std::size_t inputSize) const noexcept override { return inputSize; }
    [[nodiscard]] Result<std::size_t> compress(ByteSpan src, MutableByteSpan dst) const override;
    [[nodiscard]] Status decompress(ByteSpan src, MutableByteSpan dst) const override;
};

/// Set of codecs known to a reader/writer. Build it at startup, then share it as `shared_ptr<const ...>`.
class PakCompressorRegistry {
public:
    /// A registry containing only StoredRaw.
    PakCompressorRegistry();

    /// Registers a codec; fails if the id is already taken.
    Status add(std::shared_ptr<const IPakCompressor> compressor);
    [[nodiscard]] const IPakCompressor* find(std::uint32_t id) const noexcept;

    /// An immutable registry with only StoredRaw (a new one per call: nothing is kept until exit).
    [[nodiscard]] static std::shared_ptr<const PakCompressorRegistry> defaultRegistry();

private:
    std::map<std::uint32_t, std::shared_ptr<const IPakCompressor>> compressors_;
};

} // namespace cypakyr
