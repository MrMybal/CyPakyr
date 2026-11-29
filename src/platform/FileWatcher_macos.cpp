// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// macOS backend: FSEvents (file-level events) delivered on a private serial dispatch queue.
#if defined(__APPLE__)

#include "FileWatcherBackends.h"

#include <CoreServices/CoreServices.h>

#include <memory>
#include <mutex>
#include <vector>

namespace cypakyr::detail {
namespace {

class FsEventsFileWatcher final : public IFileWatcher {
public:
    explicit FsEventsFileWatcher(const FileWatcherConfig& config)
        : debouncer_(config.debounce), queue_(dispatch_queue_create("cypakyr.fsevents", DISPATCH_QUEUE_SERIAL)) {}

    ~FsEventsFileWatcher() override {
        unwatchAll();
        dispatch_release(queue_);
    }

    std::string_view backendName() const noexcept override { return "fsevents"; }

    Status watch(const std::filesystem::path& directory, bool recursive) override {
        std::error_code ec;
        if (!std::filesystem::is_directory(directory, ec)) {
            return Status(ErrorCode::NotFound, "not a directory");
        }
        auto stream = std::make_unique<Stream>();
        stream->owner = this;
        stream->dir = std::filesystem::weakly_canonical(std::filesystem::absolute(directory, ec), ec);
        stream->recursive = recursive;

        CFStringRef path = CFStringCreateWithCString(nullptr, stream->dir.c_str(), kCFStringEncodingUTF8);
        const void* values[1] = {path};
        CFArrayRef paths = CFArrayCreate(nullptr, values, 1, &kCFTypeArrayCallBacks);
        FSEventStreamContext context{};
        context.info = stream.get();
        stream->ref = FSEventStreamCreate(nullptr, &FsEventsFileWatcher::callback, &context, paths,
                                          kFSEventStreamEventIdSinceNow, 0.02,
                                          kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagNoDefer);
        CFRelease(paths);
        CFRelease(path);
        if (stream->ref == nullptr) {
            return Status(ErrorCode::IoError, "FSEventStreamCreate failed");
        }
        FSEventStreamSetDispatchQueue(stream->ref, queue_);
        if (!FSEventStreamStart(stream->ref)) {
            FSEventStreamInvalidate(stream->ref);
            FSEventStreamRelease(stream->ref);
            return Status(ErrorCode::IoError, "FSEventStreamStart failed");
        }
        std::lock_guard lock(mutex_);
        streams_.push_back(std::move(stream));
        return Status::success();
    }

    void unwatchAll() override {
        std::vector<std::unique_ptr<Stream>> streams;
        {
            std::lock_guard lock(mutex_);
            streams.swap(streams_);
        }
        for (auto& s : streams) {
            FSEventStreamStop(s->ref);
            FSEventStreamInvalidate(s->ref);
            FSEventStreamRelease(s->ref);
        }
        // Drain callbacks that may still be running on the queue before the streams are freed.
        dispatch_sync_f(queue_, nullptr, [](void*) {});
    }

    std::size_t poll(std::vector<FileChangeEvent>& out) override {
        return debouncer_.collect(out, FileChangeDebouncer::Clock::now());
    }

private:
    struct Stream {
        FsEventsFileWatcher* owner = nullptr;
        std::filesystem::path dir;
        bool recursive = true;
        FSEventStreamRef ref = nullptr;
    };

    static void callback(ConstFSEventStreamRef, void* info, size_t count, void* eventPaths,
                         const FSEventStreamEventFlags flags[], const FSEventStreamEventId[]) {
        auto* stream = static_cast<Stream*>(info);
        auto** paths = static_cast<char**>(eventPaths);
        const auto now = FileChangeDebouncer::Clock::now();
        for (size_t i = 0; i < count; ++i) {
            const FSEventStreamEventFlags f = flags[i];
            if ((f & (kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagUserDropped |
                      kFSEventStreamEventFlagKernelDropped)) != 0) {
                stream->owner->debouncer_.push(stream->dir, FileChangeKind::Overflow, now);
                continue;
            }
            if ((f & kFSEventStreamEventFlagItemIsDir) != 0) {
                continue;
            }
            const std::filesystem::path full(paths[i]);
            if (!stream->recursive && full.parent_path() != stream->dir) {
                continue;
            }
            std::error_code ec;
            const bool exists = std::filesystem::exists(full, ec);
            FileChangeKind kind = FileChangeKind::Modified;
            if (!exists) {
                kind = FileChangeKind::Removed;
            } else if ((f & (kFSEventStreamEventFlagItemCreated | kFSEventStreamEventFlagItemRenamed)) != 0 &&
                       (f & kFSEventStreamEventFlagItemModified) == 0) {
                kind = FileChangeKind::Added;
            }
            stream->owner->debouncer_.push(full, kind, now);
        }
    }

    FileChangeDebouncer debouncer_;
    dispatch_queue_t queue_;
    std::mutex mutex_;
    std::vector<std::unique_ptr<Stream>> streams_;
};

} // namespace

std::unique_ptr<IFileWatcher> createNativeFileWatcher(const FileWatcherConfig& config) {
    return std::make_unique<FsEventsFileWatcher>(config);
}

} // namespace cypakyr::detail

#endif // __APPLE__
