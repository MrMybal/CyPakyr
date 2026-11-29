// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#if defined(__ANDROID__)

#include "cypakyr/vfs/AndroidApkMount.h"

#include "cypakyr/vfs/VirtualPath.h"

#include <android/asset_manager.h>

#include <algorithm>
#include <cerrno>
#include <mutex>
#include <unistd.h>

namespace cypakyr {
namespace {

struct AssetCloser {
    void operator()(AAsset* a) const noexcept {
        if (a != nullptr) {
            AAsset_close(a);
        }
    }
};
using AssetPtr = std::unique_ptr<AAsset, AssetCloser>;

/// Uncompressed asset: positional reads on the APK file descriptor (thread-safe, no shared cursor).
class ApkFdSource final : public IByteSource {
public:
    ApkFdSource(int fd, std::uint64_t start, std::uint64_t length) : fd_(fd), start_(start), length_(length) {}
    ~ApkFdSource() override { ::close(fd_); }

    std::uint64_t size() const noexcept override { return length_; }

    Result<std::size_t> readAt(std::uint64_t offset, MutableByteSpan dst) const override {
        if (offset > length_) {
            return Status(ErrorCode::InvalidArgument, "read offset beyond end of asset");
        }
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(dst.size(), length_ - offset));
        std::size_t done = 0;
        while (done < count) {
            const ssize_t got = ::pread64(fd_, dst.data() + done, count - done,
                                          static_cast<off64_t>(start_ + offset + done));
            if (got < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return Status(ErrorCode::IoError, "pread64 failed on APK");
            }
            if (got == 0) {
                break;
            }
            done += static_cast<std::size_t>(got);
        }
        return done;
    }

private:
    int fd_;
    std::uint64_t start_;
    std::uint64_t length_;
};

/// Compressed asset: AAsset stream, serialized by a mutex (seek + read).
class ApkStreamSource final : public IByteSource {
public:
    explicit ApkStreamSource(AssetPtr asset)
        : asset_(std::move(asset)), length_(static_cast<std::uint64_t>(AAsset_getLength64(asset_.get()))) {}

    std::uint64_t size() const noexcept override { return length_; }

    Result<std::size_t> readAt(std::uint64_t offset, MutableByteSpan dst) const override {
        if (offset > length_) {
            return Status(ErrorCode::InvalidArgument, "read offset beyond end of asset");
        }
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(dst.size(), length_ - offset));
        std::lock_guard lock(mutex_);
        if (AAsset_seek64(asset_.get(), static_cast<off64_t>(offset), SEEK_SET) < 0) {
            return Status(ErrorCode::IoError, "AAsset_seek64 failed");
        }
        std::size_t done = 0;
        while (done < count) {
            const int got = AAsset_read(asset_.get(), dst.data() + done, count - done);
            if (got < 0) {
                return Status(ErrorCode::IoError, "AAsset_read failed");
            }
            if (got == 0) {
                break;
            }
            done += static_cast<std::size_t>(got);
        }
        return done;
    }

private:
    mutable std::mutex mutex_;
    AssetPtr asset_;
    std::uint64_t length_;
};

} // namespace

AndroidApkMount::AndroidApkMount(AAssetManager* manager, std::string assetRoot)
    : manager_(manager), root_(std::move(assetRoot)) {
    while (!root_.empty() && root_.back() == '/') {
        root_.pop_back();
    }
}

Result<std::string> AndroidApkMount::assetPath(std::string_view rel) const {
    CYPAKYR_RETURN_IF_ERROR(VirtualPath::validateRelative(rel));
    if (manager_ == nullptr) {
        return Status(ErrorCode::InvalidArgument, "null AAssetManager");
    }
    if (root_.empty()) {
        return std::string(rel);
    }
    return rel.empty() ? root_ : root_ + "/" + std::string(rel);
}

Result<FileStat> AndroidApkMount::stat(std::string_view rel) const {
    auto path = assetPath(rel);
    if (!path) {
        return path.status();
    }
    if (!rel.empty()) {
        AssetPtr asset(AAssetManager_open(manager_, path->c_str(), AASSET_MODE_UNKNOWN));
        if (asset) {
            FileStat st;
            st.size = static_cast<std::uint64_t>(AAsset_getLength64(asset.get()));
            return st;
        }
    }
    AAssetDir* dir = AAssetManager_openDir(manager_, path->c_str());
    if (dir != nullptr) {
        const bool hasFiles = AAssetDir_getNextFileName(dir) != nullptr;
        AAssetDir_close(dir);
        if (hasFiles || rel.empty()) {
            FileStat st;
            st.isDirectory = true;
            return st;
        }
    }
    return Status(ErrorCode::NotFound, std::string(rel));
}

Result<std::size_t> AndroidApkMount::readRange(std::string_view rel, std::uint64_t offset, MutableByteSpan dst) const {
    auto path = assetPath(rel);
    if (!path) {
        return path.status();
    }
    AssetPtr asset(AAssetManager_open(manager_, path->c_str(), AASSET_MODE_RANDOM));
    if (!asset) {
        return Status(ErrorCode::NotFound, std::string(rel));
    }
    ApkStreamSource source(std::move(asset));
    return source.readAt(offset, dst);
}

Status AndroidApkMount::list(std::string_view relDir, std::vector<DirEntry>& out) const {
    auto path = assetPath(relDir);
    if (!path) {
        return path.status();
    }
    AAssetDir* dir = AAssetManager_openDir(manager_, path->c_str());
    if (dir == nullptr) {
        return Status(ErrorCode::NotFound, "not a directory");
    }
    std::vector<DirEntry> entries;
    while (const char* name = AAssetDir_getNextFileName(dir)) {
        if (!VirtualPath::validateRelative(name).ok()) {
            continue;
        }
        DirEntry e;
        e.name = name;
        const std::string child = path->empty() ? e.name : *path + "/" + e.name;
        AssetPtr asset(AAssetManager_open(manager_, child.c_str(), AASSET_MODE_UNKNOWN));
        if (asset) {
            e.size = static_cast<std::uint64_t>(AAsset_getLength64(asset.get()));
        }
        entries.push_back(std::move(e));
    }
    AAssetDir_close(dir);
    std::sort(entries.begin(), entries.end(), [](const DirEntry& a, const DirEntry& b) { return a.name < b.name; });
    out.insert(out.end(), entries.begin(), entries.end());
    return Status::success();
}

Result<std::shared_ptr<IByteSource>> openApkAssetByteSource(AAssetManager* manager, const std::string& assetPath) {
    if (manager == nullptr) {
        return Status(ErrorCode::InvalidArgument, "null AAssetManager");
    }
    AssetPtr asset(AAssetManager_open(manager, assetPath.c_str(), AASSET_MODE_RANDOM));
    if (!asset) {
        return Status(ErrorCode::NotFound, assetPath);
    }
    off64_t start = 0;
    off64_t length = 0;
    const int fd = AAsset_openFileDescriptor64(asset.get(), &start, &length);
    if (fd >= 0) {
        return std::shared_ptr<IByteSource>(std::make_shared<ApkFdSource>(
            fd, static_cast<std::uint64_t>(start), static_cast<std::uint64_t>(length)));
    }
    return std::shared_ptr<IByteSource>(std::make_shared<ApkStreamSource>(std::move(asset)));
}

} // namespace cypakyr

#endif // __ANDROID__
