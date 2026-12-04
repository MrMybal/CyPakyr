// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Windows backend: ReadDirectoryChangesW with overlapped I/O.
//
// No thread of its own: the overlapped read is armed on the directory handle, the system records the changes
// in its own buffer for that handle, and poll() collects whatever read has completed, then arms the next one.
// A burst larger than the buffer between two poll() calls is reported as an Overflow, which makes consumers
// rescan the root.
#if defined(_WIN32)

#include "FileWatcherBackends.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <vector>

namespace cypakyr::detail {
namespace {

class Win32FileWatcher final : public IFileWatcher {
public:
    explicit Win32FileWatcher(const FileWatcherConfig& config) : debouncer_(config.debounce) {}
    ~Win32FileWatcher() override { unwatchAll(); }

    std::string_view backendName() const noexcept override { return "win32"; }

    Status watch(const std::filesystem::path& directory, bool recursive) override {
        std::error_code ec;
        if (!std::filesystem::is_directory(directory, ec)) {
            return Status(ErrorCode::NotFound, "not a directory");
        }
        auto w = std::make_unique<Watch>();
        w->dir = std::filesystem::absolute(directory, ec);
        w->recursive = recursive;
        w->handle = ::CreateFileW(w->dir.c_str(), FILE_LIST_DIRECTORY,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (w->handle == INVALID_HANDLE_VALUE) {
            return Status(ErrorCode::IoError, "cannot open directory for watching");
        }
        w->ioEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (w->ioEvent == nullptr) {
            w->closeHandles();
            return Status(ErrorCode::IoError, "CreateEvent failed");
        }
        w->buffer.resize(64 * 1024 / sizeof(DWORD));
        // Arm the first read synchronously: every change made after watch() returns is guaranteed to be seen
        // (the OS buffers notifications for the handle between two ReadDirectoryChangesW calls).
        if (!issue(*w)) {
            w->closeHandles();
            return Status(ErrorCode::IoError, "ReadDirectoryChangesW failed");
        }
        std::lock_guard lock(mutex_);
        watches_.push_back(std::move(w));
        return Status::success();
    }

    void unwatchAll() override {
        std::vector<std::unique_ptr<Watch>> watches;
        {
            std::lock_guard lock(mutex_);
            watches.swap(watches_);
        }
        for (auto& w : watches) {
            if (w->armed) {
                DWORD bytes = 0;
                ::CancelIoEx(w->handle, &w->ov);
                ::GetOverlappedResult(w->handle, &w->ov, &bytes, TRUE); // wait for the cancellation to finish
            }
            w->closeHandles();
        }
    }

    std::size_t poll(std::vector<FileChangeEvent>& out) override {
        {
            std::lock_guard lock(mutex_);
            for (auto& w : watches_) {
                collectCompleted(*w);
            }
        }
        return debouncer_.collect(out, FileChangeDebouncer::Clock::now());
    }

private:
    struct Watch {
        std::filesystem::path dir;
        bool recursive = true;
        bool armed = false; ///< a read is in progress on `handle`
        HANDLE handle = INVALID_HANDLE_VALUE;
        HANDLE ioEvent = nullptr;
        OVERLAPPED ov{};
        std::vector<DWORD> buffer; // DWORD-aligned as required by ReadDirectoryChangesW

        void closeHandles() {
            if (handle != INVALID_HANDLE_VALUE) {
                ::CloseHandle(handle);
                handle = INVALID_HANDLE_VALUE;
            }
            if (ioEvent != nullptr) {
                ::CloseHandle(ioEvent);
                ioEvent = nullptr;
            }
        }
    };

    static bool issue(Watch& w) {
        constexpr DWORD kFilter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                  FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE |
                                  FILE_NOTIFY_CHANGE_CREATION;
        w.ov = OVERLAPPED{};
        w.ov.hEvent = w.ioEvent;
        ::ResetEvent(w.ioEvent);
        w.armed = ::ReadDirectoryChangesW(w.handle, w.buffer.data(),
                                          static_cast<DWORD>(w.buffer.size() * sizeof(DWORD)),
                                          w.recursive ? TRUE : FALSE, kFilter, nullptr, &w.ov, nullptr) != FALSE;
        return w.armed;
    }

    /// Takes every read that has completed on `w`, without waiting.
    void collectCompleted(Watch& w) {
        while (w.armed && ::WaitForSingleObject(w.ioEvent, 0) == WAIT_OBJECT_0) {
            DWORD bytes = 0;
            if (!::GetOverlappedResult(w.handle, &w.ov, &bytes, FALSE)) {
                if (::GetLastError() != ERROR_NOTIFY_ENUM_DIR) {
                    w.armed = false; // the directory is gone: nothing more will come from it
                    return;
                }
                bytes = 0; // the system could not record the changes: same as an overflow
            }
            if (bytes > 0) {
                parse(w, bytes);
            } else {
                // Buffer overflow: individual events were lost, ask consumers to rescan this root.
                debouncer_.push(w.dir, FileChangeKind::Overflow, FileChangeDebouncer::Clock::now());
            }
            if (!issue(w)) {
                return;
            }
        }
    }

    void parse(const Watch& w, DWORD bytes) {
        const auto now = FileChangeDebouncer::Clock::now();
        const auto* base = reinterpret_cast<const BYTE*>(w.buffer.data());
        DWORD offset = 0;
        while (offset < bytes) {
            const auto* info = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(base + offset);
            const std::wstring name(info->FileName, info->FileNameLength / sizeof(WCHAR));
            const std::filesystem::path full = w.dir / name;
            std::error_code ec;
            const bool isDir = std::filesystem::is_directory(full, ec);
            switch (info->Action) {
            case FILE_ACTION_ADDED:
            case FILE_ACTION_RENAMED_NEW_NAME:
                if (!isDir) {
                    debouncer_.push(full, FileChangeKind::Added, now);
                }
                break;
            case FILE_ACTION_MODIFIED:
                if (!isDir) {
                    debouncer_.push(full, FileChangeKind::Modified, now);
                }
                break;
            case FILE_ACTION_REMOVED:
            case FILE_ACTION_RENAMED_OLD_NAME: debouncer_.push(full, FileChangeKind::Removed, now); break;
            default: break;
            }
            if (info->NextEntryOffset == 0) {
                break;
            }
            offset += info->NextEntryOffset;
        }
    }

    FileChangeDebouncer debouncer_;
    std::mutex mutex_;
    std::vector<std::unique_ptr<Watch>> watches_;
};

} // namespace

std::unique_ptr<IFileWatcher> createNativeFileWatcher(const FileWatcherConfig& config) {
    return std::make_unique<Win32FileWatcher>(config);
}

} // namespace cypakyr::detail

#endif // _WIN32
