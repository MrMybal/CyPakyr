// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"
#include "cypakyr/io/CancelToken.h"
#include "cypakyr/io/IoExecutor.h"
#include "cypakyr/io/IoTelemetry.h"
#include "cypakyr/vfs/Vfs.h"

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace cypakyr {

using IoRequestId = std::uint64_t;

struct IoResult {
    IoRequestId id = 0;
    Status status;
    ByteBuffer data;
    VirtualPath path;
    ByteRange range;          ///< range actually read (whole file for readFile) / bytes written
    IoPriority priority = IoPriority::Normal;
    double latencyMs = 0.0;   ///< submit -> completion
};

/// Completion callback: invoked exactly once per accepted request (success, error or Cancelled), on a thread
/// of the queue's executor, without any queue lock held (it may submit new requests, cancel, or shut the
/// queue down).
using IoCallback = std::function<void(IoResult&)>;

/// Waitable handle for the future-style API.
class IoFuture {
public:
    [[nodiscard]] bool ready() const;
    void wait() const;
    [[nodiscard]] bool waitFor(std::chrono::milliseconds timeout) const;
    /// Blocks until ready, then moves the result out (call once).
    [[nodiscard]] IoResult take();
    [[nodiscard]] IoRequestId id() const noexcept { return id_; }

private:
    friend class AsyncIoQueue;
    void fulfil(IoResult&& result);

    mutable std::mutex mutex_;
    mutable std::condition_variable cv_;
    std::optional<IoResult> result_;
    IoRequestId id_ = 0;
};

struct AsyncIoQueueConfig {
    /// At most this many requests are run at the same time (and the thread count of the default executor).
    std::size_t workerCount = 2;
    /// Backpressure: submissions beyond this many queued requests fail with ErrorCode::Busy.
    std::size_t maxPending = 1u << 16;
    /// Large reads are performed in chunks of this size; cancellation is checked between chunks.
    std::size_t chunkSize = 1u << 20;
    /// Start paused (requests queue up until resume()) — handy for deterministic scheduling and tests.
    bool startPaused = false;
};

/// Prioritized asynchronous reader / writer over a Vfs.
///
///  * 4 priority levels (Critical > High > Normal > Background), FIFO inside a level;
///  * whole-file and byte-range reads (`ReadRange`), up to `workerCount` at a time, on the threads of an
///    `IIoExecutor`: the host's (the queue then starts no thread) or, by default, a `ThreadIoExecutor` of
///    `workerCount` threads owned by the queue;
///  * one request per piece of work handed to the executor: the host's other background work runs between
///    two requests;
///  * cancellation through a caller `CancelToken` or `cancel(id)`, honoured before the read and between chunks;
///    a cancelled request still gets exactly one callback (status Cancelled) — no leak, no lost completion;
///  * writes (`writeFile`) go through the highest-priority writable mount (atomic temp-file + rename for
///    LocalDirMount); they can be cancelled until they start, never half-way;
///  * the destructor cancels everything still queued and waits until every completion is delivered. With a
///    host executor it must not be called from a thread that executor needs to deliver them (with a single
///    background thread, not from a background task). shutdown() called from a completion callback does not
///    wait for that callback.
class AsyncIoQueue {
public:
    /// Standalone use: the queue owns a ThreadIoExecutor of `config.workerCount` threads.
    explicit AsyncIoQueue(std::shared_ptr<Vfs> vfs, AsyncIoQueueConfig config = {});
    /// Host use: the work runs on `executor`, which must outlive the queue; the queue starts no thread.
    AsyncIoQueue(std::shared_ptr<Vfs> vfs, IIoExecutor& executor, AsyncIoQueueConfig config = {});
    ~AsyncIoQueue();
    AsyncIoQueue(const AsyncIoQueue&) = delete;
    AsyncIoQueue& operator=(const AsyncIoQueue&) = delete;

    [[nodiscard]] Result<IoRequestId> readFile(const VirtualPath& path, IoPriority priority, IoCallback callback,
                                               CancelToken cancel = {});
    [[nodiscard]] Result<IoRequestId> readRange(const VirtualPath& path, ByteRange range, IoPriority priority,
                                                IoCallback callback, CancelToken cancel = {});
    /// Asynchronous whole-file write (creates parent directories). `result.data` is empty on completion.
    [[nodiscard]] Result<IoRequestId> writeFile(const VirtualPath& path, ByteBuffer data, IoPriority priority,
                                                IoCallback callback, CancelToken cancel = {});
    [[nodiscard]] std::shared_ptr<IoFuture> writeFileAsync(const VirtualPath& path, ByteBuffer data,
                                                           IoPriority priority = IoPriority::Normal,
                                                           CancelToken cancel = {});
    /// Future-style variants. On submission failure the future is already ready with the error.
    [[nodiscard]] std::shared_ptr<IoFuture> readFileAsync(const VirtualPath& path,
                                                          IoPriority priority = IoPriority::Normal,
                                                          CancelToken cancel = {});
    [[nodiscard]] std::shared_ptr<IoFuture> readRangeAsync(const VirtualPath& path, ByteRange range,
                                                           IoPriority priority = IoPriority::Normal,
                                                           CancelToken cancel = {});

    /// Cancels a queued or in-flight request. Returns false if it already completed (or is unknown).
    bool cancel(IoRequestId id);

    void pause();
    void resume();
    [[nodiscard]] bool isPaused() const;
    /// Waits until nothing is queued or executing (never returns while paused with queued work).
    void waitIdle();
    [[nodiscard]] bool waitIdleFor(std::chrono::milliseconds timeout);
    /// Cancels all queued work and waits until it is all completed. Further submissions fail. Idempotent.
    /// From a completion callback of this queue: the requests still queued are delivered (Cancelled) on the
    /// calling thread, then only the requests other threads are serving are waited for.
    void shutdown();

    [[nodiscard]] std::size_t pendingCount() const;
    [[nodiscard]] std::size_t workerCount() const noexcept;
    [[nodiscard]] IoTelemetrySnapshot telemetry() const;
    void resetTelemetry();
    [[nodiscard]] const std::shared_ptr<Vfs>& vfs() const noexcept;

private:
    struct Core;

    [[nodiscard]] Result<IoRequestId> submit(const VirtualPath& path, std::optional<ByteRange> range,
                                             std::shared_ptr<const ByteBuffer> writeData, IoPriority priority,
                                             IoCallback callback, CancelToken cancel);

    void init(std::shared_ptr<Vfs> vfs, IIoExecutor& executor, AsyncIoQueueConfig config);

    std::unique_ptr<ThreadIoExecutor> ownedExecutor_; ///< standalone constructor only; destroyed after shutdown()
    std::shared_ptr<Core> core_;                      ///< shared with the work handed to the executor
};

} // namespace cypakyr
