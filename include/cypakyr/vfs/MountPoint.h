// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

namespace cypakyr {

struct FileStat {
    std::uint64_t size = 0;
    /// Opaque, monotonic-per-file modification stamp (0 when the backend has none, e.g. archives).
    std::uint64_t modifiedTicks = 0;
    bool isDirectory = false;
};

struct DirEntry {
    std::string name;
    bool isDirectory = false;
    std::uint64_t size = 0;

    friend bool operator==(const DirEntry&, const DirEntry&) = default;
};

/// A mount backend. All `rel` arguments are canonical mount-relative keys ("a/b/c", "" = mount root); every
/// implementation re-validates them (defense in depth against path traversal).
/// Implementations must be safe for concurrent reads from several threads.
class IMount {
public:
    virtual ~IMount() = default;

    /// Backend kind: "LocalDir", "Memory", "PakArchive", "AndroidApk", ...
    [[nodiscard]] virtual std::string_view kind() const noexcept = 0;
    /// NotFound when absent. `rel == ""` designates the mount root directory.
    [[nodiscard]] virtual Result<FileStat> stat(std::string_view rel) const = 0;
    /// Reads up to `dst.size()` bytes at `offset`; returns the byte count (short only at end of file).
    /// `offset > size` is an InvalidArgument error.
    [[nodiscard]] virtual Result<std::size_t> readRange(std::string_view rel, std::uint64_t offset,
                                                        MutableByteSpan dst) const = 0;
    /// Reads the whole file; refuses files larger than `maxSize` (allocation-bomb guard).
    [[nodiscard]] virtual Result<ByteBuffer> readAll(std::string_view rel, std::uint64_t maxSize) const;
    /// Lists the direct children of a directory (sorted by name).
    [[nodiscard]] virtual Status list(std::string_view relDir, std::vector<DirEntry>& out) const = 0;
    /// XXH64 of the whole file when the backend knows it (archives); lets streaming readers verify integrity.
    [[nodiscard]] virtual std::optional<std::uint64_t> contentHash(std::string_view rel) const {
        return (void)rel, std::nullopt;
    }
    /// True if this mount explicitly deletes `rel` from lower-priority mounts (patch pak tombstones).
    [[nodiscard]] virtual bool isTombstoned(std::string_view rel) const { return (void)rel, false; }

    [[nodiscard]] virtual bool isWritable() const noexcept { return false; }
    [[nodiscard]] virtual Status write(std::string_view rel, ByteSpan data);
    [[nodiscard]] virtual Status remove(std::string_view rel);

    /// Native file behind `rel`, if any (used by hot-reload to map OS events back to virtual paths).
    [[nodiscard]] virtual std::optional<std::filesystem::path> nativePath(std::string_view rel) const {
        return (void)rel, std::nullopt;
    }
    /// Native root directory watched for hot-reload, if any.
    [[nodiscard]] virtual std::optional<std::filesystem::path> nativeRoot() const { return std::nullopt; }
    /// Inverse of nativePath(): canonical relative key for a native file located under this mount.
    [[nodiscard]] virtual std::optional<std::string> relativeFromNative(const std::filesystem::path& native) const {
        return (void)native, std::nullopt;
    }
};

/// Loose files from a directory on disk (dev / editor / mods). Symlinks escaping the root are refused by default.
class LocalDirMount final : public IMount {
public:
    struct Options {
        bool writable = false;
        bool allowSymlinkEscape = false;
    };

    [[nodiscard]] static Result<std::shared_ptr<LocalDirMount>> create(const std::filesystem::path& root,
                                                                     Options options);
    [[nodiscard]] static Result<std::shared_ptr<LocalDirMount>> create(const std::filesystem::path& root) {
        return create(root, Options{});
    }

    [[nodiscard]] std::string_view kind() const noexcept override { return "LocalDir"; }
    [[nodiscard]] Result<FileStat> stat(std::string_view rel) const override;
    [[nodiscard]] Result<std::size_t> readRange(std::string_view rel, std::uint64_t offset,
                                                MutableByteSpan dst) const override;
    [[nodiscard]] Status list(std::string_view relDir, std::vector<DirEntry>& out) const override;
    [[nodiscard]] bool isWritable() const noexcept override { return options_.writable; }
    [[nodiscard]] Status write(std::string_view rel, ByteSpan data) override;
    [[nodiscard]] Status remove(std::string_view rel) override;
    [[nodiscard]] std::optional<std::filesystem::path> nativePath(std::string_view rel) const override;
    [[nodiscard]] std::optional<std::filesystem::path> nativeRoot() const override { return root_; }
    [[nodiscard]] std::optional<std::string> relativeFromNative(const std::filesystem::path& native) const override;

    [[nodiscard]] const std::filesystem::path& root() const noexcept { return root_; }

    /// Resolves `rel` to a native path, enforcing all traversal / symlink-escape rules.
    [[nodiscard]] Result<std::filesystem::path> resolveNative(std::string_view rel) const;

private:
    LocalDirMount(std::filesystem::path root, Options options) : root_(std::move(root)), options_(options) {}

    std::filesystem::path root_; // canonical
    Options options_;
};

/// In-memory files (tests, procedurally generated content, network downloads). Thread-safe.
class MemoryMount final : public IMount {
public:
    explicit MemoryMount(bool writable = true) : writable_(writable) {}

    /// Adds or replaces a file. `rel` is normalized ("a\\b" -> "a/b"); traversal is rejected.
    Status addFile(std::string_view rel, ByteBuffer data);
    Status addFile(std::string_view rel, std::string_view text);
    bool removeFile(std::string_view rel);
    void clear();
    [[nodiscard]] std::size_t fileCount() const;

    [[nodiscard]] std::string_view kind() const noexcept override { return "Memory"; }
    [[nodiscard]] Result<FileStat> stat(std::string_view rel) const override;
    [[nodiscard]] Result<std::size_t> readRange(std::string_view rel, std::uint64_t offset,
                                                MutableByteSpan dst) const override;
    [[nodiscard]] Result<ByteBuffer> readAll(std::string_view rel, std::uint64_t maxSize) const override;
    [[nodiscard]] Status list(std::string_view relDir, std::vector<DirEntry>& out) const override;
    [[nodiscard]] bool isWritable() const noexcept override { return writable_; }
    [[nodiscard]] Status write(std::string_view rel, ByteSpan data) override;
    [[nodiscard]] Status remove(std::string_view rel) override;

private:
    struct FileData {
        std::shared_ptr<const ByteBuffer> bytes;
        std::uint64_t revision = 0;
    };

    [[nodiscard]] std::shared_ptr<const ByteBuffer> find(std::string_view rel) const;

    mutable std::shared_mutex mutex_;
    std::map<std::string, FileData, std::less<>> files_;
    std::uint64_t revisionCounter_ = 0;
    bool writable_;
};

} // namespace cypakyr
