// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "Trace.h"
#include "cypakyr/vfs/MountPoint.h"

#include "PathUtil.h"
#include "cypakyr/core/ByteSource.h"
#include "cypakyr/vfs/VirtualPath.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <mutex>
#include <system_error>

namespace cypakyr {

// ---------------------------------------------------------------------------------------------------------
// IMount defaults
// ---------------------------------------------------------------------------------------------------------

Result<ByteBuffer> IMount::readAll(std::string_view rel, std::uint64_t maxSize) const {
    auto st = stat(rel);
    if (!st) {
        return st.status();
    }
    if (st->isDirectory) {
        return Status(ErrorCode::InvalidArgument, "cannot read a directory");
    }
    if (st->size > maxSize) {
        return Status(ErrorCode::LimitExceeded, "file exceeds the readAll size limit");
    }
    ByteBuffer buffer(static_cast<std::size_t>(st->size));
    std::size_t done = 0;
    while (done < buffer.size()) {
        auto got = readRange(rel, done, MutableByteSpan(buffer).subspan(done));
        if (!got) {
            return got.status();
        }
        if (*got == 0) {
            break; // file shrank while reading
        }
        done += *got;
    }
    buffer.resize(done);
    return buffer;
}

Status IMount::write(std::string_view rel, ByteSpan data) {
    (void)rel;
    (void)data;
    return Status(ErrorCode::Unsupported, "mount is read-only");
}

Status IMount::remove(std::string_view rel) {
    (void)rel;
    return Status(ErrorCode::Unsupported, "mount is read-only");
}

// ---------------------------------------------------------------------------------------------------------
// LocalDirMount
// ---------------------------------------------------------------------------------------------------------

Result<std::shared_ptr<LocalDirMount>> LocalDirMount::create(const std::filesystem::path& root, Options options) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.LocalDirMount.create");
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
        return Status(ErrorCode::NotFound, "mount root is not a directory: " + detail::utf8FromPath(root));
    }
    auto canonical = std::filesystem::canonical(root, ec);
    if (ec) {
        return Status(ErrorCode::IoError, "cannot canonicalize mount root: " + ec.message());
    }
    return std::shared_ptr<LocalDirMount>(new LocalDirMount(std::move(canonical), options));
}

Result<std::filesystem::path> LocalDirMount::resolveNative(std::string_view rel) const {
    CYPAKYR_RETURN_IF_ERROR(VirtualPath::validateRelative(rel));
    std::filesystem::path full = rel.empty() ? root_ : root_ / detail::pathFromUtf8(rel);
    if (!options_.allowSymlinkEscape) {
        std::error_code ec;
        const auto resolved = std::filesystem::weakly_canonical(full, ec);
        if (ec) {
            return Status(ErrorCode::IoError, "cannot resolve path: " + ec.message());
        }
        if (!detail::isWithinRoot(resolved, root_)) {
            return Status(ErrorCode::PathTraversal, "path escapes the mount root through a link");
        }
    }
    return full;
}

Result<FileStat> LocalDirMount::stat(std::string_view rel) const {
    auto full = resolveNative(rel);
    if (!full) {
        return full.status();
    }
    std::error_code ec;
    const auto status = std::filesystem::status(*full, ec);
    if (ec || !std::filesystem::exists(status)) {
        return Status(ErrorCode::NotFound, std::string(rel));
    }
    FileStat st;
    st.isDirectory = std::filesystem::is_directory(status);
    if (!st.isDirectory) {
        if (!std::filesystem::is_regular_file(status)) {
            return Status(ErrorCode::NotFound, "not a regular file");
        }
        st.size = std::filesystem::file_size(*full, ec);
        if (ec) {
            return Status(ErrorCode::IoError, ec.message());
        }
    }
    const auto mtime = std::filesystem::last_write_time(*full, ec);
    if (!ec) {
        st.modifiedTicks = static_cast<std::uint64_t>(mtime.time_since_epoch().count());
    }
    return st;
}

Result<std::size_t> LocalDirMount::readRange(std::string_view rel, std::uint64_t offset, MutableByteSpan dst) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.LocalDirMount.readRange");
    auto full = resolveNative(rel);
    if (!full) {
        return full.status();
    }
    std::error_code ec;
    if (std::filesystem::is_directory(*full, ec)) {
        return Status(ErrorCode::InvalidArgument, "cannot read a directory");
    }
    auto source = openFileByteSource(*full, false);
    if (!source) {
        return source.status();
    }
    return (*source)->readAt(offset, dst);
}

Status LocalDirMount::list(std::string_view relDir, std::vector<DirEntry>& out) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.LocalDirMount.list");
    auto full = resolveNative(relDir);
    if (!full) {
        return full.status();
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(*full, ec)) {
        return Status(ErrorCode::NotFound, "not a directory");
    }
    std::vector<DirEntry> entries;
    for (std::filesystem::directory_iterator it(*full, ec), end; !ec && it != end; it.increment(ec)) {
        std::string name = detail::utf8FromPath(it->path().filename());
        if (!VirtualPath::validateRelative(name).ok() || name.find('/') != std::string::npos ||
            name.find(".cypakyr-tmp-") != std::string::npos) {
            continue; // not representable as a safe virtual path: invisible through the VFS
        }
        std::error_code entryEc;
        DirEntry entry;
        entry.name = std::move(name);
        entry.isDirectory = it->is_directory(entryEc);
        if (!entry.isDirectory) {
            if (!it->is_regular_file(entryEc)) {
                continue;
            }
            entry.size = it->file_size(entryEc);
        }
        entries.push_back(std::move(entry));
    }
    if (ec) {
        return Status(ErrorCode::IoError, "directory iteration failed: " + ec.message());
    }
    std::sort(entries.begin(), entries.end(), [](const DirEntry& a, const DirEntry& b) { return a.name < b.name; });
    out.insert(out.end(), std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
    return Status::success();
}

Status LocalDirMount::write(std::string_view rel, ByteSpan data) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.LocalDirMount.write");
    if (!options_.writable) {
        return Status(ErrorCode::Unsupported, "mount is read-only");
    }
    if (rel.empty()) {
        return Status(ErrorCode::InvalidPath, "cannot write the mount root");
    }
    auto full = resolveNative(rel);
    if (!full) {
        return full.status();
    }
    std::error_code ec;
    std::filesystem::create_directories(full->parent_path(), ec);
    if (ec) {
        return Status(ErrorCode::IoError, "cannot create directories: " + ec.message());
    }
    // Unique temporary name: concurrent writers (AsyncIoQueue workers) never share a temp file.
    static std::atomic<std::uint64_t> counter{0};
    auto tmp = *full;
    tmp += ".cypakyr-tmp-" + std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
    {
        std::ofstream file(tmp, std::ios::binary | std::ios::trunc);
        if (!file) {
            return Status(ErrorCode::IoError, "cannot open file for writing");
        }
        if (!data.empty()) {
            file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        }
        if (!file) {
            return Status(ErrorCode::IoError, "write failed");
        }
    }
    std::filesystem::rename(tmp, *full, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return Status(ErrorCode::IoError, "atomic rename failed");
    }
    return Status::success();
}

Status LocalDirMount::remove(std::string_view rel) {
    if (!options_.writable) {
        return Status(ErrorCode::Unsupported, "mount is read-only");
    }
    auto full = resolveNative(rel);
    if (!full) {
        return full.status();
    }
    std::error_code ec;
    if (!std::filesystem::remove(*full, ec)) {
        return Status(ec ? ErrorCode::IoError : ErrorCode::NotFound, std::string(rel));
    }
    return Status::success();
}

std::optional<std::filesystem::path> LocalDirMount::nativePath(std::string_view rel) const {
    auto full = resolveNative(rel);
    if (!full) {
        return std::nullopt;
    }
    return *full;
}

std::optional<std::string> LocalDirMount::relativeFromNative(const std::filesystem::path& native) const {
    std::error_code ec;
    const auto resolved = std::filesystem::weakly_canonical(native, ec);
    if (ec || !detail::isWithinRoot(resolved, root_)) {
        return std::nullopt;
    }
    const auto relPath = resolved.lexically_relative(root_);
    if (relPath.empty()) {
        return std::nullopt;
    }
    auto rel = VirtualPath::normalizeRelative(detail::utf8FromPath(relPath));
    if (!rel || rel->empty()) {
        return std::nullopt;
    }
    return std::move(rel).value();
}

// ---------------------------------------------------------------------------------------------------------
// MemoryMount
// ---------------------------------------------------------------------------------------------------------

Status MemoryMount::addFile(std::string_view rel, ByteBuffer data) {
    auto key = VirtualPath::normalizeRelative(rel);
    if (!key) {
        return key.status();
    }
    if (key->empty()) {
        return Status(ErrorCode::InvalidPath, "empty file name");
    }
    std::unique_lock lock(mutex_);
    auto& slot = files_[*key];
    slot.bytes = std::make_shared<const ByteBuffer>(std::move(data));
    slot.revision = ++revisionCounter_;
    return Status::success();
}

Status MemoryMount::addFile(std::string_view rel, std::string_view text) {
    return addFile(rel, ByteBuffer(text.begin(), text.end()));
}

bool MemoryMount::removeFile(std::string_view rel) {
    auto key = VirtualPath::normalizeRelative(rel);
    if (!key) {
        return false;
    }
    std::unique_lock lock(mutex_);
    return files_.erase(*key) > 0;
}

void MemoryMount::clear() {
    std::unique_lock lock(mutex_);
    files_.clear();
}

std::size_t MemoryMount::fileCount() const {
    std::shared_lock lock(mutex_);
    return files_.size();
}

std::shared_ptr<const ByteBuffer> MemoryMount::find(std::string_view rel) const {
    std::shared_lock lock(mutex_);
    auto it = files_.find(rel);
    return it == files_.end() ? nullptr : it->second.bytes;
}

Result<FileStat> MemoryMount::stat(std::string_view rel) const {
    CYPAKYR_RETURN_IF_ERROR(VirtualPath::validateRelative(rel));
    std::shared_lock lock(mutex_);
    if (rel.empty()) {
        FileStat st;
        st.isDirectory = true;
        return st;
    }
    if (auto it = files_.find(rel); it != files_.end()) {
        FileStat st;
        st.size = it->second.bytes->size();
        st.modifiedTicks = it->second.revision;
        return st;
    }
    const std::string prefix = std::string(rel) + "/";
    auto it = files_.lower_bound(prefix);
    if (it != files_.end() && it->first.compare(0, prefix.size(), prefix) == 0) {
        FileStat st;
        st.isDirectory = true;
        return st;
    }
    return Status(ErrorCode::NotFound, std::string(rel));
}

Result<std::size_t> MemoryMount::readRange(std::string_view rel, std::uint64_t offset, MutableByteSpan dst) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.MemoryMount.readRange");
    CYPAKYR_RETURN_IF_ERROR(VirtualPath::validateRelative(rel));
    auto bytes = find(rel);
    if (!bytes) {
        return Status(ErrorCode::NotFound, std::string(rel));
    }
    if (offset > bytes->size()) {
        return Status(ErrorCode::InvalidArgument, "read offset beyond end of file");
    }
    const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(dst.size(), bytes->size() - offset));
    if (count > 0) {
        std::memcpy(dst.data(), bytes->data() + offset, count);
    }
    return count;
}

Result<ByteBuffer> MemoryMount::readAll(std::string_view rel, std::uint64_t maxSize) const {
    CYPAKYR_RETURN_IF_ERROR(VirtualPath::validateRelative(rel));
    auto bytes = find(rel);
    if (!bytes) {
        return Status(ErrorCode::NotFound, std::string(rel));
    }
    if (bytes->size() > maxSize) {
        return Status(ErrorCode::LimitExceeded, "file exceeds the readAll size limit");
    }
    return ByteBuffer(*bytes);
}

Status MemoryMount::list(std::string_view relDir, std::vector<DirEntry>& out) const {
    CYPAKYR_RETURN_IF_ERROR(VirtualPath::validateRelative(relDir));
    const std::string prefix = relDir.empty() ? std::string() : std::string(relDir) + "/";
    std::map<std::string, DirEntry> children;
    {
        std::shared_lock lock(mutex_);
        for (auto it = files_.lower_bound(prefix);
             it != files_.end() && it->first.compare(0, prefix.size(), prefix) == 0; ++it) {
            const std::string_view rest = std::string_view(it->first).substr(prefix.size());
            const std::size_t slash = rest.find('/');
            DirEntry entry;
            if (slash == std::string_view::npos) {
                entry.name = std::string(rest);
                entry.size = it->second.bytes->size();
            } else {
                entry.name = std::string(rest.substr(0, slash));
                entry.isDirectory = true;
            }
            children.emplace(entry.name, std::move(entry));
        }
    }
    if (children.empty() && !relDir.empty()) {
        return Status(ErrorCode::NotFound, "not a directory");
    }
    for (auto& [name, entry] : children) {
        out.push_back(std::move(entry));
    }
    return Status::success();
}

Status MemoryMount::write(std::string_view rel, ByteSpan data) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.MemoryMount.write");
    if (!writable_) {
        return Status(ErrorCode::Unsupported, "mount is read-only");
    }
    return addFile(rel, ByteBuffer(data.begin(), data.end()));
}

Status MemoryMount::remove(std::string_view rel) {
    if (!writable_) {
        return Status(ErrorCode::Unsupported, "mount is read-only");
    }
    return removeFile(rel) ? Status::success() : Status(ErrorCode::NotFound, std::string(rel));
}

} // namespace cypakyr
