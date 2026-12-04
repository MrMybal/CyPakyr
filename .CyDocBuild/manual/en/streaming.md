---
id: streaming
title: Asynchronous I/O and file changes
description: Schedule reads and writes, cancel work and react to native file changes.
section: Manual
parent: overview
order: 60
revision: 2
previous: cli
next: assets
---

## Schedule a range read {#reads}

`AsyncIoQueue` runs VFS operations in the background. Priorities are `Critical`, `High`, `Normal` and `Background`, with FIFO order within each level. The defaults are two concurrent requests (`workerCount`), 65536 pending requests and 1 MiB read chunks.

```cpp
auto io = std::make_shared<cypakyr::AsyncIoQueue>(vfs);
auto parsed = cypakyr::VirtualPath::parse("/game/tiles.bin");
if (parsed) {
    auto future = io->readRangeAsync(parsed.value(), {0, 4096},
                                    cypakyr::IoPriority::High);
    auto result = future->take();
    if (result.status) { /* consume result.data */ }
}
```

Here `vfs` is an existing `shared_ptr<Vfs>` containing the file. `take()` blocks; use `ready()` or callback-based `readRange()` when the caller must keep running. Call `take()` only once. An out-of-bounds range fails rather than silently truncating.

Callbacks execute exactly once for accepted requests, on a thread of the queue's executor and without a queue lock. They may submit more work, but must not call main-thread graphics APIs. Submission can fail with `Busy` when `maxPending` is exceeded. Future-style submission returns an already-ready error future on failure.

## Executors: who runs the work {#executor}

The queue owns no thread itself. It hands its work to an `IIoExecutor` (`<cypakyr/io/IoExecutor.h>`), whose single operation, `post(work, priority)`, must run each piece of work once on a thread of its own. Each piece serves one request and then hands itself over again while requests remain, so other background work of the host runs between two reads. At most `workerCount` requests run at the same time.

| Constructor | Threads |
| --- | --- |
| `AsyncIoQueue(vfs, config)` | The queue owns a `ThreadIoExecutor` with `workerCount` threads |
| `AsyncIoQueue(vfs, executor, config)` | The host's executor runs everything; CyPakyr starts no thread |

```cpp
class PoolExecutor final : public cypakyr::IIoExecutor {
public:
    explicit PoolExecutor(MyTaskPool& pool) : pool_(pool) {}
    void post(std::function<void()> work, cypakyr::IoPriority) override {
        pool_.runInBackground(std::move(work));
    }
private:
    MyTaskPool& pool_;
};
```

The executor must outlive every queue that uses it and must eventually run everything posted to it. `post()` may run the work before returning; the queue never holds a lock when it calls it.

## Cancellation and shutdown {#cancel}

Pass a `CancelToken::create()` token and call `cancel()` on it, or use `io->cancel(requestId)`. Reads check cancellation before execution and between chunks. Accepted cancelled work still receives a `Cancelled` completion. `pause()` stops dequeueing; `resume()` continues it. `waitIdle()` blocks until no queued or executing work remains, including while paused. `shutdown()` cancels queued work and waits until every completion is delivered; the destructor calls it. Called from one of the queue's own callbacks, it delivers the remaining cancellations on that thread and waits only for requests running elsewhere. With a host executor, do not destroy the queue from a thread that executor needs to deliver completions (for example, its only background thread).

## Whole-file writes {#writes}

`writeFile()` and `writeFileAsync()` transfer an owned `ByteBuffer` through the highest-priority writable mount. `LocalDirMount` can atomically replace a whole file using unique temporary names. Writes can be cancelled before they start; once started they finish as a whole operation. With multiple workers, explicitly await a write before submitting a read that depends on it. Telemetry reports submitted/completed/failed/cancelled counts, bytes read/written, throughput and latency percentiles.

## File watchers {#watchers}

`createFileWatcher()` chooses win32, inotify, FSEvents or polling as available. Configure roots before enabling asset hot-reload. Events are debounced and merged; `poll()` is nonblocking.

The win32, inotify and polling watchers have no thread of their own: the system queues notifications (an armed `ReadDirectoryChangesW` read, a nonblocking inotify descriptor) and `poll()` collects them, while the polling watcher scans its roots inside `poll()` once `pollInterval` has elapsed. Nothing is reported outside `poll()`; call it about once per frame. On Linux, a root whose file system is changed from elsewhere (a Windows drive seen from WSL, NFS, SMB or FUSE) is scanned automatically instead of watched by inotify, which would not see those changes. `MockFileWatcher` supports deterministic application tests.

Native notification loss produces `FileChangeKind::Overflow`. The asset manager rescans resident source stamps after overflow; metadata files need an explicit `scanMeta` to recover missed metadata events. See [hot-reload](doc:assets#reload).
