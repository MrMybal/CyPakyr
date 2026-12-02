// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Portable parts of the file watcher: debouncer, mock backend, polling backend, factory.
#include "Trace.h"
#include "cypakyr/vfs/FileWatcher.h"

#include "../platform/FileWatcherBackends.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <thread>

namespace cypakyr {

const char* toString(FileChangeKind kind) noexcept {
    switch (kind) {
    case FileChangeKind::Added: return "Added";
    case FileChangeKind::Modified: return "Modified";
    case FileChangeKind::Removed: return "Removed";
    case FileChangeKind::Overflow: return "Overflow";
    }
    return "Unknown";
}

// ---------------------------------------------------------------------------------------------------------
// FileChangeDebouncer
// ---------------------------------------------------------------------------------------------------------

void FileChangeDebouncer::push(const std::filesystem::path& path, FileChangeKind kind, Clock::time_point now) {
#if CYPAKYR_TRACE_ENABLED
    if (kind == FileChangeKind::Overflow) {
        CYPAKYR_TRACE_EVENT("CyPakyr.Watcher.Overflow");
    }
#endif
    std::lock_guard lock(mutex_);
    if (kind == FileChangeKind::Overflow) {
        auto& p = pending_[path];
        p.overflow = true;
        p.last = now;
        return;
    }
    const bool existsNow = kind != FileChangeKind::Removed;
    auto it = pending_.find(path);
    if (it == pending_.end()) {
        pending_.emplace(path, Pending{existsNow, kind != FileChangeKind::Added, false, now});
        return;
    }
    it->second.existsNow = existsNow;
    it->second.last = now;
}

std::size_t FileChangeDebouncer::collect(std::vector<FileChangeEvent>& out, Clock::time_point now) {
    std::lock_guard lock(mutex_);
    std::size_t added = 0;
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (now - it->second.last < debounce_) {
            ++it;
            continue;
        }
        const Pending& p = it->second;
        if (p.overflow) {
            out.push_back(FileChangeEvent{it->first, FileChangeKind::Overflow});
            ++added;
        } else if (p.existedBefore || p.existsNow) { // created and deleted within one burst: nothing to report
            const FileChangeKind kind = !p.existsNow     ? FileChangeKind::Removed
                                        : p.existedBefore ? FileChangeKind::Modified
                                                          : FileChangeKind::Added;
            out.push_back(FileChangeEvent{it->first, kind});
            ++added;
        }
        it = pending_.erase(it);
    }
    return added;
}

std::size_t FileChangeDebouncer::pendingCount() const {
    std::lock_guard lock(mutex_);
    return pending_.size();
}

// ---------------------------------------------------------------------------------------------------------
// MockFileWatcher
// ---------------------------------------------------------------------------------------------------------

MockFileWatcher::MockFileWatcher(std::chrono::milliseconds debounce)
    : debouncer_(debounce), now_(FileChangeDebouncer::Clock::time_point{}) {}

Status MockFileWatcher::watch(const std::filesystem::path& directory, bool recursive) {
    (void)recursive;
    std::lock_guard lock(mutex_);
    watched_.push_back(directory);
    return Status::success();
}

void MockFileWatcher::unwatchAll() {
    std::lock_guard lock(mutex_);
    watched_.clear();
}

std::size_t MockFileWatcher::poll(std::vector<FileChangeEvent>& out) {
    FileChangeDebouncer::Clock::time_point now;
    {
        std::lock_guard lock(mutex_);
        now = now_;
    }
    return debouncer_.collect(out, now);
}

void MockFileWatcher::inject(const std::filesystem::path& path, FileChangeKind kind) {
    FileChangeDebouncer::Clock::time_point now;
    {
        std::lock_guard lock(mutex_);
        now = now_;
    }
    debouncer_.push(path, kind, now);
}

void MockFileWatcher::advance(std::chrono::milliseconds delta) {
    std::lock_guard lock(mutex_);
    now_ += delta;
}

std::vector<std::filesystem::path> MockFileWatcher::watchedDirectories() const {
    std::lock_guard lock(mutex_);
    return watched_;
}

// ---------------------------------------------------------------------------------------------------------
// Polling backend
// ---------------------------------------------------------------------------------------------------------

namespace {

class PollingFileWatcher final : public IFileWatcher {
public:
    explicit PollingFileWatcher(FileWatcherConfig config) : config_(config), debouncer_(config.debounce) {
        thread_ = std::thread([this] { run(); });
    }

    ~PollingFileWatcher() override {
        {
            std::lock_guard lock(mutex_);
            stop_ = true;
        }
        cv_.notify_all();
        thread_.join();
    }

    std::string_view backendName() const noexcept override { return "polling"; }

    Status watch(const std::filesystem::path& directory, bool recursive) override {
        std::error_code ec;
        if (!std::filesystem::is_directory(directory, ec)) {
            return Status(ErrorCode::NotFound, "not a directory");
        }
        Root root;
        root.dir = std::filesystem::absolute(directory, ec);
        root.recursive = recursive;
        root.snapshot = scan(root);
        std::lock_guard lock(mutex_);
        roots_.push_back(std::move(root));
        return Status::success();
    }

    void unwatchAll() override {
        std::lock_guard lock(mutex_);
        roots_.clear();
    }

    std::size_t poll(std::vector<FileChangeEvent>& out) override {
        return debouncer_.collect(out, FileChangeDebouncer::Clock::now());
    }

private:
    struct Stamp {
        std::uint64_t size = 0;
        std::filesystem::file_time_type mtime{};
        friend bool operator==(const Stamp&, const Stamp&) = default;
    };
    using Snapshot = std::map<std::filesystem::path, Stamp>;
    struct Root {
        std::filesystem::path dir;
        bool recursive = true;
        Snapshot snapshot;
    };

    static Snapshot scan(const Root& root) {
        Snapshot snap;
        std::error_code ec;
        auto record = [&](const std::filesystem::directory_entry& e) {
            std::error_code fe;
            if (e.is_regular_file(fe)) {
                Stamp s;
                s.size = e.file_size(fe);
                s.mtime = e.last_write_time(fe);
                snap.emplace(e.path(), s);
            }
        };
        if (root.recursive) {
            for (std::filesystem::recursive_directory_iterator it(root.dir, ec), end; !ec && it != end;
                 it.increment(ec)) {
                record(*it);
            }
        } else {
            for (std::filesystem::directory_iterator it(root.dir, ec), end; !ec && it != end; it.increment(ec)) {
                record(*it);
            }
        }
        return snap;
    }

    void run() {
        std::unique_lock lock(mutex_);
        while (!stop_) {
            cv_.wait_for(lock, config_.pollInterval, [&] { return stop_; });
            if (stop_) {
                break;
            }
            auto roots = std::move(roots_);
            roots_.clear();
            lock.unlock();
            const auto now = FileChangeDebouncer::Clock::now();
            for (auto& root : roots) {
                Snapshot fresh = scan(root);
                for (const auto& [path, stamp] : fresh) {
                    auto old = root.snapshot.find(path);
                    if (old == root.snapshot.end()) {
                        debouncer_.push(path, FileChangeKind::Added, now);
                    } else if (!(old->second == stamp)) {
                        debouncer_.push(path, FileChangeKind::Modified, now);
                    }
                }
                for (const auto& [path, stamp] : root.snapshot) {
                    (void)stamp;
                    if (fresh.find(path) == fresh.end()) {
                        debouncer_.push(path, FileChangeKind::Removed, now);
                    }
                }
                root.snapshot = std::move(fresh);
            }
            lock.lock();
            // Keep roots added meanwhile (watch() during a scan).
            for (auto& r : roots_) {
                roots.push_back(std::move(r));
            }
            roots_ = std::move(roots);
        }
    }

    FileWatcherConfig config_;
    FileChangeDebouncer debouncer_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<Root> roots_;
    bool stop_ = false;
    std::thread thread_;
};

} // namespace

std::unique_ptr<IFileWatcher> createPollingFileWatcher(FileWatcherConfig config) {
    return std::make_unique<PollingFileWatcher>(config);
}

std::unique_ptr<IFileWatcher> createFileWatcher(FileWatcherConfig config) {
    if (auto native = detail::createNativeFileWatcher(config)) {
        return native;
    }
    return createPollingFileWatcher(config);
}

} // namespace cypakyr
