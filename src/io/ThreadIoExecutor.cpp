// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Default executor of a standalone CyPakyr. A host that gives AsyncIoQueue its own IIoExecutor never
// constructs this class, and CyPakyr then starts no thread.
#include "Trace.h"
#include "cypakyr/io/IoExecutor.h"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace cypakyr {

struct ThreadIoExecutor::State {
    std::mutex mutex;
    std::condition_variable cv;
    std::array<std::deque<std::function<void()>>, kIoPriorityCount> queues;
    std::vector<std::thread> threads;
    bool stopping = false;

    [[nodiscard]] bool emptyLocked() const noexcept {
        return std::all_of(queues.begin(), queues.end(), [](const auto& q) { return q.empty(); });
    }

    /// Runs posted work until the executor stops and nothing is left. `self` keeps the state alive for a
    /// thread detached by a destructor that ran on it.
    static void loop(const std::shared_ptr<State>& self) {
        CYPAKYR_TRACE_THREAD("CyPakyr.IO");
        for (;;) {
            std::function<void()> work;
            {
                std::unique_lock lock(self->mutex);
                self->cv.wait(lock, [&] { return self->stopping || !self->emptyLocked(); });
                for (auto& q : self->queues) {
                    if (!q.empty()) {
                        work = std::move(q.front());
                        q.pop_front();
                        break;
                    }
                }
                if (!work) {
                    return; // stopping and drained
                }
            }
            work();
        }
    }
};

ThreadIoExecutor::ThreadIoExecutor(std::size_t threadCount) : state_(std::make_shared<State>()) {
    threadCount = std::max<std::size_t>(1, threadCount);
    state_->threads.reserve(threadCount);
    for (std::size_t i = 0; i < threadCount; ++i) {
        state_->threads.emplace_back([state = state_] { State::loop(state); });
    }
}

ThreadIoExecutor::~ThreadIoExecutor() {
    {
        std::lock_guard lock(state_->mutex);
        state_->stopping = true;
    }
    state_->cv.notify_all();
    for (auto& thread : state_->threads) {
        if (thread.get_id() == std::this_thread::get_id()) {
            thread.detach(); // destroyed from its own work: this thread ends once that work returns
        } else if (thread.joinable()) {
            thread.join();
        }
    }
}

void ThreadIoExecutor::post(std::function<void()> work, IoPriority priority) {
    const auto level = std::min(static_cast<std::size_t>(priority), kIoPriorityCount - 1);
    {
        std::lock_guard lock(state_->mutex);
        state_->queues[level].push_back(std::move(work));
    }
    state_->cv.notify_one();
}

std::size_t ThreadIoExecutor::threadCount() const noexcept { return state_->threads.size(); }

} // namespace cypakyr
