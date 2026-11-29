// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// CyPakyr::Packer — deterministic .cypak construction, deduplication, patch paks, diff.
#pragma once

#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"
#include "cypakyr/pak/PakCompressor.h"
#include "cypakyr/pak/PakFormat.h"
#include "cypakyr/pak/PakReader.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cypakyr {

struct PakWriteOptions {
    /// Every non-empty blob starts on this boundary (power of two, <= 1 MiB). 4096 suits DMA, mmap and DirectStorage.
    std::uint32_t dataAlignment = pak::kDefaultAlignment;
    /// Codec for entries that do not specify one (StoredRaw by default).
    std::uint32_t defaultCompressorId = pak::CompressorIds::StoredRaw;
    /// Block size for block-compressed entries (power of two, 4 KiB .. 16 MiB).
    std::uint32_t blockSize = pak::kDefaultBlockSize;
    /// Store identical contents once (same XXH64 + size + codec, then byte-for-byte confirmed).
    bool deduplicate = true;
    /// Granularity of the page-hash table (XXH64 per page of the data region) that lets readers verify every
    /// ReadRange. Power of two in [512, 1 MiB]; 0 disables the table (smaller index, ranges unverifiable).
    std::uint32_t pageHashSize = pak::kDefaultPageHashSize;
    std::shared_ptr<const PakCompressorRegistry> compressors;
};

struct PakWriteStats {
    std::size_t entryCount = 0;
    std::size_t fileCount = 0;
    std::size_t tombstoneCount = 0;
    std::size_t uniqueBlobCount = 0;
    std::size_t dedupedEntryCount = 0;
    std::uint64_t originalBytes = 0;
    std::uint64_t storedBytes = 0;
    std::uint64_t bytesSavedByDedup = 0;
    std::uint64_t archiveSize = 0;
    std::uint64_t indexChecksum = 0;
};

struct PakPatchSummary {
    std::vector<std::string> added;
    std::vector<std::string> modified;
    std::vector<std::string> removed; ///< emitted as tombstones
    std::size_t unchanged = 0;        ///< dropped from the patch
};

/// Builds a .cypak archive. Insertion order never matters: entries are emitted sorted by canonical path, with
/// zero padding and no timestamps, so the same inputs always produce the same bytes.
class PakWriter {
public:
    explicit PakWriter(PakWriteOptions options = {});

    /// Adds (or replaces) an in-memory file. `relPath` is normalized and validated (no traversal).
    Status addFile(std::string_view relPath, ByteBuffer data, std::optional<std::uint32_t> compressorId = {});
    Status addFile(std::string_view relPath, std::shared_ptr<const ByteBuffer> data,
                   std::optional<std::uint32_t> compressorId = {});
    /// Adds a file read lazily from disk at write time (keeps memory usage flat for big content sets).
    Status addFileFromDisk(std::string_view relPath, const std::filesystem::path& source,
                           std::optional<std::uint32_t> compressorId = {});
    /// Recursively adds every regular file below `root` under `prefix`. Fails on names that are not valid
    /// portable virtual paths.
    Status addDirectory(const std::filesystem::path& root, std::string_view prefix = {});
    /// Marks `relPath` as deleted (patch paks only: implies `setPatch`).
    Status addTombstone(std::string_view relPath);
    bool remove(std::string_view relPath);

    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
    [[nodiscard]] bool contains(std::string_view relPath) const;

    /// Flags the archive as a patch of the archive whose index checksum is `baseIndexChecksum`.
    void setPatch(std::uint64_t baseIndexChecksum) noexcept;
    [[nodiscard]] bool isPatch() const noexcept { return patch_; }

    /// Turns this writer (holding the *complete* new content set) into an incremental patch against `layers`
    /// (lowest priority first, e.g. {base, patch1}): unchanged files are dropped, files missing from the new set
    /// become tombstones. The resulting archive mounted above the layers reproduces the new content set exactly.
    Result<PakPatchSummary> makePatchAgainst(const std::vector<std::shared_ptr<const PakReader>>& layers);
    Result<PakPatchSummary> makePatchAgainst(const PakReader& base);

    /// Writes atomically (temporary file + rename).
    [[nodiscard]] Result<PakWriteStats> writeToFile(const std::filesystem::path& path) const;
    [[nodiscard]] Result<PakWriteStats> writeToMemory(ByteBuffer& out) const;

    /// Output abstraction used by the writer (implementation detail, public for internal sinks).
    class Sink;

private:
    struct InputEntry {
        std::shared_ptr<const ByteBuffer> memory;
        std::filesystem::path disk;
        std::optional<std::uint32_t> compressorId;
        bool tombstone = false;
        mutable std::optional<std::uint64_t> contentHash;
        mutable std::optional<std::uint64_t> contentSize;
    };
    [[nodiscard]] Result<std::shared_ptr<const ByteBuffer>> load(const InputEntry& entry) const;
    [[nodiscard]] Result<std::pair<std::uint64_t, std::uint64_t>> hashOf(const InputEntry& entry) const;
    [[nodiscard]] Result<PakWriteStats> writeTo(Sink& sink) const;

    PakWriteOptions options_;
    std::map<std::string, InputEntry, std::less<>> entries_;
    bool patch_ = false;
    std::uint64_t baseIndexChecksum_ = 0;
};

/// Path-level comparison of two archives (by content hash).
struct PakDiff {
    std::vector<std::string> added;
    std::vector<std::string> removed;
    std::vector<std::string> modified;
    std::size_t unchanged = 0;
};
[[nodiscard]] PakDiff diffPaks(const PakReader& from, const PakReader& to);

} // namespace cypakyr
