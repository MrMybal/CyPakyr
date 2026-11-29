// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// On-disk layout of .cypak archives (format version 1). All integers are little-endian.
//
//   [0, 48)                 PakHeader
//   [48, indexOffset)       data region: each blob starts on a `dataAlignment` boundary (default 4096 B, DMA/mmap
//                           friendly), zero padding in between; identical blobs are stored once (deduplication)
//   [indexOffset, EOF)      index = PakIndexPreamble | entries[entryCount] | blocks[blockCount] | string table
//                           | page hashes[pageHashCount] (optional, kHeaderFlagPageHashes)
//
// Entries are sorted by the byte-wise order of their canonical relative path, which makes the archive
// bit-for-bit deterministic and allows O(log N) lookup. See docs/PakFormatSpec.md.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace cypakyr::pak {

inline constexpr std::array<std::uint8_t, 8> kMagic = {'C', 'Y', 'P', 'A', 'K', 'Y', 'R', 0x01};
inline constexpr std::size_t kHeaderSize = 48;
inline constexpr std::size_t kIndexPreambleSize = 32;
inline constexpr std::size_t kEntryRecordSize = 64;
inline constexpr std::size_t kBlockRecordSize = 16;
inline constexpr std::uint32_t kDefaultAlignment = 4096;
inline constexpr std::uint32_t kMaxAlignment = 1u << 20;
inline constexpr std::uint32_t kDefaultBlockSize = 64u * 1024u;
inline constexpr std::uint32_t kMinBlockSize = 4u * 1024u;
inline constexpr std::uint32_t kMaxBlockSize = 16u * 1024u * 1024u;
inline constexpr std::uint32_t kIndexAlignment = 16;
inline constexpr std::uint32_t kDefaultPageHashSize = 4096;
inline constexpr std::uint32_t kMinPageHashSize = 512;
inline constexpr std::uint32_t kMaxPageHashSize = 1u << 20;
inline constexpr std::size_t kPageHashRecordSize = 8;

/// Header flags.
inline constexpr std::uint32_t kHeaderFlagPatch = 1u << 0; ///< Incremental patch pak (may contain tombstones).
/// The index ends with one XXH64 per `pageSize` page of the data region, so that any ReadRange can be verified.
inline constexpr std::uint32_t kHeaderFlagPageHashes = 1u << 1;
inline constexpr std::uint32_t kKnownHeaderFlags = kHeaderFlagPatch | kHeaderFlagPageHashes;

/// Entry flags.
inline constexpr std::uint32_t kEntryFlagTombstone = 1u << 0; ///< Deletes the path from lower-priority mounts.
inline constexpr std::uint32_t kKnownEntryFlags = kEntryFlagTombstone;

/// Block flags.
inline constexpr std::uint32_t kBlockFlagRaw = 1u << 0; ///< Block stored uncompressed (compression did not help).
inline constexpr std::uint32_t kKnownBlockFlags = kBlockFlagRaw;

/// Compressor identifiers (stored per entry).
namespace CompressorIds {
inline constexpr std::uint32_t StoredRaw = 0;          ///< Built-in, no block table.
inline constexpr std::uint32_t CyFoldFirst = 0x100;    ///< Reserved range for CyPakyr::CyFoldBridge codecs.
inline constexpr std::uint32_t CyFoldLast = 0xFFFF;
inline constexpr std::uint32_t UserFirst = 0x10000;    ///< Application / test codecs.
} // namespace CompressorIds

/// Decoded header (field offsets: magic 0, entryCount 8, dataAlignment 12, indexOffset 16, indexSize 24,
/// flags 32, headerChecksum 36, indexChecksum 40).
struct PakHeader {
    std::uint32_t entryCount = 0;
    std::uint32_t dataAlignment = kDefaultAlignment;
    std::uint64_t indexOffset = 0;
    std::uint64_t indexSize = 0;
    std::uint32_t flags = 0;
    std::uint32_t headerChecksum = 0; ///< low 32 bits of XXH64(header with this field zeroed)
    std::uint64_t indexChecksum = 0;  ///< XXH64 of the whole index region
};

/// Index preamble (offsets: entryRecordSize 0, blockRecordSize 4, blockCount 8, stringTableSize 12,
/// baseIndexChecksum 16, pageSize 24, pageHashCount 28). pageSize/pageHashCount are 0 without kHeaderFlagPageHashes.
///
/// Page i covers the file bytes [max(i * pageSize, 48), min((i + 1) * pageSize, indexOffset)) — the header is
/// excluded, pages stay aligned on absolute file offsets — and pageHashCount == ceil(indexOffset / pageSize)
/// (0 when indexOffset == 48).
struct PakIndexPreamble {
    std::uint32_t entryRecordSize = kEntryRecordSize;
    std::uint32_t blockRecordSize = kBlockRecordSize;
    std::uint32_t blockCount = 0;
    std::uint32_t stringTableSize = 0;
    std::uint64_t baseIndexChecksum = 0; ///< Patch paks: index checksum of the archive they were diffed against.
    std::uint32_t pageSize = 0;          ///< page-hash granularity (power of two, 512 .. 1 MiB) or 0
    std::uint32_t pageHashCount = 0;
};

/// Number of hashed pages for a data region ending at `indexOffset`.
[[nodiscard]] constexpr std::uint64_t pageHashCountFor(std::uint64_t indexOffset, std::uint64_t pageSize) noexcept {
    return (pageSize == 0 || indexOffset <= kHeaderSize) ? 0 : (indexOffset + pageSize - 1) / pageSize;
}

/// Entry record (offsets: pathHash 0, pathOffset 8, pathLength 12, dataOffset 16, storedSize 24,
/// originalSize 32, contentHash 40, compressorId 48, flags 52, blockSize 56, firstBlock 60).
struct PakEntryRecord {
    std::uint64_t pathHash = 0; ///< pathHash64(relative path)
    std::uint32_t pathOffset = 0;
    std::uint32_t pathLength = 0;
    std::uint64_t dataOffset = 0;
    std::uint64_t storedSize = 0;
    std::uint64_t originalSize = 0;
    std::uint64_t contentHash = 0; ///< XXH64 (seed 0) of the original, uncompressed bytes
    std::uint32_t compressorId = CompressorIds::StoredRaw;
    std::uint32_t flags = 0;
    std::uint32_t blockSize = 0; ///< 0 for StoredRaw entries
    std::uint32_t firstBlock = 0;
};

/// Block record (offsets: offset 0, storedSize 8, flags 12). `offset` is relative to the entry dataOffset.
struct PakBlockRecord {
    std::uint64_t offset = 0;
    std::uint32_t storedSize = 0;
    std::uint32_t flags = 0;
};

// --- little-endian codecs -------------------------------------------------------------------------------

inline void storeU32(std::uint8_t* p, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i) {
        p[i] = static_cast<std::uint8_t>(v >> (8 * i));
    }
}
inline void storeU64(std::uint8_t* p, std::uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) {
        p[i] = static_cast<std::uint8_t>(v >> (8 * i));
    }
}
inline std::uint32_t loadU32(const std::uint8_t* p) noexcept {
    std::uint32_t v = 0;
    for (int i = 3; i >= 0; --i) {
        v = (v << 8) | p[i];
    }
    return v;
}
inline std::uint64_t loadU64(const std::uint8_t* p) noexcept {
    std::uint64_t v = 0;
    for (int i = 7; i >= 0; --i) {
        v = (v << 8) | p[i];
    }
    return v;
}

/// Serializes the header (computes headerChecksum).
void encodeHeader(const PakHeader& header, std::uint8_t out[kHeaderSize]) noexcept;
/// Parses the header; returns false when the magic is wrong. Does not validate the checksum.
bool decodeHeader(const std::uint8_t in[kHeaderSize], PakHeader& header) noexcept;
/// Header checksum of a serialized header (field at offset 36 treated as zero).
std::uint32_t computeHeaderChecksum(const std::uint8_t in[kHeaderSize]) noexcept;

void encodePreamble(const PakIndexPreamble& p, std::uint8_t out[kIndexPreambleSize]) noexcept;
void decodePreamble(const std::uint8_t in[kIndexPreambleSize], PakIndexPreamble& p) noexcept;
void encodeEntry(const PakEntryRecord& e, std::uint8_t out[kEntryRecordSize]) noexcept;
void decodeEntry(const std::uint8_t in[kEntryRecordSize], PakEntryRecord& e) noexcept;
void encodeBlock(const PakBlockRecord& b, std::uint8_t out[kBlockRecordSize]) noexcept;
void decodeBlock(const std::uint8_t in[kBlockRecordSize], PakBlockRecord& b) noexcept;

[[nodiscard]] constexpr std::uint64_t alignUp(std::uint64_t value, std::uint64_t alignment) noexcept {
    return alignment <= 1 ? value : (value + alignment - 1) / alignment * alignment;
}
[[nodiscard]] constexpr bool isPowerOfTwo(std::uint64_t v) noexcept { return v != 0 && (v & (v - 1)) == 0; }

} // namespace cypakyr::pak
