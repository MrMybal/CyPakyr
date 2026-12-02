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

AsyncIoQueue::AsyncIoQueue(std::shared_ptr<Vfs> vfs, AsyncIoQueueConfig config)
    : vfs_(std::move(vfs)), config_(config), paused_(config.startPaused) {
    config_.workerCount = std::max<std::size_t>(1, config_.workerCount);
    config_.chunkSize = std::max<std::size_t>(4096, config_.chunkSize);
    workers_.reserve(config_.workerCount);
    for (std::size_t i = 0; i < config_.workerCount; ++i) {
        workers_.emplace_back([this] { workerLoop(); });
    }
}

AsyncIoQueue::~AsyncIoQueue() { shutdown(); }

bool AsyncIoQueue::hasWorkLocked() const noexcept {
    for (const auto& q : queues_) {
        if (!q.empty()) {
            return true;
        }
    }
    return false;
}

Result<IoRequestId> AsyncIoQueue::submit(const VirtualPath& path, std::optional<ByteRange> range,
                                         std::shared_ptr<const ByteBuffer> writeData, IoPriority priority,
                                         IoCallback callback, CancelToken cancel) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AsyncIoQueue.submit");
    if (static_cast<std::size_t>(priority) >= kIoPriorityCount) {
        return Status(ErrorCode::InvalidArgument, "invalid priority");
    }
    if (!vfs_) {
        return Status(ErrorCode::InvalidArgument, "queue has no VFS");
    }
    auto request = std::make_shared<Request>();
    request->path = path;
    request->range = range;
    request->writeData = std::move(writeData);
    request->priority = priority;
    request->callback = std::move(callback);
    request->external = std::move(cancel);
    request->submitted = std::chrono::steady_clock::now();
    IoRequestId id = 0;
    {
        std::lock_guard lock(mutex_);
        if (stopping_) {
            return Status(ErrorCode::Cancelled, "I/O queue is shut down");
        }
        if (pending_ >= config_.maxPending) {
            return Status(ErrorCode::Busy, "I/O queue is full");
        }
        id = nextId_++;
        request->id = id;
        live_.emplace(id, request);
        queues_[static_cast<std::size_t>(priority)].push_back(std::move(request));
        ++pending_;
    }
    telemetry_.onSubmitted();
    workCv_.notify_one();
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
    std::lock_guard lock(mutex_);
    const auto it = live_.find(id);
    if (it == live_.end()) {
        return false;
    }
    auto request = it->second.lock();
    if (!request) {
        return false;
    }
    request->cancelled.store(true, std::memory_order_release);
    // A queued request jumps to the front of the Critical queue so that its (cancelled) completion is delivered
    // promptly instead of waiting behind real work.
    for (auto& q : queues_) {
        const auto pos = std::find(q.begin(), q.end(), request);
        if (pos != q.end()) {
            q.erase(pos);
            queues_[0].push_front(request);
            break;
        }
    }
    workCv_.notify_one();
    return true;
}

void AsyncIoQueue::pause() {
    std::lock_guard lock(mutex_);
    paused_ = true;
}

void AsyncIoQueue::resume() {
    {
        std::lock_guard lock(mutex_);
        paused_ = false;
    }
    workCv_.notify_all();
}

bool AsyncIoQueue::isPaused() const {
    std::lock_guard lock(mutex_);
    return paused_;
}

void AsyncIoQueue::waitIdle() {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AsyncIoQueue.waitIdle");
    std::unique_lock lock(mutex_);
    idleCv_.wait(lock, [&] { return pending_ == 0 && inFlight_ == 0; });
}

bool AsyncIoQueue::waitIdleFor(std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    return idleCv_.wait_for(lock, timeout, [&] { return pending_ == 0 && inFlight_ == 0; });
}

void AsyncIoQueue::shutdown() {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AsyncIoQueue.shutdown");
    {
        std::lock_guard lock(mutex_);
        if (!stopping_) {
            stopping_ = true;
            for (auto& [id, weak] : live_) {
                (void)id;
                if (auto request = weak.lock()) {
                    request->cancelled.store(true, std::memory_order_release);
                }
            }
        }
    }
    workCv_.notify_all();
    for (auto& worker : workers_) {
        if (worker.joinable() && worker.get_id() != std::this_thread::get_id()) {
            worker.join();
        }
    }
}

std::size_t AsyncIoQueue::pendingCount() const {
    std::lock_guard lock(mutex_);
    return pending_;
}

IoTelemetrySnapshot AsyncIoQueue::telemetry() const {
    std::size_t pending = 0;
    std::size_t inFlight = 0;
    {
        std::lock_guard lock(mutex_);
        pending = pending_;
        inFlight = inFlight_;
    }
    return telemetry_.snapshot(pending, inFlight);
}

void AsyncIoQueue::workerLoop() {
    CYPAKYR_TRACE_THREAD("CyPakyr.IO");
    for (;;) {
        std::shared_ptr<Request> request;
        {
            std::unique_lock lock(mutex_);
            workCv_.wait(lock, [&] {
                if (!hasWorkLocked()) {
                    return stopping_;
                }
                // Paused: only cancelled requests (moved to the front of Critical) are delivered.
                return stopping_ || !paused_ ||
                       (!queues_[0].empty() && queues_[0].front()->cancelled.load(std::memory_order_acquire));
            });
            if (!hasWorkLocked()) {
                return; // stopping and drained
            }
            for (auto& q : queues_) {
                if (!q.empty()) {
                    request = std::move(q.front());
                    q.pop_front();
                    break;
                }
            }
            --pending_;
            ++inFlight_;
        }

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
        telemetry_.onFinished(request->priority, result.status.ok(), cancelled,
                              (result.status.ok() && !isWrite) ? result.data.size() : 0,
                              (result.status.ok() && isWrite) ? request->writeData->size() : 0, result.latencyMs, std::chrono::duration<double>(end - begin).count());
        if (request->callback) {
            try {
                CYPAKYR_TRACE_SCOPE("CyPakyr.IO.Callback");
                request->callback(result);
            } catch (...) {
                // A throwing callback must not kill the worker; the request is still considered completed.
            }
        }
        {
            std::lock_guard lock(mutex_);
            --inFlight_;
            live_.erase(request->id);
            if (pending_ == 0 && inFlight_ == 0) {
                idleCv_.notify_all();
            }
        }
    }
}

void AsyncIoQueue::execute(Request& request, IoResult& result) const {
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
        result.status = vfs_->write(request.path, *request.writeData);
        result.range = ByteRange{0, result.status.ok() ? request.writeData->size() : 0};
        return;
    }
    auto resolved = vfs_->resolve(request.path);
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
    if (range.size > vfs_->config().maxReadAllSize) {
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
        const std::size_t chunk = std::min(config_.chunkSize, result.data.size() - done);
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
