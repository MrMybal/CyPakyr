// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Types.h"

#include <cstddef>
#include <functional>
#include <memory>

namespace cypakyr {

/// Who runs the work of an AsyncIoQueue. The queue owns no thread: it hands pieces of work to the executor,
/// which runs each of them exactly once, later, on a thread of its own (a host engine gives the background
/// threads of its task pool). `priority` is the most urgent request waiting when the work is handed over.
///
/// Contract:
///  * every piece of work posted must eventually run (the queue's shutdown waits for it);
///  * the executor must outlive every queue that uses it;
///  * post() may run `work` before returning: the queue never holds a lock when it calls post().
class IIoExecutor {
public:
    virtual ~IIoExecutor() = default;
    virtual void post(std::function<void()> work, IoPriority priority) = 0;
};

/// Executor for a standalone CyPakyr: `threadCount` threads of its own, most urgent priority first, FIFO
/// inside a priority. An AsyncIoQueue built without an executor owns one of these (`workerCount` threads).
/// A host that must not see library threads gives its own executor instead; CyPakyr then starts none.
///
/// The destructor runs whatever is still posted, then joins the threads. Destroying it from one of its own
/// threads is allowed: that thread is detached and ends by itself once its current work returns.
class ThreadIoExecutor final : public IIoExecutor {
public:
    explicit ThreadIoExecutor(std::size_t threadCount);
    ~ThreadIoExecutor() override;
    ThreadIoExecutor(const ThreadIoExecutor&) = delete;
    ThreadIoExecutor& operator=(const ThreadIoExecutor&) = delete;

    void post(std::function<void()> work, IoPriority priority) override;
    [[nodiscard]] std::size_t threadCount() const noexcept;

private:
    struct State;
    std::shared_ptr<State> state_; ///< shared with the threads, so that a detached one never touches freed memory
};

} // namespace cypakyr
