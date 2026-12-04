// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Linux / Android backend: inotify, recursive watches added as directories appear.
//
// No thread of its own: the descriptor is non-blocking, the kernel queues the events on it, and poll() reads
// whatever is there. A queue overflow between two poll() calls is reported as an Overflow, which makes consumers rescan.
//
// inotify only sees changes made through this kernel. A root on a file system changed from elsewhere (a
// Windows drive seen from WSL, a network or FUSE mount) is detected with statfs() and scanned by the polling
// backend instead, inside the same poll().
#if defined(__linux__) || defined(__ANDROID__)

#include "FileWatcherBackends.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/inotify.h>
#include <sys/vfs.h>
#include <unistd.h>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <type_traits>
#include <vector>

namespace cypakyr::detail {
namespace {

constexpr std::uint32_t kMask = IN_CREATE | IN_MODIFY | IN_CLOSE_WRITE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO |
                                IN_DELETE_SELF | IN_ONLYDIR;

/// True when inotify cannot see the changes made to `dir`: file systems that another machine or kernel writes
/// to. WSL 2 mounts Windows drives over 9p (WSL 1's drvfs has its own magic); virtiofs and sshfs are FUSE.
bool inotifyIsBlind(const std::filesystem::path& dir) {
    struct statfs info {};
    if (::statfs(dir.c_str(), &info) != 0) {
        return false;
    }
    switch (static_cast<std::uint64_t>(static_cast<std::make_unsigned_t<decltype(info.f_type)>>(info.f_type))) {
    case 0x01021997u: // V9FS_MAGIC: WSL 2 Windows drives, 9p shares
    case 0x53464846u: // WSLFS_MAGIC: WSL 1 drvfs
    case 0x65735546u: // FUSE_SUPER_MAGIC: virtiofs, sshfs, ...
    case 0x6969u:     // NFS_SUPER_MAGIC
    case 0xFF534D42u: // CIFS_MAGIC_NUMBER
    case 0xFE534D42u: // SMB2_MAGIC_NUMBER
    case 0x517Bu:     // SMB_SUPER_MAGIC
        return true;
    default:
        return false;
    }
}

class InotifyFileWatcher final : public IFileWatcher {
public:
    explicit InotifyFileWatcher(const FileWatcherConfig& config) : config_(config), debouncer_(config.debounce) {}

    Status start() {
        fd_ = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        if (fd_ < 0) {
            return Status(ErrorCode::IoError, "inotify_init1 failed");
        }
        return Status::success();
    }

    ~InotifyFileWatcher() override {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }

    std::string_view backendName() const noexcept override { return "inotify"; }

    Status watch(const std::filesystem::path& directory, bool recursive) override {
        std::error_code ec;
        if (!std::filesystem::is_directory(directory, ec)) {
            return Status(ErrorCode::NotFound, "not a directory");
        }
        const auto root = std::filesystem::absolute(directory, ec);
        if (inotifyIsBlind(root)) {
            std::lock_guard lock(mutex_);
            if (!polling_) {
                polling_ = createPollingFileWatcher(config_);
            }
            return polling_->watch(root, recursive);
        }
        std::lock_guard lock(mutex_);
        Status st = addWatchLocked(root, recursive, false);
        if (st.ok()) {
            roots_.push_back(root);
        }
        return st;
    }

    void unwatchAll() override {
        std::lock_guard lock(mutex_);
        for (const auto& [wd, info] : watches_) {
            (void)info;
#if defined(__ANDROID__)
            ::inotify_rm_watch(fd_, static_cast<std::uint32_t>(wd)); // bionic takes uint32_t
#else
            ::inotify_rm_watch(fd_, wd);
#endif
        }
        watches_.clear();
        roots_.clear();
        polling_.reset();
    }

    std::size_t poll(std::vector<FileChangeEvent>& out) override {
        readQueued();
        std::size_t added = debouncer_.collect(out, FileChangeDebouncer::Clock::now());
        std::lock_guard lock(mutex_);
        if (polling_) {
            added += polling_->poll(out);
        }
        return added;
    }

private:
    struct WatchInfo {
        std::filesystem::path dir;
        bool recursive = true;
    };

    Status addWatchLocked(const std::filesystem::path& dir, bool recursive, bool reportFiles) {
        const int wd = ::inotify_add_watch(fd_, dir.c_str(), kMask);
        if (wd < 0) {
            return Status(ErrorCode::IoError, "inotify_add_watch failed");
        }
        watches_[wd] = WatchInfo{dir, recursive};
        std::error_code ec;
        const auto now = FileChangeDebouncer::Clock::now();
        for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code fe;
            if (it->is_directory(fe)) {
                if (recursive) {
                    (void)addWatchLocked(it->path(), true, reportFiles);
                }
            } else if (reportFiles) {
                debouncer_.push(it->path(), FileChangeKind::Added, now); // directory moved in with content
            }
        }
        return Status::success();
    }

    /// Reads every event the kernel has queued, without waiting.
    void readQueued() {
        alignas(struct inotify_event) char buffer[16 * 1024];
        std::lock_guard lock(mutex_);
        for (;;) {
            const ssize_t len = ::read(fd_, buffer, sizeof(buffer));
            if (len < 0 && errno == EINTR) {
                continue;
            }
            if (len <= 0) {
                return; // EAGAIN: nothing more is queued
            }
            const auto now = FileChangeDebouncer::Clock::now();
            for (ssize_t at = 0; at < len;) {
                const auto* ev = reinterpret_cast<const struct inotify_event*>(buffer + at);
                at += static_cast<ssize_t>(sizeof(struct inotify_event) + ev->len);
                if ((ev->mask & IN_Q_OVERFLOW) != 0) {
                    for (const auto& root : roots_) {
                        debouncer_.push(root, FileChangeKind::Overflow, now);
                    }
                    continue;
                }
                const auto it = watches_.find(ev->wd);
                if (it == watches_.end()) {
                    continue;
                }
                if ((ev->mask & IN_IGNORED) != 0) {
                    watches_.erase(it);
                    continue;
                }
                if (ev->len == 0) {
                    continue;
                }
                const std::filesystem::path full = it->second.dir / ev->name;
                if ((ev->mask & IN_ISDIR) != 0) {
                    if ((ev->mask & (IN_CREATE | IN_MOVED_TO)) != 0 && it->second.recursive) {
                        (void)addWatchLocked(full, true, true);
                    }
                    continue;
                }
                if ((ev->mask & (IN_CREATE | IN_MOVED_TO)) != 0) {
                    debouncer_.push(full, FileChangeKind::Added, now);
                } else if ((ev->mask & (IN_MODIFY | IN_CLOSE_WRITE)) != 0) {
                    debouncer_.push(full, FileChangeKind::Modified, now);
                } else if ((ev->mask & (IN_DELETE | IN_MOVED_FROM)) != 0) {
                    debouncer_.push(full, FileChangeKind::Removed, now);
                }
            }
        }
    }

    FileWatcherConfig config_;
    FileChangeDebouncer debouncer_;
    std::mutex mutex_;
    std::unique_ptr<IFileWatcher> polling_; ///< roots inotify cannot see, created on first need
    std::map<int, WatchInfo> watches_;
    std::vector<std::filesystem::path> roots_;
    int fd_ = -1;
};

} // namespace

std::unique_ptr<IFileWatcher> createNativeFileWatcher(const FileWatcherConfig& config) {
    auto watcher = std::make_unique<InotifyFileWatcher>(config);
    if (!watcher->start().ok()) {
        return nullptr;
    }
    return watcher;
}

} // namespace cypakyr::detail

#endif // __linux__ || __ANDROID__
