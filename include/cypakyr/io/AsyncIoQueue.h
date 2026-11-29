// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"
#include "cypakyr/io/CancelToken.h"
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
#include <thread>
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

/// Completion callback: invoked exactly once per accepted request (success, error or Cancelled), on a worker
/// thread, without any queue lock held (it may submit new requests).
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
///  * whole-file and byte-range reads (`ReadRange`), executed concurrently by `workerCount` threads;
///  * cancellation through a caller `CancelToken` or `cancel(id)`, honoured before the read and between chunks;
///    a cancelled request still gets exactly one callback (status Cancelled) — no leak, no lost completion;
///  * writes (`writeFile`) go through the highest-priority writable mount (atomic temp-file + rename for
///    LocalDirMount); they can be cancelled until they start, never half-way;
///  * the destructor cancels everything still queued and joins the workers.
class AsyncIoQueue {
public:
    explicit AsyncIoQueue(std::shared_ptr<Vfs> vfs, AsyncIoQueueConfig config = {});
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
    /// Cancels all queued work, completes it, joins the workers. Further submissions fail. Idempotent.
    void shutdown();

    [[nodiscard]] std::size_t pendingCount() const;
    [[nodiscard]] std::size_t workerCount() const noexcept { return workers_.size(); }
    [[nodiscard]] IoTelemetrySnapshot telemetry() const;
    void resetTelemetry() { telemetry_.reset(); }
    [[nodiscard]] const std::shared_ptr<Vfs>& vfs() const noexcept { return vfs_; }

private:
    struct Request {
        IoRequestId id = 0;
        VirtualPath path;
        std::optional<ByteRange> range;
        std::shared_ptr<const ByteBuffer> writeData; ///< non-null => write request
        IoPriority priority = IoPriority::Normal;
        IoCallback callback;
        CancelToken external;
        std::atomic<bool> cancelled{false};
        std::chrono::steady_clock::time_point submitted;
    };

    [[nodiscard]] Result<IoRequestId> submit(const VirtualPath& path, std::optional<ByteRange> range,
                                             std::shared_ptr<const ByteBuffer> writeData, IoPriority priority,
                                             IoCallback callback, CancelToken cancel);
    void workerLoop();
    void execute(Request& request, IoResult& result) const;
    [[nodiscard]] bool hasWorkLocked() const noexcept;

    std::shared_ptr<Vfs> vfs_;
    AsyncIoQueueConfig config_;
    mutable std::mutex mutex_;
    std::condition_variable workCv_;
    std::condition_variable idleCv_;
    std::array<std::deque<std::shared_ptr<Request>>, kIoPriorityCount> queues_;
    std::unordered_map<IoRequestId, std::weak_ptr<Request>> live_;
    std::size_t pending_ = 0;
    std::size_t inFlight_ = 0;
    IoRequestId nextId_ = 1;
    bool paused_ = false;
    bool stopping_ = false;
    IoTelemetry telemetry_;
    std::vector<std::thread> workers_;
};

} // namespace cypakyr
