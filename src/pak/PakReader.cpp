// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "Trace.h"
#include "cypakyr/pak/PakReader.h"

#include "cypakyr/core/Hash.h"
#include "cypakyr/vfs/VirtualPath.h"

#include <algorithm>
#include <cstring>
#include <map>

namespace cypakyr {

using namespace pak;

namespace {

Status corrupt(const std::string& what) { return Status(ErrorCode::Corrupt, "corrupt .cypak: " + what); }

} // namespace

Result<std::shared_ptr<PakReader>> PakReader::open(const std::filesystem::path& path, PakOpenOptions options) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakReader.open");
    auto source = openFileByteSource(path, options.memoryMap);
    if (!source) {
        return source.status();
    }
    return open(std::move(source).value(), std::move(options));
}

Result<std::shared_ptr<PakReader>> PakReader::openMemory(ByteBuffer bytes, PakOpenOptions options) {
    return open(makeMemoryByteSource(std::make_shared<const ByteBuffer>(std::move(bytes))), std::move(options));
}

Result<std::shared_ptr<PakReader>> PakReader::open(std::shared_ptr<IByteSource> source, PakOpenOptions options) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakReader.open");
    if (!source) {
        return Status(ErrorCode::InvalidArgument, "null byte source");
    }
    std::shared_ptr<PakReader> reader(new PakReader());
    reader->source_ = std::move(source);
    reader->options_ = std::move(options);
    if (!reader->options_.compressors) {
        reader->options_.compressors = PakCompressorRegistry::defaultRegistry();
    }
    CYPAKYR_RETURN_IF_ERROR(reader->load());
    return reader;
}

Status PakReader::load() {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakReader.load");
    const std::uint64_t fileSize = source_->size();
    if (fileSize < kHeaderSize) {
        return Status(ErrorCode::Truncated, "file smaller than a .cypak header");
    }
    std::uint8_t headerBytes[kHeaderSize];
    CYPAKYR_RETURN_IF_ERROR(readExact(*source_, 0, MutableByteSpan(headerBytes, kHeaderSize)));
    if (!decodeHeader(headerBytes, header_)) {
        return corrupt("bad magic (expected \"CYPAKYR\\x01\")");
    }
    if (computeHeaderChecksum(headerBytes) != header_.headerChecksum) {
        return Status(ErrorCode::ChecksumMismatch, "header checksum mismatch");
    }
    if ((header_.flags & ~kKnownHeaderFlags) != 0) {
        return Status(ErrorCode::Unsupported, "unknown header flags");
    }
    if (!isPowerOfTwo(header_.dataAlignment) || header_.dataAlignment > kMaxAlignment) {
        return corrupt("invalid data alignment");
    }
    if (header_.entryCount > options_.maxEntryCount) {
        return Status(ErrorCode::LimitExceeded, "entry count exceeds the configured limit");
    }
    if (header_.indexOffset < kHeaderSize || header_.indexOffset > fileSize) {
        return Status(header_.indexOffset > fileSize ? ErrorCode::Truncated : ErrorCode::Corrupt,
                      "index offset outside the file");
    }
    const std::uint64_t available = fileSize - header_.indexOffset;
    if (header_.indexSize > available) {
        return Status(ErrorCode::Truncated, "index extends past end of file");
    }
    if (header_.indexSize != available) {
        return corrupt("trailing bytes after the index");
    }
    if (header_.indexSize > options_.maxIndexSize) {
        return Status(ErrorCode::LimitExceeded, "index size exceeds the configured limit");
    }
    const std::uint64_t minIndex =
        kIndexPreambleSize + static_cast<std::uint64_t>(header_.entryCount) * kEntryRecordSize;
    if (header_.indexSize < minIndex) {
        return corrupt("index too small for the declared entry count");
    }

    // The index is now known to be bounded by the real file size and the configured limit: safe to allocate.
    ByteBuffer index(static_cast<std::size_t>(header_.indexSize));
    CYPAKYR_RETURN_IF_ERROR(readExact(*source_, header_.indexOffset, index));
    if (xxh64(index) != header_.indexChecksum) {
        return Status(ErrorCode::ChecksumMismatch, "index checksum mismatch");
    }

    PakIndexPreamble pre;
    decodePreamble(index.data(), pre);
    if (pre.entryRecordSize != kEntryRecordSize || pre.blockRecordSize != kBlockRecordSize) {
        return Status(ErrorCode::Unsupported, "unsupported index record layout");
    }
    const bool withPages = (header_.flags & kHeaderFlagPageHashes) != 0;
    if (withPages) {
        if (!isPowerOfTwo(pre.pageSize) || pre.pageSize < kMinPageHashSize || pre.pageSize > kMaxPageHashSize) {
            return corrupt("invalid page hash size");
        }
        if (pre.pageHashCount != pageHashCountFor(header_.indexOffset, pre.pageSize)) {
            return corrupt("page hash count does not match the data region");
        }
    } else if (pre.pageSize != 0 || pre.pageHashCount != 0) {
        return corrupt("page hash fields set without the page-hash flag");
    }
    const std::uint64_t expectedIndex = minIndex + static_cast<std::uint64_t>(pre.blockCount) * kBlockRecordSize +
                                        static_cast<std::uint64_t>(pre.stringTableSize) +
                                        static_cast<std::uint64_t>(pre.pageHashCount) * kPageHashRecordSize;
    if (expectedIndex != header_.indexSize) {
        return corrupt("index size does not match its sections");
    }
    baseIndexChecksum_ = pre.baseIndexChecksum;

    const std::size_t entriesAt = kIndexPreambleSize;
    const std::size_t blocksAt = entriesAt + static_cast<std::size_t>(header_.entryCount) * kEntryRecordSize;
    const std::size_t stringsAt = blocksAt + static_cast<std::size_t>(pre.blockCount) * kBlockRecordSize;
    strings_.assign(reinterpret_cast<const char*>(index.data() + stringsAt),
                    reinterpret_cast<const char*>(index.data() + stringsAt + pre.stringTableSize));
    if (withPages) {
        const std::size_t pagesAt = stringsAt + pre.stringTableSize;
        pageSize_ = pre.pageSize;
        pageHashes_.resize(pre.pageHashCount);
        for (std::size_t i = 0; i < pageHashes_.size(); ++i) {
            pageHashes_[i] = loadU64(index.data() + pagesAt + i * kPageHashRecordSize);
        }
        pageVerified_ = std::make_unique<std::atomic<std::uint8_t>[]>(pageHashes_.size());
        for (std::size_t i = 0; i < pageHashes_.size(); ++i) {
            pageVerified_[i].store(0, std::memory_order_relaxed);
        }
    }

    blocks_.resize(pre.blockCount);
    for (std::size_t i = 0; i < blocks_.size(); ++i) {
        decodeBlock(index.data() + blocksAt + i * kBlockRecordSize, blocks_[i]);
        if ((blocks_[i].flags & ~kKnownBlockFlags) != 0) {
            return corrupt("unknown block flags");
        }
    }

    const bool patch = isPatch();
    entries_.resize(header_.entryCount);
    std::string_view previous;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        PakEntryRecord rec;
        decodeEntry(index.data() + entriesAt + i * kEntryRecordSize, rec);
        PakEntryInfo& e = entries_[i];
        if ((rec.flags & ~kKnownEntryFlags) != 0) {
            return corrupt("unknown entry flags");
        }
        if (rec.pathLength == 0 ||
            static_cast<std::uint64_t>(rec.pathOffset) + rec.pathLength > pre.stringTableSize) {
            return corrupt("entry path outside the string table");
        }
        e.path = std::string_view(strings_.data() + rec.pathOffset, rec.pathLength);
        if (!VirtualPath::validateRelative(e.path).ok()) {
            return corrupt("entry path is not a safe canonical path");
        }
        if (rec.pathHash != pathHash64(e.path)) {
            return corrupt("entry path hash mismatch");
        }
        if (i > 0 && !(previous < e.path)) {
            return corrupt("entries are not strictly sorted (duplicate or unordered path)");
        }
        previous = e.path;

        e.pathHash = rec.pathHash;
        e.dataOffset = rec.dataOffset;
        e.storedSize = rec.storedSize;
        e.originalSize = rec.originalSize;
        e.contentHash = rec.contentHash;
        e.compressorId = rec.compressorId;
        e.flags = rec.flags;
        e.blockSize = rec.blockSize;
        e.firstBlock = rec.firstBlock;

        if (e.isTombstone()) {
            if (!patch) {
                return corrupt("tombstone in a non-patch archive");
            }
            if (e.dataOffset != 0 || e.storedSize != 0 || e.originalSize != 0 || e.contentHash != 0 ||
                e.compressorId != 0 || e.blockSize != 0 || e.firstBlock != 0) {
                return corrupt("tombstone carries data");
            }
            continue;
        }
        if (e.originalSize > options_.maxEntrySize) {
            return Status(ErrorCode::LimitExceeded, "entry size exceeds the configured limit");
        }
        if (e.storedSize == 0) {
            if (e.dataOffset != 0) {
                return corrupt("empty entry with a data offset");
            }
        } else {
            if (e.dataOffset < kHeaderSize || e.dataOffset % header_.dataAlignment != 0) {
                return corrupt("misaligned entry data");
            }
            if (e.dataOffset > header_.indexOffset || e.storedSize > header_.indexOffset - e.dataOffset) {
                return corrupt("entry data outside the data region");
            }
        }
        if (!e.isBlockCompressed()) {
            if (e.blockSize != 0 || e.firstBlock != 0 || e.storedSize != e.originalSize) {
                return corrupt("inconsistent StoredRaw entry");
            }
            continue;
        }
        if (!isPowerOfTwo(e.blockSize) || e.blockSize < kMinBlockSize || e.blockSize > kMaxBlockSize) {
            return corrupt("invalid block size");
        }
        const std::uint64_t blockCount = (e.originalSize + e.blockSize - 1) / e.blockSize;
        if (e.firstBlock > blocks_.size() || blockCount > blocks_.size() - e.firstBlock) {
            return corrupt("entry block table out of bounds");
        }
        if (blockCount == 0 && e.storedSize != 0) {
            return corrupt("empty compressed entry with stored data");
        }
        e.blockCount = static_cast<std::uint32_t>(blockCount);
        for (std::uint32_t b = 0; b < e.blockCount; ++b) {
            const PakBlockRecord& blk = blocks_[e.firstBlock + b];
            const std::uint64_t blockOriginal =
                std::min<std::uint64_t>(e.blockSize, e.originalSize - static_cast<std::uint64_t>(b) * e.blockSize);
            if (blk.storedSize == 0 || blk.offset > e.storedSize || blk.storedSize > e.storedSize - blk.offset) {
                return corrupt("block outside its entry");
            }
            if ((blk.flags & kBlockFlagRaw) != 0 && blk.storedSize != blockOriginal) {
                return corrupt("raw block size mismatch");
            }
        }
    }
    return Status::success();
}

std::size_t PakReader::lowerBound(std::string_view key) const noexcept {
    const auto it = std::lower_bound(entries_.begin(), entries_.end(), key,
                                     [](const PakEntryInfo& e, std::string_view k) { return e.path < k; });
    return static_cast<std::size_t>(it - entries_.begin());
}

std::optional<std::size_t> PakReader::find(std::string_view relPath) const noexcept {
    const std::size_t i = lowerBound(relPath);
    if (i < entries_.size() && entries_[i].path == relPath) {
        return i;
    }
    return std::nullopt;
}

bool PakReader::isDirectory(std::string_view relDir) const noexcept {
    if (relDir.empty()) {
        return true;
    }
    std::string prefix(relDir);
    prefix.push_back('/');
    const std::size_t i = lowerBound(prefix);
    return i < entries_.size() && entries_[i].path.substr(0, prefix.size()) == prefix;
}

Status PakReader::verifyPages(std::uint64_t offset, std::uint64_t size, bool force) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakReader.verifyPages");
    if (pageHashes_.empty() || size == 0 || (!options_.verifyPages && !force)) {
        return Status::success();
    }
    const std::uint64_t first = offset / pageSize_;
    const std::uint64_t last = (offset + size - 1) / pageSize_;
    if (last >= pageHashes_.size()) {
        return corrupt("range outside the hashed data region");
    }
    ByteBuffer scratch;
    for (std::uint64_t page = first; page <= last; ++page) {
        if (!force && pageVerified_[page].load(std::memory_order_acquire) != 0) {
            continue;
        }
        const std::uint64_t begin = std::max<std::uint64_t>(page * pageSize_, kHeaderSize);
        const std::uint64_t end = std::min<std::uint64_t>((page + 1) * pageSize_, header_.indexOffset);
        std::uint64_t h = 0;
        if (const Byte* mapped = source_->mappedData()) {
            h = xxh64(mapped + begin, static_cast<std::size_t>(end - begin));
        } else {
            scratch.resize(static_cast<std::size_t>(end - begin));
            CYPAKYR_RETURN_IF_ERROR(readExact(*source_, begin, scratch));
            h = xxh64(scratch);
        }
        if (h != pageHashes_[page]) {
            return Status(ErrorCode::ChecksumMismatch, "page hash mismatch at offset " + std::to_string(begin));
        }
        pageVerified_[page].store(1, std::memory_order_release);
    }
    return Status::success();
}

Status PakReader::readBlock(const PakEntryInfo& e, std::uint32_t blockIndex, MutableByteSpan dst) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakReader.readBlock");
    const PakBlockRecord& blk = blocks_[e.firstBlock + blockIndex];
    const std::uint64_t at = e.dataOffset + blk.offset;
    CYPAKYR_RETURN_IF_ERROR(verifyPages(at, blk.storedSize));
    ByteBuffer scratch;
    ByteSpan stored;
    if (const Byte* mapped = source_->mappedData()) {
        stored = ByteSpan(mapped + at, blk.storedSize);
    } else {
        scratch.resize(blk.storedSize);
        CYPAKYR_RETURN_IF_ERROR(readExact(*source_, at, scratch));
        stored = scratch;
    }
    if ((blk.flags & kBlockFlagRaw) != 0) {
        if (stored.size() != dst.size()) {
            return corrupt("raw block size mismatch");
        }
        std::memcpy(dst.data(), stored.data(), dst.size());
        return Status::success();
    }
    const IPakCompressor* codec = options_.compressors->find(e.compressorId);
    if (codec == nullptr) {
        return Status(ErrorCode::Unsupported, "no codec registered for compressor id " + std::to_string(e.compressorId));
    }
    Status st = codec->decompress(stored, dst);
    if (!st.ok()) {
        return Status(ErrorCode::Corrupt, "block decompression failed: " + st.message());
    }
    return Status::success();
}

Result<std::size_t> PakReader::readRange(std::size_t index, std::uint64_t offset, MutableByteSpan dst) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakReader.readRange");
    if (index >= entries_.size()) {
        return Status(ErrorCode::InvalidArgument, "entry index out of range");
    }
    const PakEntryInfo& e = entries_[index];
    if (e.isTombstone()) {
        return Status(ErrorCode::NotFound, "entry is a tombstone");
    }
    if (offset > e.originalSize) {
        return Status(ErrorCode::InvalidArgument, "read offset beyond end of entry");
    }
    const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(dst.size(), e.originalSize - offset));
    if (count == 0) {
        return std::size_t{0};
    }
    if (!e.isBlockCompressed()) {
        CYPAKYR_RETURN_IF_ERROR(verifyPages(e.dataOffset + offset, count));
        CYPAKYR_RETURN_IF_ERROR(readExact(*source_, e.dataOffset + offset, dst.first(count)));
        return count;
    }
    const std::uint64_t bs = e.blockSize;
    const auto first = static_cast<std::uint32_t>(offset / bs);
    const auto last = static_cast<std::uint32_t>((offset + count - 1) / bs);
    ByteBuffer temp;
    std::size_t written = 0;
    for (std::uint32_t b = first; b <= last; ++b) {
        const std::uint64_t blockStart = static_cast<std::uint64_t>(b) * bs;
        const auto blockOriginal = static_cast<std::size_t>(std::min<std::uint64_t>(bs, e.originalSize - blockStart));
        const std::uint64_t from = std::max(offset, blockStart);
        const std::uint64_t to = std::min<std::uint64_t>(offset + count, blockStart + blockOriginal);
        const auto sliceLen = static_cast<std::size_t>(to - from);
        if (from == blockStart && sliceLen == blockOriginal) {
            CYPAKYR_RETURN_IF_ERROR(readBlock(e, b, dst.subspan(written, sliceLen)));
        } else {
            temp.resize(blockOriginal);
            CYPAKYR_RETURN_IF_ERROR(readBlock(e, b, temp));
            std::memcpy(dst.data() + written, temp.data() + (from - blockStart), sliceLen);
        }
        written += sliceLen;
    }
    return written;
}

Result<ByteBuffer> PakReader::readAll(std::size_t index, std::uint64_t maxSize) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakReader.readAll");
    if (index >= entries_.size()) {
        return Status(ErrorCode::InvalidArgument, "entry index out of range");
    }
    const PakEntryInfo& e = entries_[index];
    if (e.isTombstone()) {
        return Status(ErrorCode::NotFound, "entry is a tombstone");
    }
    if (e.originalSize > maxSize) {
        return Status(ErrorCode::LimitExceeded, "entry exceeds the read size limit");
    }
    ByteBuffer out(static_cast<std::size_t>(e.originalSize));
    auto got = readRange(index, 0, out);
    if (!got) {
        return got.status();
    }
    if (options_.verifyContentOnReadAll && xxh64(out) != e.contentHash) {
        return Status(ErrorCode::ChecksumMismatch, "content hash mismatch for " + std::string(e.path));
    }
    return out;
}

Result<ByteSpan> PakReader::mappedView(std::size_t index) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakReader.mappedView");
    if (index >= entries_.size()) {
        return Status(ErrorCode::InvalidArgument, "entry index out of range");
    }
    const PakEntryInfo& e = entries_[index];
    const Byte* mapped = source_->mappedData();
    if (e.isTombstone() || e.isBlockCompressed() || (mapped == nullptr && e.storedSize != 0)) {
        return Status(ErrorCode::Unsupported, "zero-copy view needs a mapped StoredRaw entry");
    }
    if (e.storedSize == 0) {
        return ByteSpan();
    }
    CYPAKYR_RETURN_IF_ERROR(verifyPages(e.dataOffset, e.storedSize));
    return ByteSpan(mapped + e.dataOffset, static_cast<std::size_t>(e.storedSize));
}

Status PakReader::verifyAll() const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakReader.verifyAll");
    if (!pageHashes_.empty()) {
        // Every page, padding included, regardless of the verification cache.
        CYPAKYR_RETURN_IF_ERROR(verifyPages(kHeaderSize, header_.indexOffset - kHeaderSize, true));
    }
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const PakEntryInfo& e = entries_[i];
        if (e.isTombstone()) {
            continue;
        }
        ByteBuffer data(static_cast<std::size_t>(e.originalSize));
        auto got = readRange(i, 0, data);
        if (!got) {
            return Status(got.code(), std::string(e.path) + ": " + got.status().message());
        }
        if (xxh64(data) != e.contentHash) {
            return Status(ErrorCode::ChecksumMismatch, "content hash mismatch for " + std::string(e.path));
        }
    }
    return Status::success();
}

Status PakReader::listDirectory(std::string_view relDir, std::vector<DirEntry>& out) const {
    CYPAKYR_RETURN_IF_ERROR(VirtualPath::validateRelative(relDir));
    std::string prefix(relDir);
    if (!prefix.empty()) {
        prefix.push_back('/');
    }
    std::map<std::string, DirEntry, std::less<>> children;
    for (std::size_t i = lowerBound(prefix);
         i < entries_.size() && entries_[i].path.substr(0, prefix.size()) == prefix; ++i) {
        const std::string_view rest = entries_[i].path.substr(prefix.size());
        const std::size_t slash = rest.find('/');
        DirEntry entry;
        if (slash == std::string_view::npos) {
            entry.name = std::string(rest);
            entry.size = entries_[i].originalSize;
        } else {
            entry.name = std::string(rest.substr(0, slash));
            entry.isDirectory = true;
        }
        children.try_emplace(entry.name, std::move(entry));
    }
    if (children.empty() && !relDir.empty()) {
        return Status(ErrorCode::NotFound, "not a directory");
    }
    for (auto& [name, entry] : children) {
        out.push_back(std::move(entry));
    }
    return Status::success();
}

// ---------------------------------------------------------------------------------------------------------
// PakArchiveMount
// ---------------------------------------------------------------------------------------------------------

Result<std::shared_ptr<PakArchiveMount>> PakArchiveMount::open(const std::filesystem::path& path,
                                                               PakOpenOptions options) {
    auto reader = PakReader::open(path, std::move(options));
    if (!reader) {
        return reader.status();
    }
    return std::make_shared<PakArchiveMount>(std::move(reader).value());
}

Result<std::size_t> PakArchiveMount::findFile(std::string_view rel) const {
    CYPAKYR_RETURN_IF_ERROR(VirtualPath::validateRelative(rel));
    const auto index = reader_->find(rel);
    if (!index || reader_->entry(*index).isTombstone()) {
        return Status(ErrorCode::NotFound, std::string(rel));
    }
    return *index;
}

Result<FileStat> PakArchiveMount::stat(std::string_view rel) const {
    CYPAKYR_RETURN_IF_ERROR(VirtualPath::validateRelative(rel));
    if (const auto index = reader_->find(rel)) {
        const PakEntryInfo& e = reader_->entry(*index);
        if (e.isTombstone()) {
            return Status(ErrorCode::NotFound, std::string(rel));
        }
        FileStat st;
        st.size = e.originalSize;
        st.modifiedTicks = e.contentHash; // content-addressed stamp: changes iff content changes
        return st;
    }
    if (reader_->isDirectory(rel)) {
        FileStat st;
        st.isDirectory = true;
        return st;
    }
    return Status(ErrorCode::NotFound, std::string(rel));
}

Result<std::size_t> PakArchiveMount::readRange(std::string_view rel, std::uint64_t offset, MutableByteSpan dst) const {
    auto index = findFile(rel);
    if (!index) {
        return index.status();
    }
    return reader_->readRange(*index, offset, dst);
}

Result<ByteBuffer> PakArchiveMount::readAll(std::string_view rel, std::uint64_t maxSize) const {
    auto index = findFile(rel);
    if (!index) {
        return index.status();
    }
    return reader_->readAll(*index, maxSize);
}

Status PakArchiveMount::list(std::string_view relDir, std::vector<DirEntry>& out) const {
    return reader_->listDirectory(relDir, out);
}

std::optional<std::uint64_t> PakArchiveMount::contentHash(std::string_view rel) const {
    auto index = findFile(rel);
    if (!index) {
        return std::nullopt;
    }
    return reader_->entry(*index).contentHash;
}

bool PakArchiveMount::isTombstoned(std::string_view rel) const {
    const auto index = reader_->find(rel);
    return index && reader_->entry(*index).isTombstone();
}

} // namespace cypakyr
