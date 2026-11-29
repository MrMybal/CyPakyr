// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Linux / Android backend: inotify, one service thread, recursive watches added as directories appear.
#if defined(__linux__) || defined(__ANDROID__)

#include "FileWatcherBackends.h"

#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/inotify.h>
#include <unistd.h>

#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace cypakyr::detail {
namespace {

constexpr std::uint32_t kMask = IN_CREATE | IN_MODIFY | IN_CLOSE_WRITE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO |
                                IN_DELETE_SELF | IN_ONLYDIR;

class InotifyFileWatcher final : public IFileWatcher {
public:
    explicit InotifyFileWatcher(const FileWatcherConfig& config) : debouncer_(config.debounce) {}

    Status start() {
        fd_ = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        if (fd_ < 0) {
            return Status(ErrorCode::IoError, "inotify_init1 failed");
        }
        if (::pipe(stopPipe_) != 0) {
            return Status(ErrorCode::IoError, "pipe failed");
        }
        thread_ = std::thread([this] { run(); });
        return Status::success();
    }

    ~InotifyFileWatcher() override {
        if (thread_.joinable()) {
            const char byte = 1;
            [[maybe_unused]] const auto written = ::write(stopPipe_[1], &byte, 1);
            thread_.join();
        }
        for (int fd : {fd_, stopPipe_[0], stopPipe_[1]}) {
            if (fd >= 0) {
                ::close(fd);
            }
        }
    }

    std::string_view backendName() const noexcept override { return "inotify"; }

    Status watch(const std::filesystem::path& directory, bool recursive) override {
        std::error_code ec;
        if (!std::filesystem::is_directory(directory, ec)) {
            return Status(ErrorCode::NotFound, "not a directory");
        }
        std::lock_guard lock(mutex_);
        const auto root = std::filesystem::absolute(directory, ec);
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
    }

    std::size_t poll(std::vector<FileChangeEvent>& out) override {
        return debouncer_.collect(out, FileChangeDebouncer::Clock::now());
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

    void run() {
        alignas(struct inotify_event) char buffer[64 * 1024];
        for (;;) {
            struct pollfd fds[2] = {{fd_, POLLIN, 0}, {stopPipe_[0], POLLIN, 0}};
            const int ready = ::poll(fds, 2, -1);
            if (ready < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return;
            }
            if ((fds[1].revents & POLLIN) != 0) {
                return;
            }
            const ssize_t len = ::read(fd_, buffer, sizeof(buffer));
            if (len <= 0) {
                continue;
            }
            const auto now = FileChangeDebouncer::Clock::now();
            std::lock_guard lock(mutex_);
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

    FileChangeDebouncer debouncer_;
    std::mutex mutex_;
    std::map<int, WatchInfo> watches_;
    std::vector<std::filesystem::path> roots_;
    int fd_ = -1;
    int stopPipe_[2] = {-1, -1};
    std::thread thread_;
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
