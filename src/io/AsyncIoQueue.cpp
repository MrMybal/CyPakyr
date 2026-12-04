// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "Trace.h"
#include "cypakyr/io/AsyncIoQueue.h"

#include "cypakyr/core/Hash.h"

#include <algorithm>

namespace cypakyr {
namespace {
CYPAKYR_TRACE_COUNTER_DEFINE(traceSubmitted, "CyPakyr.IO.Submitted", "requests");
CYPAKYR_TRACE_COUNTER_DEFINE(traceCompleted, "CyPakyr.IO.Completed", "requests");
CYPAKYR_TRACE_COUNTER_DEFINE(traceFailed, "CyPakyr.IO.Failed", "requests");
CYPAKYR_TRACE_COUNTER_DEFINE(traceCancelled, "CyPakyr.IO.Cancelled", "requests");
CYPAKYR_TRACE_COUNTER_DEFINE(traceReadBytes, "CyPakyr.IO.ReadBytes", "bytes");
CYPAKYR_TRACE_COUNTER_DEFINE(traceWrittenBytes, "CyPakyr.IO.WrittenBytes", "bytes");
CYPAKYR_TRACE_VALUE_DEFINE(traceLatency, "CyPakyr.IO.Latency", "ms", Double);
} // namespace

// ---------------------------------------------------------------------------------------------------------
// IoTelemetry
// ---------------------------------------------------------------------------------------------------------

IoTelemetry::IoTelemetry() : start_(std::chrono::steady_clock::now()) { latencies_.reserve(kLatencyWindow); }

void IoTelemetry::onSubmitted() noexcept {
    CYPAKYR_TRACE_COUNTER_ADD(traceSubmitted, 1);
    std::lock_guard lock(mutex_);
    ++counters_.submitted;
}

void IoTelemetry::onFinished(IoPriority priority, bool ok, bool cancelled, std::uint64_t bytesRead,
                             std::uint64_t bytesWritten, double latencyMs, double busySeconds) noexcept {
    std::lock_guard lock(mutex_);
    if (cancelled) {
        ++counters_.cancelled;
    } else if (ok) {
        ++counters_.completed;
        ++counters_.completedByPriority[static_cast<std::size_t>(priority)];
    } else {
        ++counters_.failed;
    }
    CYPAKYR_TRACE_COUNTER_ADD(traceCompleted, ok && !cancelled ? 1 : 0);
    CYPAKYR_TRACE_COUNTER_ADD(traceFailed, !ok && !cancelled ? 1 : 0);
    CYPAKYR_TRACE_COUNTER_ADD(traceCancelled, cancelled ? 1 : 0);
    CYPAKYR_TRACE_COUNTER_ADD(traceReadBytes, bytesRead);
    CYPAKYR_TRACE_COUNTER_ADD(traceWrittenBytes, bytesWritten);
    CYPAKYR_TRACE_VALUE_SET(traceLatency, latencyMs);
    counters_.bytesRead += bytesRead;
    counters_.bytesWritten += bytesWritten;
    counters_.busySeconds += busySeconds;
    counters_.latencyMaxMs = std::max(counters_.latencyMaxMs, latencyMs);
    if (latencies_.size() < kLatencyWindow) {
        latencies_.push_back(latencyMs);
    } else {
        latencies_[latencyCursor_] = latencyMs;
        latencyCursor_ = (latencyCursor_ + 1) % kLatencyWindow;
    }
}

IoTelemetrySnapshot IoTelemetry::snapshot(std::size_t pending, std::size_t inFlight) const {
    std::lock_guard lock(mutex_);
    IoTelemetrySnapshot s = counters_;
    s.pending = pending;
    s.inFlight = inFlight;
    s.uptimeSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
    if (s.busySeconds > 0.0) {
        s.throughputMBps = static_cast<double>(s.bytesRead) / (1024.0 * 1024.0) / s.busySeconds;
    }
    if (!latencies_.empty()) {
        std::vector<double> sorted = latencies_;
        std::sort(sorted.begin(), sorted.end());
        auto pick = [&](double q) {
            const auto idx = static_cast<std::size_t>(q * static_cast<double>(sorted.size() - 1) + 0.5);
            return sorted[std::min(idx, sorted.size() - 1)];
        };
        s.latencyP50Ms = pick(0.50);
        s.latencyP99Ms = pick(0.99);
    }
    return s;
}

void IoTelemetry::reset() {
    std::lock_guard lock(mutex_);
    counters_ = IoTelemetrySnapshot{};
    latencies_.clear();
    latencyCursor_ = 0;
    start_ = std::chrono::steady_clock::now();
}

// ---------------------------------------------------------------------------------------------------------
// IoFuture
// ---------------------------------------------------------------------------------------------------------

bool IoFuture::ready() const {
    std::lock_guard lock(mutex_);
    return result_.has_value();
}

void IoFuture::wait() const {
    std::unique_lock lock(mutex_);
    cv_.wait(lock, [&] { return result_.has_value(); });
}

bool IoFuture::waitFor(std::chrono::milliseconds timeout) const {
    std::unique_lock lock(mutex_);
    return cv_.wait_for(lock, timeout, [&] { return result_.has_value(); });
}

IoResult IoFuture::take() {
    std::unique_lock lock(mutex_);
    cv_.wait(lock, [&] { return result_.has_value(); });
    IoResult out = std::move(*result_);
    return out;
}

void IoFuture::fulfil(IoResult&& result) {
    {
        std::lock_guard lock(mutex_);
        result_ = std::move(result);
    }
    cv_.notify_all();
}

// ---------------------------------------------------------------------------------------------------------
// AsyncIoQueue
// ---------------------------------------------------------------------------------------------------------
//
// The queue itself owns no thread. A request is run by a "runner": one piece of work handed to the
// executor, which takes one request, runs it, and hands itself over again while requests remain. At most
// `workerCount` runners exist at a time. Everything a runner touches lives in Core, which the runners share
// with the queue object, so a runner that ends after the queue is destroyed touches nothing freed.

struct AsyncIoQueue::Core : std::enable_shared_from_this<AsyncIoQueue::Core> {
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

    Core(std::shared_ptr<Vfs> vfsIn, IIoExecutor& executorIn, AsyncIoQueueConfig configIn)
        : vfs(std::move(vfsIn)), executor(&executorIn), config(configIn), paused(configIn.startPaused) {}

    [[nodiscard]] bool frontIsCancelledLocked() const noexcept {
        return !queues[0].empty() && queues[0].front()->cancelled.load(std::memory_order_acquire);
    }

    /// Requests a runner may take now. Paused: only a cancelled request (moved to the front of Critical)
    /// is delivered.
    [[nodiscard]] std::size_t eligibleLocked() const noexcept {
        if (stopping || !paused) {
            return pending;
        }
        return frontIsCancelledLocked() ? 1u : 0u;
    }

    [[nodiscard]] IoPriority topPriorityLocked() const noexcept {
        for (std::size_t i = 0; i < queues.size(); ++i) {
            if (!queues[i].empty()) {
                return static_cast<IoPriority>(i);
            }
        }
        return IoPriority::Normal;
    }

    /// Starts the runners that are missing. Unlocks `lock`: the executor is never called with the mutex held.
    void startRunners(std::unique_lock<std::mutex>& lock) {
        const std::size_t wanted = std::min(config.workerCount, inFlight + eligibleLocked());
        const std::size_t missing = wanted > runners ? wanted - runners : 0;
        runners += missing;
        const IoPriority priority = topPriorityLocked();
        lock.unlock();
        for (std::size_t i = 0; i < missing; ++i) {
            executor->post([self = shared_from_this()] { self->runOne(); }, priority);
        }
    }

    /// Takes the most urgent request a runner may serve now (counted in flight), or nullptr.
    [[nodiscard]] std::shared_ptr<Request> takeLocked() {
        if (eligibleLocked() == 0) {
            return nullptr;
        }
        for (auto& q : queues) {
            if (!q.empty()) {
                auto request = std::move(q.front());
                q.pop_front();
                --pending;
                ++inFlight;
                return request;
            }
        }
        return nullptr;
    }

    void runOne();
    /// Runs a request taken by takeLocked() and delivers its completion. Call without the lock.
    void serve(std::shared_ptr<Request> request);
    void execute(Request& request, IoResult& result) const;

    std::shared_ptr<Vfs> vfs;
    IIoExecutor* executor;
    AsyncIoQueueConfig config;
    mutable std::mutex mutex;
    std::condition_variable idleCv;
    std::array<std::deque<std::shared_ptr<Request>>, kIoPriorityCount> queues;
    std::unordered_map<IoRequestId, std::weak_ptr<Request>> live;
    std::size_t pending = 0;  ///< queued
    std::size_t inFlight = 0; ///< being run
    std::size_t runners = 0;  ///< handed to the executor and not ended
    std::size_t shutdownsInCallbacks = 0; ///< runners waiting inside shutdown() called from their callback
    IoRequestId nextId = 1;
    bool paused = false;
    bool stopping = false;
    IoTelemetry telemetry;
};

namespace {
/// The queue whose runner is on this thread, so that shutdown() called from a completion callback does not
/// wait for itself.
thread_local const void* tlsRunningCore = nullptr;
} // namespace

AsyncIoQueue::AsyncIoQueue(std::shared_ptr<Vfs> vfs, AsyncIoQueueConfig config)
    : ownedExecutor_(std::make_unique<ThreadIoExecutor>(std::max<std::size_t>(1, config.workerCount))) {
    init(std::move(vfs), *ownedExecutor_, config);
}

AsyncIoQueue::AsyncIoQueue(std::shared_ptr<Vfs> vfs, IIoExecutor& executor, AsyncIoQueueConfig config) {
    init(std::move(vfs), executor, config);
}

void AsyncIoQueue::init(std::shared_ptr<Vfs> vfs, IIoExecutor& executor, AsyncIoQueueConfig config) {
    config.workerCount = std::max<std::size_t>(1, config.workerCount);
    config.chunkSize = std::max<std::size_t>(4096, config.chunkSize);
    core_ = std::make_shared<Core>(std::move(vfs), executor, config);
}

// shutdown() returns once no runner is left (other than the calling one, from a callback), so the owned
// executor, destroyed after this body, has no queue work left to run.
AsyncIoQueue::~AsyncIoQueue() { shutdown(); }

Result<IoRequestId> AsyncIoQueue::submit(const VirtualPath& path, std::optional<ByteRange> range,
                                         std::shared_ptr<const ByteBuffer> writeData, IoPriority priority,
                                         IoCallback callback, CancelToken cancel) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AsyncIoQueue.submit");
    if (static_cast<std::size_t>(priority) >= kIoPriorityCount) {
        return Status(ErrorCode::InvalidArgument, "invalid priority");
    }
    if (!core_->vfs) {
        return Status(ErrorCode::InvalidArgument, "queue has no VFS");
    }
    auto request = std::make_shared<Core::Request>();
    request->path = path;
    request->range = range;
    request->writeData = std::move(writeData);
    request->priority = priority;
    request->callback = std::move(callback);
    request->external = std::move(cancel);
    request->submitted = std::chrono::steady_clock::now();
    IoRequestId id = 0;
    {
        std::unique_lock lock(core_->mutex);
        if (core_->stopping) {
            return Status(ErrorCode::Cancelled, "I/O queue is shut down");
        }
        if (core_->pending >= core_->config.maxPending) {
            return Status(ErrorCode::Busy, "I/O queue is full");
        }
        id = core_->nextId++;
        request->id = id;
        core_->live.emplace(id, request);
        core_->queues[static_cast<std::size_t>(priority)].push_back(std::move(request));
        ++core_->pending;
        core_->telemetry.onSubmitted();
        core_->startRunners(lock);
    }
    return id;
}

Result<IoRequestId> AsyncIoQueue::readFile(const VirtualPath& path, IoPriority priority, IoCallback callback,
                                           CancelToken cancel) {
    return submit(path, std::nullopt, nullptr, priority, std::move(callback), std::move(cancel));
}

Result<IoRequestId> AsyncIoQueue::writeFile(const VirtualPath& path, ByteBuffer data, IoPriority priority,
                                            IoCallback callback, CancelToken cancel) {
    return submit(path, std::nullopt, std::make_shared<const ByteBuffer>(std::move(data)), priority,
                  std::move(callback), std::move(cancel));
}

std::shared_ptr<IoFuture> AsyncIoQueue::writeFileAsync(const VirtualPath& path, ByteBuffer data, IoPriority priority,
                                                       CancelToken cancel) {
    auto future = std::make_shared<IoFuture>();
    auto id = writeFile(path, std::move(data), priority, [future](IoResult& r) { future->fulfil(std::move(r)); },
                        std::move(cancel));
    if (!id) {
        IoResult failed;
        failed.status = id.status();
        failed.path = path;
        failed.priority = priority;
        future->fulfil(std::move(failed));
    } else {
        future->id_ = *id;
    }
    return future;
}

Result<IoRequestId> AsyncIoQueue::readRange(const VirtualPath& path, ByteRange range, IoPriority priority,
                                            IoCallback callback, CancelToken cancel) {
    return submit(path, range, nullptr, priority, std::move(callback), std::move(cancel));
}

std::shared_ptr<IoFuture> AsyncIoQueue::readFileAsync(const VirtualPath& path, IoPriority priority,
                                                      CancelToken cancel) {
    auto future = std::make_shared<IoFuture>();
    auto id = readFile(path, priority, [future](IoResult& r) { future->fulfil(std::move(r)); }, std::move(cancel));
    if (!id) {
        IoResult failed;
        failed.status = id.status();
        failed.path = path;
        failed.priority = priority;
        future->fulfil(std::move(failed));
    } else {
        future->id_ = *id;
    }
    return future;
}

std::shared_ptr<IoFuture> AsyncIoQueue::readRangeAsync(const VirtualPath& path, ByteRange range, IoPriority priority,
                                                       CancelToken cancel) {
    auto future = std::make_shared<IoFuture>();
    auto id = readRange(path, range, priority, [future](IoResult& r) { future->fulfil(std::move(r)); },
                        std::move(cancel));
    if (!id) {
        IoResult failed;
        failed.status = id.status();
        failed.path = path;
        failed.range = range;
        failed.priority = priority;
        future->fulfil(std::move(failed));
    } else {
        future->id_ = *id;
    }
    return future;
}

bool AsyncIoQueue::cancel(IoRequestId id) {
    std::unique_lock lock(core_->mutex);
    const auto it = core_->live.find(id);
    if (it == core_->live.end()) {
        return false;
    }
    auto request = it->second.lock();
    if (!request) {
        return false;
    }
    request->cancelled.store(true, std::memory_order_release);
    // A queued request jumps to the front of the Critical queue so that its (cancelled) completion is delivered
    // promptly instead of waiting behind real work.
    for (auto& q : core_->queues) {
        const auto pos = std::find(q.begin(), q.end(), request);
        if (pos != q.end()) {
            q.erase(pos);
            core_->queues[0].push_front(request);
            break;
        }
    }
    core_->startRunners(lock);
    return true;
}

void AsyncIoQueue::pause() {
    std::lock_guard lock(core_->mutex);
    core_->paused = true;
}

void AsyncIoQueue::resume() {
    std::unique_lock lock(core_->mutex);
    core_->paused = false;
    core_->startRunners(lock);
}

bool AsyncIoQueue::isPaused() const {
    std::lock_guard lock(core_->mutex);
    return core_->paused;
}

void AsyncIoQueue::waitIdle() {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AsyncIoQueue.waitIdle");
    std::unique_lock lock(core_->mutex);
    core_->idleCv.wait(lock, [&] { return core_->pending == 0 && core_->inFlight == 0; });
}

bool AsyncIoQueue::waitIdleFor(std::chrono::milliseconds timeout) {
    std::unique_lock lock(core_->mutex);
    return core_->idleCv.wait_for(lock, timeout, [&] { return core_->pending == 0 && core_->inFlight == 0; });
}

void AsyncIoQueue::shutdown() {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AsyncIoQueue.shutdown");
    {
        std::unique_lock lock(core_->mutex);
        if (!core_->stopping) {
            core_->stopping = true;
            for (auto& [id, weak] : core_->live) {
                (void)id;
                if (auto request = weak.lock()) {
                    request->cancelled.store(true, std::memory_order_release);
                }
            }
        }
        if (tlsRunningCore == core_.get()) {
            // Called from a completion callback: this thread is a runner of this queue in the middle of a
            // request. The executor may have no other thread to give (a single background thread), so the
            // requests still queued are delivered here, as Cancelled; then only the requests other threads
            // are serving are waited for. Runners handed over but not started will find nothing to do and
            // never touch the executor again.
            for (auto request = core_->takeLocked(); request; request = core_->takeLocked()) {
                lock.unlock();
                core_->serve(std::move(request));
                lock.lock();
            }
            // Every runner blocked here is in flight: two callbacks shutting down at once never wait for each other.
            ++core_->shutdownsInCallbacks;
            core_->idleCv.notify_all();
            core_->idleCv.wait(lock, [&] {
                return core_->pending == 0 && core_->inFlight <= core_->shutdownsInCallbacks;
            });
            --core_->shutdownsInCallbacks;
            return;
        }
        // Whatever is still queued is delivered as Cancelled, paused or not.
        core_->startRunners(lock);
    }
    std::unique_lock lock(core_->mutex);
    core_->idleCv.wait(lock, [&] { return core_->pending == 0 && core_->inFlight == 0 && core_->runners == 0; });
}

std::size_t AsyncIoQueue::pendingCount() const {
    std::lock_guard lock(core_->mutex);
    return core_->pending;
}

std::size_t AsyncIoQueue::workerCount() const noexcept { return core_->config.workerCount; }

IoTelemetrySnapshot AsyncIoQueue::telemetry() const {
    std::size_t pending = 0;
    std::size_t inFlight = 0;
    {
        std::lock_guard lock(core_->mutex);
        pending = core_->pending;
        inFlight = core_->inFlight;
    }
    return core_->telemetry.snapshot(pending, inFlight);
}

void AsyncIoQueue::resetTelemetry() { core_->telemetry.reset(); }

const std::shared_ptr<Vfs>& AsyncIoQueue::vfs() const noexcept { return core_->vfs; }

void AsyncIoQueue::Core::runOne() {
    std::shared_ptr<Request> request;
    {
        std::lock_guard lock(mutex);
        request = takeLocked();
        if (!request) {
            --runners;
            idleCv.notify_all();
            return;
        }
    }
    serve(std::move(request));

    bool again = false;
    IoPriority priority = IoPriority::Normal;
    {
        std::lock_guard lock(mutex);
        again = eligibleLocked() != 0;
        priority = topPriorityLocked();
        if (!again) {
            --runners;
        }
        idleCv.notify_all();
    }
    if (again) {
        // One request per turn: the host's other background work gets its turn between two requests.
        executor->post([self = shared_from_this()] { self->runOne(); }, priority);
    }
}

void AsyncIoQueue::Core::serve(std::shared_ptr<Request> request) {
    const void* const outer = tlsRunningCore;
    tlsRunningCore = this;

    IoResult result;
    result.id = request->id;
    result.path = request->path;
    result.priority = request->priority;
    const auto begin = std::chrono::steady_clock::now();
    execute(*request, result);
    const auto end = std::chrono::steady_clock::now();
    result.latencyMs = std::chrono::duration<double, std::milli>(end - request->submitted).count();
#if CYPAKYR_TRACE_ENABLED
    if (!result.status.ok() && result.status.code() != ErrorCode::Cancelled) {
        CYPAKYR_TRACE_LOG(Error, "CyPakyr.IO", result.status.toString().c_str());
    }
#endif
    const bool cancelled = result.status.code() == ErrorCode::Cancelled;
    const bool isWrite = request->writeData != nullptr;
    telemetry.onFinished(request->priority, result.status.ok(), cancelled,
                         (result.status.ok() && !isWrite) ? result.data.size() : 0,
                         (result.status.ok() && isWrite) ? request->writeData->size() : 0, result.latencyMs,
                         std::chrono::duration<double>(end - begin).count());
    if (request->callback) {
        try {
            CYPAKYR_TRACE_SCOPE("CyPakyr.IO.Callback");
            request->callback(result);
        } catch (...) {
            // A throwing callback must not kill the runner; the request is still considered completed.
        }
    }
    const IoRequestId finished = request->id;
    request.reset(); // the callback and what it captured die here, not under the lock
    tlsRunningCore = outer;

    std::lock_guard lock(mutex);
    --inFlight;
    live.erase(finished);
    idleCv.notify_all();
}

void AsyncIoQueue::Core::execute(Request& request, IoResult& result) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AsyncIoQueue.execute");
    auto isCancelled = [&] {
        return request.cancelled.load(std::memory_order_acquire) || request.external.isCancelled();
    };
    if (isCancelled()) {
        result.status = Status(ErrorCode::Cancelled, "request cancelled");
        return;
    }
    if (request.writeData) {
        // Not interruptible once started: the mount writes atomically (temp file + rename) or not at all.
        result.status = vfs->write(request.path, *request.writeData);
        result.range = ByteRange{0, result.status.ok() ? request.writeData->size() : 0};
        return;
    }
    auto resolved = vfs->resolve(request.path);
    if (!resolved) {
        result.status = resolved.status();
        return;
    }
    auto st = resolved->mount->stat(resolved->relative);
    if (!st) {
        result.status = st.status();
        return;
    }
    ByteRange range = request.range.value_or(ByteRange{0, st->size});
    if (range.offset > st->size || range.size > st->size - range.offset) {
        result.status = Status(ErrorCode::InvalidArgument, "byte range outside file");
        return;
    }
    if (range.size > vfs->config().maxReadAllSize) {
        result.status = Status(ErrorCode::LimitExceeded, "read exceeds the VFS size limit");
        return;
    }
    result.range = range;
    result.data.resize(static_cast<std::size_t>(range.size));
    std::size_t done = 0;
    while (done < result.data.size()) {
        if (isCancelled()) {
            result.data.clear();
            result.data.shrink_to_fit();
            result.status = Status(ErrorCode::Cancelled, "request cancelled");
            return;
        }
        const std::size_t chunk = std::min(config.chunkSize, result.data.size() - done);
        auto got = resolved->mount->readRange(resolved->relative, range.offset + done,
                                              MutableByteSpan(result.data).subspan(done, chunk));
        if (!got) {
            result.data.clear();
            result.status = got.status();
            return;
        }
        if (*got == 0) {
            result.data.clear();
            result.status = Status(ErrorCode::Truncated, "file shrank while reading");
            return;
        }
        done += *got;
    }
    if (isCancelled()) {
        result.data.clear();
        result.status = Status(ErrorCode::Cancelled, "request cancelled");
        return;
    }
    if (!request.range) {
        if (const auto expected = resolved->mount->contentHash(resolved->relative)) {
            if (xxh64(result.data) != *expected) {
                result.data.clear();
                result.status = Status(ErrorCode::ChecksumMismatch, "content hash mismatch for " + request.path.str());
                return;
            }
        }
    }
    result.status = Status::success();
}

} // namespace cypakyr
