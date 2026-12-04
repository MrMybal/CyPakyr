// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Status.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>

namespace cypakyr {

enum class FileChangeKind : std::uint8_t {
    Added,
    Modified,
    Removed,
    /// The OS dropped notifications (buffer overflow). `path` is the watched root: consumers must rescan it
    /// (the AssetManager compares every resident asset with its source size / modification stamp).
    Overflow,
};

[[nodiscard]] const char* toString(FileChangeKind kind) noexcept;

struct FileChangeEvent {
    std::filesystem::path path; ///< absolute native path
    FileChangeKind kind = FileChangeKind::Modified;
};

struct FileWatcherConfig {
    /// A path is reported once it stayed quiet for this long (editors write files in several bursts).
    std::chrono::milliseconds debounce{100};
    /// Scan period of the portable polling backend (the scan happens inside poll()).
    std::chrono::milliseconds pollInterval{200};
};

/// Coalesces raw OS notifications per path and releases them after a quiet period. Thread-safe.
/// Merge rules within a burst: Added+Modified = Added, Added+Removed = (dropped), Removed+Added = Modified,
/// anything+Removed = Removed. An Overflow is reported once per watched root and burst.
class FileChangeDebouncer {
public:
    using Clock = std::chrono::steady_clock;

    explicit FileChangeDebouncer(std::chrono::milliseconds debounce) : debounce_(debounce) {}

    void push(const std::filesystem::path& path, FileChangeKind kind, Clock::time_point now);
    /// Appends ready events (sorted by path for determinism) and returns how many were appended.
    std::size_t collect(std::vector<FileChangeEvent>& out, Clock::time_point now);
    [[nodiscard]] std::size_t pendingCount() const;

private:
    struct Pending {
        bool existsNow;
        bool existedBefore;
        bool overflow;
        Clock::time_point last;
    };
    std::chrono::milliseconds debounce_;
    mutable std::mutex mutex_;
    std::map<std::filesystem::path, Pending> pending_;
};

/// Watches native directories for hot-reload. Events are pulled with `poll()` (non-blocking), typically once per
/// frame from the main thread. No backend has a thread of its own: the system queues the notifications and
/// poll() collects them (the polling backend scans its roots inside poll()). Nothing is reported outside
/// poll(), and the latency is one poll() call.
class IFileWatcher {
public:
    virtual ~IFileWatcher() = default;

    [[nodiscard]] virtual std::string_view backendName() const noexcept = 0;
    virtual Status watch(const std::filesystem::path& directory, bool recursive = true) = 0;
    virtual void unwatchAll() = 0;
    /// Appends debounced events that are ready now; returns the number appended.
    virtual std::size_t poll(std::vector<FileChangeEvent>& out) = 0;
};

/// Best native backend for this OS: "win32" (ReadDirectoryChangesW), "inotify" (Linux/Android), "fsevents" (macOS),
/// otherwise "polling".
[[nodiscard]] std::unique_ptr<IFileWatcher> createFileWatcher(FileWatcherConfig config = {});
/// Portable backend scanning directory snapshots (works everywhere, higher latency).
[[nodiscard]] std::unique_ptr<IFileWatcher> createPollingFileWatcher(FileWatcherConfig config = {});

/// Deterministic, headless watcher for tests and tools: events are injected and time is advanced manually.
class MockFileWatcher final : public IFileWatcher {
public:
    explicit MockFileWatcher(std::chrono::milliseconds debounce = std::chrono::milliseconds(100));

    [[nodiscard]] std::string_view backendName() const noexcept override { return "mock"; }
    Status watch(const std::filesystem::path& directory, bool recursive = true) override;
    void unwatchAll() override;
    std::size_t poll(std::vector<FileChangeEvent>& out) override;

    /// Simulates an OS notification at the current mock time.
    void inject(const std::filesystem::path& path, FileChangeKind kind);
    void advance(std::chrono::milliseconds delta);
    [[nodiscard]] std::vector<std::filesystem::path> watchedDirectories() const;

private:
    mutable std::mutex mutex_;
    FileChangeDebouncer debouncer_;
    FileChangeDebouncer::Clock::time_point now_;
    std::vector<std::filesystem::path> watched_;
};

} // namespace cypakyr
