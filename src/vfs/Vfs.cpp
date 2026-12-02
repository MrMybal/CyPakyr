// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "Trace.h"
#include "cypakyr/vfs/Vfs.h"

#include <algorithm>
#include <map>

namespace cypakyr {

Vfs::Vfs(VfsConfig config) : config_(config), table_(std::make_shared<const MountTable>()) {}

std::shared_ptr<const Vfs::MountTable> Vfs::snapshot() const {
    std::lock_guard lock(mutex_);
    return table_;
}

Result<MountId> Vfs::mount(const VirtualPath& mountPoint, std::shared_ptr<IMount> backend, MountPriority priority,
                           std::string name) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.mount");
    if (!backend) {
        return Status(ErrorCode::InvalidArgument, "null mount backend");
    }
    std::lock_guard lock(mutex_);
    auto table = std::make_shared<MountTable>(*table_);
    MountRecord record;
    record.info.id = nextId_++;
    record.info.mountPoint = mountPoint;
    record.info.priority = priority;
    record.info.name = name.empty() ? std::string(backend->kind()) : std::move(name);
    record.info.kind = std::string(backend->kind());
    record.info.sequence = nextSequence_++;
    record.backend = std::move(backend);
    const MountId id = record.info.id;
    table->push_back(std::move(record));
    std::stable_sort(table->begin(), table->end(), [](const MountRecord& a, const MountRecord& b) {
        if (a.info.priority != b.info.priority) {
            return a.info.priority > b.info.priority;
        }
        return a.info.sequence > b.info.sequence;
    });
    table_ = std::move(table);
    generation_.fetch_add(1, std::memory_order_acq_rel);
    return id;
}

Result<MountId> Vfs::mount(std::string_view mountPoint, std::shared_ptr<IMount> backend, MountPriority priority,
                           std::string name) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.mount");
    auto mp = VirtualPath::parse(mountPoint);
    if (!mp) {
        return mp.status();
    }
    return mount(*mp, std::move(backend), priority, std::move(name));
}

Status Vfs::unmount(MountId id) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.unmount");
    std::lock_guard lock(mutex_);
    auto table = std::make_shared<MountTable>(*table_);
    const auto it = std::find_if(table->begin(), table->end(), [id](const MountRecord& r) { return r.info.id == id; });
    if (it == table->end()) {
        return Status(ErrorCode::NotFound, "unknown mount id");
    }
    table->erase(it);
    table_ = std::move(table);
    generation_.fetch_add(1, std::memory_order_acq_rel);
    return Status::success();
}

void Vfs::unmountAll() {
    std::lock_guard lock(mutex_);
    table_ = std::make_shared<const MountTable>();
    generation_.fetch_add(1, std::memory_order_acq_rel);
}

std::vector<MountInfo> Vfs::mounts() const {
    const auto table = snapshot();
    std::vector<MountInfo> out;
    out.reserve(table->size());
    for (const auto& r : *table) {
        out.push_back(r.info);
    }
    return out;
}

std::shared_ptr<IMount> Vfs::backend(MountId id) const {
    const auto table = snapshot();
    for (const auto& r : *table) {
        if (r.info.id == id) {
            return r.backend;
        }
    }
    return nullptr;
}

Result<ResolvedFile> Vfs::resolve(const VirtualPath& path) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.resolve");
    const auto table = snapshot();
    for (const auto& r : *table) {
        if (!path.isUnder(r.info.mountPoint)) {
            continue;
        }
        const std::string_view rel = path.relativeTo(r.info.mountPoint);
        if (rel.empty()) {
            continue; // the mount point itself is a directory
        }
        if (r.backend->isTombstoned(rel)) {
            return Status(ErrorCode::NotFound, path.str() + " (deleted by " + r.info.name + ")");
        }
        auto st = r.backend->stat(rel);
        if (st && !st->isDirectory) {
            ResolvedFile resolved;
            resolved.mount = r.backend;
            resolved.relative = std::string(rel);
            resolved.mountId = r.info.id;
            resolved.priority = r.info.priority;
            return resolved;
        }
    }
    return Status(ErrorCode::NotFound, path.str());
}

Result<ResolvedFile> Vfs::resolve(std::string_view path) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.resolve");
    auto vp = VirtualPath::parse(path);
    if (!vp) {
        return vp.status();
    }
    return resolve(*vp);
}

std::vector<MountInfo> Vfs::providers(const VirtualPath& path) const {
    std::vector<MountInfo> out;
    const auto table = snapshot();
    for (const auto& r : *table) {
        if (!path.isUnder(r.info.mountPoint)) {
            continue;
        }
        const std::string_view rel = path.relativeTo(r.info.mountPoint);
        if (rel.empty()) {
            continue;
        }
        if (r.backend->isTombstoned(rel)) {
            out.push_back(r.info);
            break;
        }
        auto st = r.backend->stat(rel);
        if (st && !st->isDirectory) {
            out.push_back(r.info);
        }
    }
    return out;
}

bool Vfs::exists(const VirtualPath& path) const { return stat(path).ok(); }

bool Vfs::exists(std::string_view path) const {
    auto vp = VirtualPath::parse(path);
    return vp && exists(*vp);
}

Result<FileStat> Vfs::stat(const VirtualPath& path) const {
    if (auto resolved = resolve(path)) {
        return resolved->mount->stat(resolved->relative);
    }
    // Not a file: maybe a directory provided by any mount (or an ancestor of a mount point).
    const auto table = snapshot();
    for (const auto& r : *table) {
        if (r.info.mountPoint.isUnder(path)) {
            FileStat st;
            st.isDirectory = true;
            return st;
        }
        if (path.isUnder(r.info.mountPoint)) {
            auto st = r.backend->stat(path.relativeTo(r.info.mountPoint));
            if (st && st->isDirectory) {
                return st;
            }
        }
    }
    return Status(ErrorCode::NotFound, path.str());
}

Result<FileStat> Vfs::stat(std::string_view path) const {
    auto vp = VirtualPath::parse(path);
    if (!vp) {
        return vp.status();
    }
    return stat(*vp);
}

Result<ByteBuffer> Vfs::readAll(const VirtualPath& path) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.readAll");
    auto resolved = resolve(path);
    if (!resolved) {
        return resolved.status();
    }
    return resolved->mount->readAll(resolved->relative, config_.maxReadAllSize);
}

Result<ByteBuffer> Vfs::readAll(std::string_view path) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.readAll");
    auto vp = VirtualPath::parse(path);
    if (!vp) {
        return vp.status();
    }
    return readAll(*vp);
}

Result<ByteBuffer> Vfs::readRange(const VirtualPath& path, ByteRange range) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.readRange");
    auto resolved = resolve(path);
    if (!resolved) {
        return resolved.status();
    }
    auto st = resolved->mount->stat(resolved->relative);
    if (!st) {
        return st.status();
    }
    if (range.offset > st->size || range.size > st->size - range.offset) {
        return Status(ErrorCode::InvalidArgument, "byte range outside file");
    }
    if (range.size > config_.maxReadAllSize) {
        return Status(ErrorCode::LimitExceeded, "byte range exceeds the read size limit");
    }
    ByteBuffer buffer(static_cast<std::size_t>(range.size));
    std::size_t done = 0;
    while (done < buffer.size()) {
        auto got = resolved->mount->readRange(resolved->relative, range.offset + done,
                                              MutableByteSpan(buffer).subspan(done));
        if (!got) {
            return got.status();
        }
        if (*got == 0) {
            return Status(ErrorCode::Truncated, "file shrank while reading");
        }
        done += *got;
    }
    return buffer;
}

Result<ByteBuffer> Vfs::readRange(std::string_view path, ByteRange range) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.readRange");
    auto vp = VirtualPath::parse(path);
    if (!vp) {
        return vp.status();
    }
    return readRange(*vp, range);
}

Result<std::size_t> Vfs::readInto(const VirtualPath& path, std::uint64_t offset, MutableByteSpan dst) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.readInto");
    auto resolved = resolve(path);
    if (!resolved) {
        return resolved.status();
    }
    return resolved->mount->readRange(resolved->relative, offset, dst);
}

Result<std::vector<DirEntry>> Vfs::list(const VirtualPath& dir) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.list");
    const auto table = snapshot();
    std::map<std::string, std::optional<DirEntry>> merged; // nullopt = hidden by a tombstone
    bool found = false;
    for (const auto& r : *table) {
        if (r.info.mountPoint.isUnder(dir) && !(r.info.mountPoint == dir)) {
            // A mount point below `dir` shows up as a directory entry for its next segment.
            const std::string_view rest = r.info.mountPoint.relativeTo(dir);
            DirEntry entry;
            entry.name = std::string(rest.substr(0, rest.find('/')));
            entry.isDirectory = true;
            merged.try_emplace(entry.name, std::move(entry));
            found = true;
            continue;
        }
        if (!dir.isUnder(r.info.mountPoint)) {
            continue;
        }
        const std::string relDir(dir.relativeTo(r.info.mountPoint));
        std::vector<DirEntry> entries;
        if (!r.backend->list(relDir, entries).ok()) {
            continue;
        }
        found = true;
        for (auto& entry : entries) {
            if (merged.count(entry.name) != 0) {
                continue; // a higher-priority mount already decided this name
            }
            const std::string childRel = relDir.empty() ? entry.name : relDir + "/" + entry.name;
            if (!entry.isDirectory && r.backend->isTombstoned(childRel)) {
                merged.emplace(entry.name, std::nullopt);
                continue;
            }
            std::string key = entry.name;
            merged.emplace(std::move(key), std::move(entry));
        }
    }
    if (!found && !dir.isRoot()) {
        return Status(ErrorCode::NotFound, dir.str());
    }
    std::vector<DirEntry> out;
    out.reserve(merged.size());
    for (auto& [name, entry] : merged) {
        if (entry) {
            out.push_back(std::move(*entry));
        }
    }
    return out;
}

Result<std::vector<DirEntry>> Vfs::list(std::string_view dir) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.list");
    auto vp = VirtualPath::parse(dir);
    if (!vp) {
        return vp.status();
    }
    return list(*vp);
}

Status Vfs::write(const VirtualPath& path, ByteSpan data) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.Vfs.write");
    const auto table = snapshot();
    for (const auto& r : *table) {
        if (r.backend->isWritable() && path.isUnder(r.info.mountPoint) && !(path == r.info.mountPoint)) {
            return r.backend->write(path.relativeTo(r.info.mountPoint), data);
        }
    }
    return Status(ErrorCode::Unsupported, "no writable mount covers " + path.str());
}

std::optional<std::filesystem::path> Vfs::nativePath(const VirtualPath& path) const {
    auto resolved = resolve(path);
    if (!resolved) {
        return std::nullopt;
    }
    return resolved->mount->nativePath(resolved->relative);
}

std::vector<VirtualPath> Vfs::virtualPathsFromNative(const std::filesystem::path& native) const {
    std::vector<VirtualPath> out;
    const auto table = snapshot();
    for (const auto& r : *table) {
        auto rel = r.backend->relativeFromNative(native);
        if (!rel) {
            continue;
        }
        auto vp = r.info.mountPoint.join(*rel);
        if (vp && std::find(out.begin(), out.end(), *vp) == out.end()) {
            out.push_back(std::move(vp).value());
        }
    }
    return out;
}

} // namespace cypakyr
