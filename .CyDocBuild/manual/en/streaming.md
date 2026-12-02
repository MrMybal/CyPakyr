---
id: streaming
title: Asynchronous I/O and file changes
description: Schedule reads and writes, cancel work and react to native file changes.
section: Manual
parent: overview
order: 60
revision: 1
previous: cli
next: assets
---

## Schedule a range read {#reads}

`AsyncIoQueue` runs VFS operations on workers. Priorities are `Critical`, `High`, `Normal` and `Background`, with FIFO order within each level. The defaults are two workers, 65536 pending requests and 1 MiB read chunks.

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

Callbacks execute exactly once for accepted requests, on a worker and without a queue lock. They may submit more work, but must not call main-thread graphics APIs. Submission can fail with `Busy` when `maxPending` is exceeded. Future-style submission returns an already-ready error future on failure.

## Cancellation and shutdown {#cancel}

Pass a `CancelToken::create()` token and call `cancel()` on it, or use `io->cancel(requestId)`. Reads check cancellation before execution and between chunks. Accepted cancelled work still receives a `Cancelled` completion. `pause()` stops dequeueing; `resume()` continues it. `waitIdle()` blocks until no queued or executing work remains, including while paused. `shutdown()` cancels queued work, completes it and joins workers.

## Whole-file writes {#writes}

`writeFile()` and `writeFileAsync()` transfer an owned `ByteBuffer` through the highest-priority writable mount. `LocalDirMount` can atomically replace a whole file using unique temporary names. Writes can be cancelled before they start; once started they finish as a whole operation. With multiple workers, explicitly await a write before submitting a read that depends on it. Telemetry reports submitted/completed/failed/cancelled counts, bytes read/written, throughput and latency percentiles.

## File watchers {#watchers}

`createFileWatcher()` chooses win32, inotify, FSEvents or polling as available. Configure roots before enabling asset hot-reload. Events are debounced and merged; `poll()` is nonblocking. `MockFileWatcher` supports deterministic application tests.

Native notification loss produces `FileChangeKind::Overflow`. The asset manager rescans resident source stamps after overflow; metadata files need an explicit `scanMeta` to recover missed metadata events. See [hot-reload](doc:assets#reload).
