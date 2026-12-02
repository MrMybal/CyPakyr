// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "Trace.h"
#include "cypakyr/pak/PakWriter.h"

#include "../vfs/PathUtil.h"
#include "cypakyr/core/ByteSource.h"
#include "cypakyr/core/Hash.h"
#include "cypakyr/vfs/VirtualPath.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <tuple>

namespace cypakyr {

using namespace pak;

// ---------------------------------------------------------------------------------------------------------
// Output sinks
// ---------------------------------------------------------------------------------------------------------

class PakWriter::Sink {
public:
    virtual ~Sink() = default;
    virtual Status patch(std::uint64_t offset, ByteSpan data) = 0;
    [[nodiscard]] std::uint64_t position() const noexcept { return position_; }

    /// Appends bytes; while page hashing is active, bytes past the header feed the per-page XXH64.
    Status append(ByteSpan data) {
        CYPAKYR_RETURN_IF_ERROR(appendRaw(data));
        if (pageSize_ != 0) {
            hashPages(position_, data);
        }
        position_ += data.size();
        return Status::success();
    }

    void startPageHashing(std::uint32_t pageSize) noexcept { pageSize_ = pageSize; }

    /// Closes the last page and stops hashing (call right before writing the index).
    std::vector<std::uint64_t> finishPageHashing() {
        if (pageSize_ != 0 && pageOpen_) {
            pageHashes_.push_back(hasher_.digest());
        }
        pageSize_ = 0;
        pageOpen_ = false;
        return std::move(pageHashes_);
    }

    Status appendZeros(std::uint64_t count) {
        static const Byte kZeros[4096] = {};
        while (count > 0) {
            const auto n = static_cast<std::size_t>(std::min<std::uint64_t>(count, sizeof(kZeros)));
            CYPAKYR_RETURN_IF_ERROR(append(ByteSpan(kZeros, n)));
            count -= n;
        }
        return Status::success();
    }

protected:
    virtual Status appendRaw(ByteSpan data) = 0;

private:
    void hashPages(std::uint64_t at, ByteSpan data) {
        std::size_t i = 0;
        if (at < kHeaderSize) { // the header is patched last: never hashed
            const auto skip = static_cast<std::size_t>(std::min<std::uint64_t>(kHeaderSize - at, data.size()));
            i += skip;
            at += skip;
        }
        while (i < data.size()) {
            const std::uint64_t page = at / pageSize_;
            if (!pageOpen_) {
                pageOpen_ = true;
                currentPage_ = page;
                hasher_.reset();
            } else if (page != currentPage_) {
                pageHashes_.push_back(hasher_.digest());
                currentPage_ = page;
                hasher_.reset();
            }
            const std::uint64_t pageEnd = (page + 1) * pageSize_;
            const auto n = static_cast<std::size_t>(std::min<std::uint64_t>(pageEnd - at, data.size() - i));
            hasher_.update(data.data() + i, n);
            i += n;
            at += n;
        }
    }

protected:
    std::uint64_t position_ = 0;

private:
    std::uint32_t pageSize_ = 0;
    bool pageOpen_ = false;
    std::uint64_t currentPage_ = 0;
    Xxh64Hasher hasher_;
    std::vector<std::uint64_t> pageHashes_;
};

namespace {

class MemorySink final : public PakWriter::Sink {
public:
    explicit MemorySink(ByteBuffer& out) : out_(out) { out_.clear(); }
    Status appendRaw(ByteSpan data) override {
        out_.insert(out_.end(), data.begin(), data.end());
        return Status::success();
    }
    Status patch(std::uint64_t offset, ByteSpan data) override {
        if (offset + data.size() > out_.size()) {
            return Status(ErrorCode::Internal, "patch outside buffer");
        }
        std::memcpy(out_.data() + offset, data.data(), data.size());
        return Status::success();
    }

private:
    ByteBuffer& out_;
};

class FileSink final : public PakWriter::Sink {
public:
    explicit FileSink(const std::filesystem::path& path) : file_(path, std::ios::binary | std::ios::trunc) {}
    [[nodiscard]] bool isOpen() const { return file_.is_open(); }
    Status appendRaw(ByteSpan data) override {
        file_.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!file_) {
            return Status(ErrorCode::IoError, "write failed");
        }
        return Status::success();
    }
    Status patch(std::uint64_t offset, ByteSpan data) override {
        file_.seekp(static_cast<std::streamoff>(offset));
        file_.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        file_.seekp(0, std::ios::end);
        return file_ ? Status::success() : Status(ErrorCode::IoError, "patch write failed");
    }
    Status close() {
        file_.close();
        return file_ ? Status::success() : Status(ErrorCode::IoError, "close failed");
    }

private:
    std::ofstream file_;
};

} // namespace

// ---------------------------------------------------------------------------------------------------------
// Input management
// ---------------------------------------------------------------------------------------------------------

PakWriter::PakWriter(PakWriteOptions options) : options_(std::move(options)) {
    if (!options_.compressors) {
        options_.compressors = PakCompressorRegistry::defaultRegistry();
    }
}

namespace {
Result<std::string> canonicalKey(std::string_view relPath) {
    auto key = VirtualPath::normalizeRelative(relPath);
    if (!key) {
        return key.status();
    }
    if (key->empty()) {
        return Status(ErrorCode::InvalidPath, "empty entry path");
    }
    return key;
}
} // namespace

Status PakWriter::addFile(std::string_view relPath, ByteBuffer data, std::optional<std::uint32_t> compressorId) {
    return addFile(relPath, std::make_shared<const ByteBuffer>(std::move(data)), compressorId);
}

Status PakWriter::addFile(std::string_view relPath, std::shared_ptr<const ByteBuffer> data,
                          std::optional<std::uint32_t> compressorId) {
    auto key = canonicalKey(relPath);
    if (!key) {
        return key.status();
    }
    if (!data) {
        return Status(ErrorCode::InvalidArgument, "null data");
    }
    InputEntry entry;
    entry.contentHash = xxh64(*data);
    entry.contentSize = data->size();
    entry.memory = std::move(data);
    entry.compressorId = compressorId;
    entries_.insert_or_assign(std::move(key).value(), std::move(entry));
    return Status::success();
}

Status PakWriter::addFileFromDisk(std::string_view relPath, const std::filesystem::path& source,
                                  std::optional<std::uint32_t> compressorId) {
    auto key = canonicalKey(relPath);
    if (!key) {
        return key.status();
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(source, ec)) {
        return Status(ErrorCode::NotFound, "not a regular file: " + detail::utf8FromPath(source));
    }
    InputEntry entry;
    entry.disk = source;
    entry.compressorId = compressorId;
    entries_.insert_or_assign(std::move(key).value(), std::move(entry));
    return Status::success();
}

Status PakWriter::addDirectory(const std::filesystem::path& root, std::string_view prefix) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakWriter.addDirectory");
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
        return Status(ErrorCode::NotFound, "not a directory: " + detail::utf8FromPath(root));
    }
    auto prefixKey = VirtualPath::normalizeRelative(prefix);
    if (!prefixKey) {
        return prefixKey.status();
    }
    for (std::filesystem::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) {
            continue;
        }
        const std::string rel = detail::utf8FromPath(it->path().lexically_relative(root));
        const std::string full = prefixKey->empty() ? rel : *prefixKey + "/" + rel;
        Status st = addFileFromDisk(full, it->path());
        if (!st.ok()) {
            return Status(st.code(), "cannot add '" + full + "': " + st.message());
        }
    }
    if (ec) {
        return Status(ErrorCode::IoError, "directory iteration failed: " + ec.message());
    }
    return Status::success();
}

Status PakWriter::addTombstone(std::string_view relPath) {
    auto key = canonicalKey(relPath);
    if (!key) {
        return key.status();
    }
    InputEntry entry;
    entry.tombstone = true;
    entries_.insert_or_assign(std::move(key).value(), std::move(entry));
    patch_ = true;
    return Status::success();
}

bool PakWriter::remove(std::string_view relPath) {
    auto key = VirtualPath::normalizeRelative(relPath);
    return key && entries_.erase(*key) > 0;
}

bool PakWriter::contains(std::string_view relPath) const {
    auto key = VirtualPath::normalizeRelative(relPath);
    return key && entries_.find(*key) != entries_.end();
}

void PakWriter::setPatch(std::uint64_t baseIndexChecksum) noexcept {
    patch_ = true;
    baseIndexChecksum_ = baseIndexChecksum;
}

Result<std::shared_ptr<const ByteBuffer>> PakWriter::load(const InputEntry& entry) const {
    if (entry.memory) {
        return entry.memory;
    }
    auto source = openFileByteSource(entry.disk, false);
    if (!source) {
        return source.status();
    }
    auto buffer = std::make_shared<ByteBuffer>(static_cast<std::size_t>((*source)->size()));
    CYPAKYR_RETURN_IF_ERROR(readExact(**source, 0, *buffer));
    return std::shared_ptr<const ByteBuffer>(std::move(buffer));
}

Result<std::pair<std::uint64_t, std::uint64_t>> PakWriter::hashOf(const InputEntry& entry) const {
    if (!entry.contentHash) {
        auto data = load(entry);
        if (!data) {
            return data.status();
        }
        entry.contentHash = xxh64(**data);
        entry.contentSize = (*data)->size();
    }
    return std::make_pair(*entry.contentHash, *entry.contentSize);
}

// ---------------------------------------------------------------------------------------------------------
// Patch generation
// ---------------------------------------------------------------------------------------------------------

Result<PakPatchSummary> PakWriter::makePatchAgainst(const PakReader& base) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakWriter.makePatchAgainst");
    // Non-owning alias: `base` outlives this call.
    std::shared_ptr<const PakReader> alias(std::shared_ptr<const PakReader>(), &base);
    return makePatchAgainst(std::vector<std::shared_ptr<const PakReader>>{alias});
}

Result<PakPatchSummary> PakWriter::makePatchAgainst(const std::vector<std::shared_ptr<const PakReader>>& layers) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakWriter.makePatchAgainst");
    if (layers.empty()) {
        return Status(ErrorCode::InvalidArgument, "no base layer");
    }
    std::map<std::string, std::pair<std::uint64_t, std::uint64_t>, std::less<>> view;
    for (const auto& layer : layers) {
        if (!layer) {
            return Status(ErrorCode::InvalidArgument, "null base layer");
        }
        for (const PakEntryInfo& e : layer->entries()) {
            if (e.isTombstone()) {
                view.erase(std::string(e.path));
            } else {
                view.insert_or_assign(std::string(e.path), std::make_pair(e.contentHash, e.originalSize));
            }
        }
    }
    PakPatchSummary summary;
    // Paths present below but absent from the new content set become tombstones (decided before pruning).
    for (const auto& [path, info] : view) {
        (void)info;
        if (entries_.find(path) == entries_.end()) {
            summary.removed.push_back(path);
        }
    }
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->second.tombstone) {
            ++it;
            continue;
        }
        auto hash = hashOf(it->second);
        if (!hash) {
            return hash.status();
        }
        const auto found = view.find(it->first);
        if (found == view.end()) {
            summary.added.push_back(it->first);
            ++it;
        } else if (found->second == *hash) {
            ++summary.unchanged;
            it = entries_.erase(it);
        } else {
            summary.modified.push_back(it->first);
            ++it;
        }
    }
    for (const auto& path : summary.removed) {
        InputEntry tomb;
        tomb.tombstone = true;
        entries_.emplace(path, std::move(tomb));
    }
    setPatch(layers.back()->indexChecksum());
    return summary;
}

// ---------------------------------------------------------------------------------------------------------
// Serialization
// ---------------------------------------------------------------------------------------------------------

Result<PakWriteStats> PakWriter::writeToMemory(ByteBuffer& out) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakWriter.writeToMemory");
    MemorySink sink(out);
    return writeTo(sink);
}

Result<PakWriteStats> PakWriter::writeToFile(const std::filesystem::path& path) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakWriter.writeToFile");
    std::filesystem::path tmp = path;
    tmp += ".tmp";
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    Result<PakWriteStats> stats = Status(ErrorCode::Internal, "not written");
    {
        FileSink sink(tmp);
        if (!sink.isOpen()) {
            return Status(ErrorCode::IoError, "cannot create " + detail::utf8FromPath(tmp));
        }
        stats = writeTo(sink);
        Status closed = sink.close();
        if (stats.ok() && !closed.ok()) {
            stats = closed;
        }
    }
    if (!stats.ok()) {
        std::filesystem::remove(tmp, ec);
        return stats;
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return Status(ErrorCode::IoError, "cannot rename archive into place");
    }
    return stats;
}

Result<PakWriteStats> PakWriter::writeTo(Sink& sink) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.PakWriter.writeTo");
    if (!isPowerOfTwo(options_.dataAlignment) || options_.dataAlignment > kMaxAlignment) {
        return Status(ErrorCode::InvalidArgument, "data alignment must be a power of two <= 1 MiB");
    }
    if (!isPowerOfTwo(options_.blockSize) || options_.blockSize < kMinBlockSize || options_.blockSize > kMaxBlockSize) {
        return Status(ErrorCode::InvalidArgument, "block size must be a power of two in [4 KiB, 16 MiB]");
    }
    if (entries_.size() > 0xFFFFFFFFull) {
        return Status(ErrorCode::LimitExceeded, "too many entries");
    }
    if (options_.pageHashSize != 0 && (!isPowerOfTwo(options_.pageHashSize) ||
                                       options_.pageHashSize < kMinPageHashSize ||
                                       options_.pageHashSize > kMaxPageHashSize)) {
        return Status(ErrorCode::InvalidArgument, "page hash size must be 0 or a power of two in [512, 1 MiB]");
    }

    struct Blob {
        const InputEntry* source = nullptr;
        std::uint64_t dataOffset = 0;
        std::uint64_t storedSize = 0;
        std::uint32_t firstBlock = 0;
    };
    using BlobKey = std::tuple<std::uint64_t, std::uint64_t, std::uint32_t>;
    std::multimap<BlobKey, Blob> blobs;

    PakWriteStats stats;
    std::vector<PakEntryRecord> records;
    records.reserve(entries_.size());
    std::vector<PakBlockRecord> blockRecords;
    std::string strings;

    CYPAKYR_RETURN_IF_ERROR(sink.appendZeros(kHeaderSize));
    sink.startPageHashing(options_.pageHashSize);
    ByteBuffer compressed;

    for (const auto& [path, input] : entries_) {
        PakEntryRecord rec;
        if (strings.size() + path.size() > 0xFFFFFFFFull) {
            return Status(ErrorCode::LimitExceeded, "string table too large");
        }
        rec.pathOffset = static_cast<std::uint32_t>(strings.size());
        rec.pathLength = static_cast<std::uint32_t>(path.size());
        rec.pathHash = pathHash64(path);
        strings += path;
        ++stats.entryCount;

        if (input.tombstone) {
            rec.flags = kEntryFlagTombstone;
            records.push_back(rec);
            ++stats.tombstoneCount;
            continue;
        }
        ++stats.fileCount;
        auto loaded = load(input);
        if (!loaded) {
            return Status(loaded.code(), path + ": " + loaded.status().message());
        }
        const ByteBuffer& data = **loaded;
        rec.contentHash = xxh64(data);
        rec.originalSize = data.size();
        rec.compressorId = input.compressorId.value_or(options_.defaultCompressorId);
        const IPakCompressor* codec = nullptr;
        if (rec.compressorId != CompressorIds::StoredRaw) {
            codec = options_.compressors->find(rec.compressorId);
            if (codec == nullptr) {
                return Status(ErrorCode::Unsupported, "unknown compressor id for " + path);
            }
            rec.blockSize = options_.blockSize;
        }
        stats.originalBytes += data.size();
        if (data.empty()) {
            records.push_back(rec);
            continue;
        }

        const BlobKey key{rec.contentHash, rec.originalSize, rec.compressorId};
        bool deduped = false;
        if (options_.deduplicate) {
            for (auto [it, end] = blobs.equal_range(key); it != end; ++it) {
                auto other = load(*it->second.source);
                if (other && **other == data) {
                    rec.dataOffset = it->second.dataOffset;
                    rec.storedSize = it->second.storedSize;
                    rec.firstBlock = it->second.firstBlock;
                    deduped = true;
                    ++stats.dedupedEntryCount;
                    stats.bytesSavedByDedup += rec.storedSize;
                    break;
                }
            }
        }
        if (!deduped) {
            const std::uint64_t aligned = alignUp(sink.position(), options_.dataAlignment);
            CYPAKYR_RETURN_IF_ERROR(sink.appendZeros(aligned - sink.position()));
            rec.dataOffset = aligned;
            if (codec == nullptr) {
                CYPAKYR_RETURN_IF_ERROR(sink.append(data));
            } else {
                if (blockRecords.size() > 0xFFFFFFFFull) {
                    return Status(ErrorCode::LimitExceeded, "too many blocks");
                }
                rec.firstBlock = static_cast<std::uint32_t>(blockRecords.size());
                for (std::size_t at = 0; at < data.size(); at += options_.blockSize) {
                    const std::size_t len = std::min<std::size_t>(options_.blockSize, data.size() - at);
                    const ByteSpan block(data.data() + at, len);
                    PakBlockRecord blk;
                    blk.offset = sink.position() - rec.dataOffset;
                    compressed.resize(std::max(codec->maxCompressedSize(len), len));
                    auto packed = codec->compress(block, compressed);
                    if (packed && *packed > 0 && *packed < len) {
                        blk.storedSize = static_cast<std::uint32_t>(*packed);
                        CYPAKYR_RETURN_IF_ERROR(sink.append(ByteSpan(compressed.data(), *packed)));
                    } else {
                        blk.storedSize = static_cast<std::uint32_t>(len);
                        blk.flags = kBlockFlagRaw;
                        CYPAKYR_RETURN_IF_ERROR(sink.append(block));
                    }
                    blockRecords.push_back(blk);
                }
            }
            rec.storedSize = sink.position() - rec.dataOffset;
            stats.storedBytes += rec.storedSize;
            ++stats.uniqueBlobCount;
            blobs.emplace(key, Blob{&input, rec.dataOffset, rec.storedSize, rec.firstBlock});
        }
        records.push_back(rec);
    }

    // Index.
    const std::uint64_t indexOffset = alignUp(sink.position(), kIndexAlignment);
    CYPAKYR_RETURN_IF_ERROR(sink.appendZeros(indexOffset - sink.position()));
    const std::vector<std::uint64_t> pageHashes = sink.finishPageHashing();
    if (pageHashes.size() != pageHashCountFor(indexOffset, options_.pageHashSize) || pageHashes.size() > 0xFFFFFFFFull) {
        return Status(ErrorCode::Internal, "page hash table size mismatch");
    }
    PakIndexPreamble pre;
    pre.blockCount = static_cast<std::uint32_t>(blockRecords.size());
    pre.stringTableSize = static_cast<std::uint32_t>(strings.size());
    pre.baseIndexChecksum = patch_ ? baseIndexChecksum_ : 0;
    const bool withPages = !pageHashes.empty();
    pre.pageSize = withPages ? options_.pageHashSize : 0u;
    pre.pageHashCount = static_cast<std::uint32_t>(pageHashes.size());
    ByteBuffer index(kIndexPreambleSize + records.size() * kEntryRecordSize + blockRecords.size() * kBlockRecordSize +
                     strings.size() + pageHashes.size() * kPageHashRecordSize);
    encodePreamble(pre, index.data());
    std::size_t at = kIndexPreambleSize;
    for (const auto& rec : records) {
        encodeEntry(rec, index.data() + at);
        at += kEntryRecordSize;
    }
    for (const auto& blk : blockRecords) {
        encodeBlock(blk, index.data() + at);
        at += kBlockRecordSize;
    }
    if (!strings.empty()) {
        std::memcpy(index.data() + at, strings.data(), strings.size());
        at += strings.size();
    }
    for (const std::uint64_t h : pageHashes) {
        storeU64(index.data() + at, h);
        at += kPageHashRecordSize;
    }
    CYPAKYR_RETURN_IF_ERROR(sink.append(index));

    PakHeader header;
    header.entryCount = static_cast<std::uint32_t>(records.size());
    header.dataAlignment = options_.dataAlignment;
    header.indexOffset = indexOffset;
    header.indexSize = index.size();
    header.flags = (patch_ ? kHeaderFlagPatch : 0u) | (withPages ? kHeaderFlagPageHashes : 0u);
    header.indexChecksum = xxh64(index);
    std::uint8_t headerBytes[kHeaderSize];
    encodeHeader(header, headerBytes);
    CYPAKYR_RETURN_IF_ERROR(sink.patch(0, ByteSpan(headerBytes, kHeaderSize)));

    stats.archiveSize = sink.position();
    stats.indexChecksum = header.indexChecksum;
    return stats;
}

// ---------------------------------------------------------------------------------------------------------
// Diff
// ---------------------------------------------------------------------------------------------------------

PakDiff diffPaks(const PakReader& from, const PakReader& to) {
    PakDiff diff;
    auto a = from.entries();
    auto b = to.entries();
    std::size_t i = 0;
    std::size_t j = 0;
    auto live = [](const PakEntryInfo& e) { return !e.isTombstone(); };
    while (i < a.size() || j < b.size()) {
        if (i < a.size() && !live(a[i])) {
            ++i;
            continue;
        }
        if (j < b.size() && !live(b[j])) {
            ++j;
            continue;
        }
        if (j >= b.size() || (i < a.size() && a[i].path < b[j].path)) {
            diff.removed.emplace_back(a[i++].path);
        } else if (i >= a.size() || b[j].path < a[i].path) {
            diff.added.emplace_back(b[j++].path);
        } else {
            if (a[i].contentHash == b[j].contentHash && a[i].originalSize == b[j].originalSize) {
                ++diff.unchanged;
            } else {
                diff.modified.emplace_back(a[i].path);
            }
            ++i;
            ++j;
        }
    }
    return diff;
}

} // namespace cypakyr
