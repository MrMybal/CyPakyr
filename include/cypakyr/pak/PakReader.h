// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/ByteSource.h"
#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"
#include "cypakyr/pak/PakCompressor.h"
#include "cypakyr/pak/PakFormat.h"
#include "cypakyr/vfs/MountPoint.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace cypakyr {

struct PakOpenOptions {
    /// Map the archive read-only (zero-copy `mappedView`, page-cache friendly); falls back to positional reads.
    bool memoryMap = true;
    /// Hard limits checked against the header *before* any allocation (index-bomb protection).
    std::uint64_t maxIndexSize = 512ull << 20;
    std::uint32_t maxEntryCount = 1u << 24;
    std::uint64_t maxEntrySize = 16ull << 30;
    /// Verify the XXH64 content hash on every readAll().
    bool verifyContentOnReadAll = true;
    /// Verify the page hashes of every byte range read (ReadRange, blocks, mappedView) when the archive carries a
    /// page-hash table. Each page is verified once, then remembered (mounted archives must be immutable).
    bool verifyPages = true;
    /// Codecs available for block-compressed entries (null = StoredRaw only).
    std::shared_ptr<const PakCompressorRegistry> compressors;
};

/// Decoded, validated entry. `path` points into the reader-owned string table.
struct PakEntryInfo {
    std::string_view path;
    std::uint64_t pathHash = 0;
    std::uint64_t dataOffset = 0;
    std::uint64_t storedSize = 0;
    std::uint64_t originalSize = 0;
    std::uint64_t contentHash = 0;
    std::uint32_t compressorId = 0;
    std::uint32_t flags = 0;
    std::uint32_t blockSize = 0;
    std::uint32_t firstBlock = 0;
    std::uint32_t blockCount = 0;

    [[nodiscard]] bool isTombstone() const noexcept { return (flags & pak::kEntryFlagTombstone) != 0; }
    [[nodiscard]] bool isBlockCompressed() const noexcept { return compressorId != pak::CompressorIds::StoredRaw; }
};

/// Immutable, thread-safe reader for one .cypak archive.
///
/// `open()` validates *everything* before trusting it: magic, header checksum, known flags, alignment, index
/// bounds against the real file size, index XXH64, record sizes, string-table bounds, path canonicality
/// (no traversal), strict sort order (no duplicates), data/block bounds. A corrupt archive yields an error,
/// never a crash or an oversized allocation.
class PakReader {
public:
    [[nodiscard]] static Result<std::shared_ptr<PakReader>> open(const std::filesystem::path& path,
                                                               PakOpenOptions options = {});
    [[nodiscard]] static Result<std::shared_ptr<PakReader>> open(std::shared_ptr<IByteSource> source,
                                                               PakOpenOptions options = {});
    /// Convenience: archive held in memory.
    [[nodiscard]] static Result<std::shared_ptr<PakReader>> openMemory(ByteBuffer bytes, PakOpenOptions options = {});

    PakReader(const PakReader&) = delete;
    PakReader& operator=(const PakReader&) = delete;

    [[nodiscard]] const pak::PakHeader& header() const noexcept { return header_; }
    [[nodiscard]] bool isPatch() const noexcept { return (header_.flags & pak::kHeaderFlagPatch) != 0; }
    [[nodiscard]] std::uint64_t indexChecksum() const noexcept { return header_.indexChecksum; }
    [[nodiscard]] std::uint64_t baseIndexChecksum() const noexcept { return baseIndexChecksum_; }
    [[nodiscard]] std::uint64_t archiveSize() const noexcept { return source_->size(); }
    [[nodiscard]] bool isMemoryMapped() const noexcept { return source_->mappedData() != nullptr; }
    /// True when every byte range read from this archive is integrity-checked (page-hash table present).
    [[nodiscard]] bool hasPageHashes() const noexcept { return !pageHashes_.empty(); }
    [[nodiscard]] std::uint32_t pageHashSize() const noexcept { return pageSize_; }

    [[nodiscard]] std::size_t entryCount() const noexcept { return entries_.size(); }
    [[nodiscard]] std::span<const PakEntryInfo> entries() const noexcept { return entries_; }
    [[nodiscard]] const PakEntryInfo& entry(std::size_t index) const { return entries_.at(index); }

    /// O(log N) lookup of a canonical relative path (tombstones included).
    [[nodiscard]] std::optional<std::size_t> find(std::string_view relPath) const noexcept;
    /// True if some entry lives below `relDir` ("" = archive root).
    [[nodiscard]] bool isDirectory(std::string_view relDir) const noexcept;

    /// Whole entry, decompressed, hash-verified (if enabled). Refuses entries larger than `maxSize`.
    [[nodiscard]] Result<ByteBuffer> readAll(std::size_t index, std::uint64_t maxSize = ~0ull) const;
    /// Reads up to `dst.size()` bytes at `offset` in the *original* (uncompressed) data. Only the blocks overlapping
    /// the range are read and decompressed.
    [[nodiscard]] Result<std::size_t> readRange(std::size_t index, std::uint64_t offset, MutableByteSpan dst) const;
    /// Zero-copy view of a StoredRaw entry when the archive is memory-mapped (Unsupported otherwise).
    [[nodiscard]] Result<ByteSpan> mappedView(std::size_t index) const;
    /// Reads and hash-verifies every entry.
    [[nodiscard]] Status verifyAll() const;
    /// Direct children of `relDir` (tombstones are listed as files; the VFS hides them).
    [[nodiscard]] Status listDirectory(std::string_view relDir, std::vector<DirEntry>& out) const;

private:
    PakReader() = default;
    [[nodiscard]] Status load();
    [[nodiscard]] Status readBlock(const PakEntryInfo& e, std::uint32_t blockIndex, MutableByteSpan dst) const;
    /// Verifies the pages covering file bytes [offset, offset + size) (no-op without page hashes).
    [[nodiscard]] Status verifyPages(std::uint64_t offset, std::uint64_t size, bool force = false) const;
    [[nodiscard]] std::size_t lowerBound(std::string_view key) const noexcept;

    std::shared_ptr<IByteSource> source_;
    PakOpenOptions options_;
    pak::PakHeader header_;
    std::uint64_t baseIndexChecksum_ = 0;
    std::vector<char> strings_;
    std::vector<PakEntryInfo> entries_;
    std::vector<pak::PakBlockRecord> blocks_;
    std::uint32_t pageSize_ = 0;
    std::vector<std::uint64_t> pageHashes_;
    std::unique_ptr<std::atomic<std::uint8_t>[]> pageVerified_; ///< 1 once a page has been verified
};

/// Mounts a .cypak archive into the VFS. Tombstones in patch paks hide files from lower-priority mounts.
class PakArchiveMount final : public IMount {
public:
    explicit PakArchiveMount(std::shared_ptr<const PakReader> reader) : reader_(std::move(reader)) {}

    [[nodiscard]] static Result<std::shared_ptr<PakArchiveMount>> open(const std::filesystem::path& path,
                                                                     PakOpenOptions options = {});

    [[nodiscard]] std::string_view kind() const noexcept override { return "PakArchive"; }
    [[nodiscard]] Result<FileStat> stat(std::string_view rel) const override;
    [[nodiscard]] Result<std::size_t> readRange(std::string_view rel, std::uint64_t offset,
                                                MutableByteSpan dst) const override;
    [[nodiscard]] Result<ByteBuffer> readAll(std::string_view rel, std::uint64_t maxSize) const override;
    [[nodiscard]] Status list(std::string_view relDir, std::vector<DirEntry>& out) const override;
    [[nodiscard]] bool isTombstoned(std::string_view rel) const override;
    [[nodiscard]] std::optional<std::uint64_t> contentHash(std::string_view rel) const override;

    [[nodiscard]] const std::shared_ptr<const PakReader>& reader() const noexcept { return reader_; }

private:
    [[nodiscard]] Result<std::size_t> findFile(std::string_view rel) const;

    std::shared_ptr<const PakReader> reader_;
};

} // namespace cypakyr
