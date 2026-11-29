// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"
#include "cypakyr/vfs/MountPoint.h"
#include "cypakyr/vfs/VirtualPath.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cypakyr {

using MountId = std::uint32_t;
inline constexpr MountId kInvalidMountId = 0;

struct MountInfo {
    MountId id = kInvalidMountId;
    VirtualPath mountPoint;
    MountPriority priority = MountPriorities::Base;
    std::string name;
    std::string kind;
    std::uint64_t sequence = 0; ///< Mount order: on equal priority, the most recent mount wins.
};

/// Result of resolving a virtual path: the winning mount and the mount-relative key.
struct ResolvedFile {
    std::shared_ptr<IMount> mount;
    std::string relative;
    MountId mountId = kInvalidMountId;
    MountPriority priority = 0;
};

struct VfsConfig {
    /// readAll() refuses larger files (allocation-bomb guard); use readRange()/streaming for big payloads.
    std::uint64_t maxReadAllSize = 2ull << 30;
};

/// Virtual File System with prioritized overlay mounts (Base 0 < DLC/Patch 100 < Mods 200 < DevLocal 1000).
///
/// Resolution: mounts are scanned by descending priority (then most recent first); the first mount that has the
/// file wins. A mount that *tombstones* the path (patch paks) stops the scan: the file is reported as NotFound
/// even if lower-priority mounts still contain it.
///
/// Thread-safety: every method may be called concurrently. Mount/unmount publish a new immutable mount table
/// (copy-on-write); in-flight reads keep the previous table alive through shared ownership.
class Vfs {
public:
    explicit Vfs(VfsConfig config = {});
    Vfs(const Vfs&) = delete;
    Vfs& operator=(const Vfs&) = delete;

    [[nodiscard]] Result<MountId> mount(const VirtualPath& mountPoint, std::shared_ptr<IMount> backend,
                                        MountPriority priority, std::string name = {});
    [[nodiscard]] Result<MountId> mount(std::string_view mountPoint, std::shared_ptr<IMount> backend,
                                        MountPriority priority, std::string name = {});
    Status unmount(MountId id);
    void unmountAll();
    /// Mounts in resolution order (highest priority first).
    [[nodiscard]] std::vector<MountInfo> mounts() const;
    [[nodiscard]] std::shared_ptr<IMount> backend(MountId id) const;

    [[nodiscard]] Result<ResolvedFile> resolve(const VirtualPath& path) const;
    [[nodiscard]] Result<ResolvedFile> resolve(std::string_view path) const;
    /// Every mount providing `path` in resolution order, stopping at a tombstone (overlay debugging / tooling).
    [[nodiscard]] std::vector<MountInfo> providers(const VirtualPath& path) const;

    [[nodiscard]] bool exists(const VirtualPath& path) const;
    [[nodiscard]] bool exists(std::string_view path) const;
    [[nodiscard]] Result<FileStat> stat(const VirtualPath& path) const;
    [[nodiscard]] Result<FileStat> stat(std::string_view path) const;
    [[nodiscard]] Result<ByteBuffer> readAll(const VirtualPath& path) const;
    [[nodiscard]] Result<ByteBuffer> readAll(std::string_view path) const;
    /// Reads exactly `range` (must lie inside the file, else InvalidArgument).
    [[nodiscard]] Result<ByteBuffer> readRange(const VirtualPath& path, ByteRange range) const;
    [[nodiscard]] Result<ByteBuffer> readRange(std::string_view path, ByteRange range) const;
    /// Reads up to `dst.size()` bytes at `offset` into caller memory (zero allocation); returns the byte count.
    [[nodiscard]] Result<std::size_t> readInto(const VirtualPath& path, std::uint64_t offset,
                                               MutableByteSpan dst) const;
    /// Merged listing of a directory across all mounts (tombstoned entries hidden), sorted by name.
    [[nodiscard]] Result<std::vector<DirEntry>> list(const VirtualPath& dir) const;
    [[nodiscard]] Result<std::vector<DirEntry>> list(std::string_view dir) const;
    /// Writes through the highest-priority writable mount covering `path`.
    Status write(const VirtualPath& path, ByteSpan data);

    [[nodiscard]] std::optional<std::filesystem::path> nativePath(const VirtualPath& path) const;
    /// Maps a native file (e.g. from a FileWatcher event) to every virtual path it backs.
    [[nodiscard]] std::vector<VirtualPath> virtualPathsFromNative(const std::filesystem::path& native) const;

    /// Increments on every mount/unmount (cache invalidation).
    [[nodiscard]] std::uint64_t generation() const noexcept { return generation_.load(std::memory_order_acquire); }
    [[nodiscard]] const VfsConfig& config() const noexcept { return config_; }

private:
    struct MountRecord {
        MountInfo info;
        std::shared_ptr<IMount> backend;
    };
    using MountTable = std::vector<MountRecord>;

    [[nodiscard]] std::shared_ptr<const MountTable> snapshot() const;

    VfsConfig config_;
    mutable std::mutex mutex_;
    std::shared_ptr<const MountTable> table_;
    MountId nextId_ = 1;
    std::uint64_t nextSequence_ = 1;
    std::atomic<std::uint64_t> generation_{0};
};

} // namespace cypakyr
