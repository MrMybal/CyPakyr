// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Jalon 2: AsyncIoQueue priorities, cancellation, concurrent ReadRange, stress, executors and lifetimes;
// FileWatcher debounce + backends.
#include "TestHarness.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <thread>

using namespace cypakyr;
using namespace cypakyr::test;
using namespace std::chrono_literals;

namespace {

ByteBuffer pattern(std::size_t size, std::uint32_t seed) {
    ByteBuffer b(size);
    std::uint32_t x = seed * 2654435761u + 7;
    for (auto& v : b) {
        x = x * 1664525u + 1013904223u;
        v = static_cast<Byte>(x >> 24);
    }
    return b;
}

/// Wraps a mount and sleeps on every read: makes in-flight cancellation deterministic.
class SlowMount final : public IMount {
public:
    SlowMount(std::shared_ptr<IMount> inner, std::chrono::microseconds delay) : inner_(std::move(inner)), delay_(delay) {}
    std::string_view kind() const noexcept override { return "Slow"; }
    Result<FileStat> stat(std::string_view rel) const override { return inner_->stat(rel); }
    Result<std::size_t> readRange(std::string_view rel, std::uint64_t offset, MutableByteSpan dst) const override {
        reads.fetch_add(1);
        std::this_thread::sleep_for(delay_);
        return inner_->readRange(rel, offset, dst);
    }
    Status list(std::string_view relDir, std::vector<DirEntry>& out) const override { return inner_->list(relDir, out); }
    mutable std::atomic<int> reads{0};

private:
    std::shared_ptr<IMount> inner_;
    std::chrono::microseconds delay_;
};

VirtualPath vp(std::string_view s) { return VirtualPath::parse(s).value(); }

void testPriorityOrder(TestContext& ctx) {
    auto vfs = std::make_shared<Vfs>();
    auto mem = std::make_shared<MemoryMount>();
    CHECK(mem->addFile("f.bin", "x").ok());
    CHECK(vfs->mount("/", mem, 0).ok());
    AsyncIoQueueConfig cfg;
    cfg.workerCount = 1;
    cfg.startPaused = true;
    AsyncIoQueue queue(vfs, cypakyr::test::executor(), cfg);
    std::mutex m;
    std::vector<std::pair<int, int>> order; // (priority, sequence)
    for (int i = 0; i < 40; ++i) {
        const auto prio = static_cast<IoPriority>(3 - (i % 4));
        auto id = queue.readFile(vp("/f.bin"), prio, [&, i, prio](IoResult& r) {
            std::lock_guard lock(m);
            if (r.status.ok()) {
                order.emplace_back(static_cast<int>(prio), i);
            }
        });
        CHECK(id.ok());
    }
    CHECK_EQ(queue.pendingCount(), 40u);
    CHECK(queue.isPaused());
    queue.resume();
    queue.waitIdle();
    CHECK_EQ(order.size(), 40u);
    bool sorted = true;
    for (std::size_t k = 1; k < order.size(); ++k) {
        const auto& a = order[k - 1];
        const auto& b = order[k];
        sorted = sorted && (a.first < b.first || (a.first == b.first && a.second < b.second));
    }
    CHECK(sorted); // Critical..Background, FIFO within a level
    const auto t = queue.telemetry();
    CHECK_EQ(t.completed, 40u);
    CHECK_EQ(t.completedByPriority[0], 10u);
    CHECK_EQ(t.pending, 0u);
}

void testCancellation(TestContext& ctx) {
    auto vfs = std::make_shared<Vfs>();
    auto mem = std::make_shared<MemoryMount>();
    CHECK(mem->addFile("big.bin", pattern(1u << 20, 1)).ok());
    auto slow = std::make_shared<SlowMount>(mem, 500us);
    CHECK(vfs->mount("/", slow, 0).ok());

    AsyncIoQueueConfig cfg;
    cfg.workerCount = 2;
    cfg.chunkSize = 4096;
    cfg.startPaused = true;
    AsyncIoQueue queue(vfs, cypakyr::test::executor(), cfg);

    // 1. Token cancelled before execution.
    auto token = CancelToken::create();
    std::atomic<int> callbacks{0};
    Status tokenStatus;
    CHECK(queue.readFile(vp("/big.bin"), IoPriority::Normal, [&](IoResult& r) {
        tokenStatus = r.status;
        callbacks.fetch_add(1);
    }, token).ok());
    token.cancel();
    CHECK(token.isCancelled());
    CHECK(!CancelToken().isCancelled() && !CancelToken().canBeCancelled());

    // 2. cancel(id) is delivered even while the queue is paused.
    Status idStatus;
    std::size_t idBytes = 1;
    auto id = queue.readFile(vp("/big.bin"), IoPriority::Background, [&](IoResult& r) {
        idStatus = r.status;
        idBytes = r.data.size();
        callbacks.fetch_add(1);
    }).value();
    CHECK(queue.cancel(id));
    for (int i = 0; i < 200 && callbacks.load() < 1; ++i) {
        std::this_thread::sleep_for(5ms);
    }
    CHECK_EQ(idStatus.code(), ErrorCode::Cancelled);
    CHECK_EQ(idBytes, 0u);
    queue.resume();
    queue.waitIdle();
    CHECK_EQ(tokenStatus.code(), ErrorCode::Cancelled);
    CHECK_EQ(callbacks.load(), 2);
    CHECK(!queue.cancel(id)); // already completed
    CHECK(!queue.cancel(987654));

    // 3. In-flight cancellation between chunks (256 chunks x 0.5 ms).
    auto inflight = queue.readFileAsync(vp("/big.bin"), IoPriority::High);
    for (int i = 0; i < 400 && slow->reads.load() < 3; ++i) {
        std::this_thread::sleep_for(1ms);
    }
    CHECK(queue.cancel(inflight->id()));
    IoResult r = inflight->take();
    CHECK_EQ(r.status.code(), ErrorCode::Cancelled);
    CHECK(r.data.empty());
    CHECK(slow->reads.load() < 256);

    const auto t = queue.telemetry();
    CHECK_EQ(t.cancelled, 3u);
    CHECK_EQ(t.completed, 0u);
}

void testConcurrentRanges(TestContext& ctx) {
    const ByteBuffer data = pattern(4u << 20, 2);
    auto vfs = std::make_shared<Vfs>();
    auto mem = std::make_shared<MemoryMount>();
    CHECK(mem->addFile("stream/terrain.cytex", data).ok());
    CHECK(vfs->mount("/", mem, 0).ok());

    // Same data inside a memory-mapped .cypak (4 KB aligned pages).
    TempDir tmp("async_pak");
    PakWriter writer;
    CHECK(writer.addFile("pak/terrain.cytex", data).ok());
    CHECK(writer.writeToFile(tmp.path() / "t.cypak").ok());
    CHECK(vfs->mount("/", PakArchiveMount::open(tmp.path() / "t.cypak").value(), 0).ok());

    AsyncIoQueueConfig cfg;
    cfg.workerCount = 8;
    AsyncIoQueue queue(vfs, cypakyr::test::executor(), cfg);
    std::atomic<int> mismatches{0};
    std::atomic<int> done{0};
    std::vector<std::thread> producers;
    for (int t = 0; t < 4; ++t) {
        producers.emplace_back([&, t] {
            std::mt19937 rng(static_cast<unsigned>(100 + t));
            for (int i = 0; i < 250; ++i) {
                const std::uint64_t page = rng() % 1024;
                const std::uint64_t size = 1 + rng() % 16384;
                const ByteRange range{page * 4096, std::min<std::uint64_t>(size, data.size() - page * 4096)};
                const char* path = (i % 2 == 0) ? "/stream/terrain.cytex" : "/pak/terrain.cytex";
                const auto prio = static_cast<IoPriority>(rng() % 4);
                auto id = queue.readRange(vp(path), range, prio, [&, range](IoResult& r) {
                    if (!r.status.ok() || r.data.size() != range.size || !(r.range == range) ||
                        std::memcmp(r.data.data(), data.data() + range.offset, range.size) != 0) {
                        mismatches.fetch_add(1);
                    }
                    done.fetch_add(1);
                });
                if (!id) {
                    mismatches.fetch_add(1);
                }
            }
        });
    }
    for (auto& p : producers) {
        p.join();
    }
    queue.waitIdle();
    CHECK_EQ(done.load(), 1000);
    CHECK_EQ(mismatches.load(), 0);
    const auto t = queue.telemetry();
    CHECK_EQ(t.submitted, 1000u);
    CHECK_EQ(t.completed, 1000u);
    CHECK(t.bytesRead > 0);
    CHECK(t.latencyP99Ms >= t.latencyP50Ms);
    CHECK(t.latencyMaxMs >= t.latencyP99Ms);
    CHECK(t.throughputMBps > 0.0);

    // Whole-file reads through the queue are XXH64-verified for archives.
    auto whole = queue.readFileAsync(vp("/pak/terrain.cytex"), IoPriority::Critical)->take();
    CHECK(whole.status.ok() && whole.data == data);
}

void testErrorsBackpressureAndShutdown(TestContext& ctx) {
    auto vfs = std::make_shared<Vfs>();
    auto mem = std::make_shared<MemoryMount>();
    CHECK(mem->addFile("a.bin", "abcdef").ok());
    CHECK(vfs->mount("/", mem, 0).ok());
    {
        AsyncIoQueue queue(vfs, cypakyr::test::executor());
        CHECK_EQ(queue.readFileAsync(vp("/missing.bin"))->take().status.code(), ErrorCode::NotFound);
        CHECK_EQ(queue.readRangeAsync(vp("/a.bin"), ByteRange{4, 3})->take().status.code(), ErrorCode::InvalidArgument);
        auto ok = queue.readRangeAsync(vp("/a.bin"), ByteRange{2, 3})->take();
        CHECK(ok.status.ok() && toString(ok.data) == "cde");
        // A throwing callback does not kill the worker.
        CHECK(queue.readFile(vp("/a.bin"), IoPriority::Normal, [](IoResult&) { throw std::runtime_error("boom"); }).ok());
        queue.waitIdle();
        CHECK(queue.readFileAsync(vp("/a.bin"))->take().status.ok());
        CHECK_EQ(queue.telemetry().failed, 2u);
    }
    {
        AsyncIoQueueConfig cfg;
        cfg.maxPending = 3;
        cfg.startPaused = true;
        AsyncIoQueue queue(vfs, cypakyr::test::executor(), cfg);
        std::atomic<int> cancelled{0};
        auto cb = [&](IoResult& r) {
            if (r.status.code() == ErrorCode::Cancelled) {
                cancelled.fetch_add(1);
            }
        };
        CHECK(queue.readFile(vp("/a.bin"), IoPriority::Normal, cb).ok());
        CHECK(queue.readFile(vp("/a.bin"), IoPriority::Normal, cb).ok());
        CHECK(queue.readFile(vp("/a.bin"), IoPriority::Normal, cb).ok());
        CHECK_EQ(queue.readFile(vp("/a.bin"), IoPriority::Normal, cb).code(), ErrorCode::Busy);
        CHECK(!queue.waitIdleFor(20ms));
        queue.shutdown(); // pending work completes as Cancelled, exactly once
        CHECK_EQ(cancelled.load(), 3);
        CHECK_EQ(queue.readFile(vp("/a.bin"), IoPriority::Normal, cb).code(), ErrorCode::Cancelled);
        CHECK_EQ(queue.readFileAsync(vp("/a.bin"))->take().status.code(), ErrorCode::Cancelled);
        queue.shutdown(); // idempotent
    }
}

void testStressMixed(TestContext& ctx) {
    auto vfs = std::make_shared<Vfs>();
    auto mem = std::make_shared<MemoryMount>();
    for (int i = 0; i < 64; ++i) {
        CHECK(mem->addFile("f" + std::to_string(i), pattern(1000 + static_cast<std::size_t>(i) * 37, static_cast<std::uint32_t>(i))).ok());
    }
    CHECK(vfs->mount("/", mem, 0).ok());
    AsyncIoQueueConfig cfg;
    cfg.workerCount = 6;
    cfg.chunkSize = 4096;
    AsyncIoQueue queue(vfs, cypakyr::test::executor(), cfg);
    std::atomic<int> completions{0};
    std::atomic<int> wrong{0};
    std::vector<CancelToken> tokens;
    for (int i = 0; i < 1000; ++i) {
        auto token = CancelToken::create();
        const int file = i % 64;
        auto id = queue.readFile(vp("/f" + std::to_string(file)), static_cast<IoPriority>(i % 4),
                                 [&, file](IoResult& r) {
                                     completions.fetch_add(1);
                                     if (r.status.ok() && r.data != pattern(1000 + static_cast<std::size_t>(file) * 37,
                                                                            static_cast<std::uint32_t>(file))) {
                                         wrong.fetch_add(1);
                                     }
                                     if (!r.status.ok() && r.status.code() != ErrorCode::Cancelled) {
                                         wrong.fetch_add(1);
                                     }
                                 },
                                 token);
        CHECK(id.ok());
        if (i % 3 == 0) {
            token.cancel();
        }
        tokens.push_back(token);
    }
    queue.waitIdle();
    CHECK_EQ(completions.load(), 1000); // every request completed exactly once, cancelled or not
    CHECK_EQ(wrong.load(), 0);
    const auto t = queue.telemetry();
    CHECK_EQ(t.completed + t.cancelled, 1000u);
    CHECK(t.cancelled >= 1u);
}

void testAsyncWrites(TestContext& ctx) {
    TempDir tmp("async_write");
    auto vfs = std::make_shared<Vfs>();
    auto base = std::make_shared<MemoryMount>(false);
    CHECK(base->addFile("save/slot0.sav", "old").ok());
    CHECK(vfs->mount("/", base, MountPriorities::Base).ok());
    CHECK(vfs->mount("/", LocalDirMount::create(tmp.path(), LocalDirMount::Options{true, false}).value(),
                     MountPriorities::DevLocal).ok());
    AsyncIoQueueConfig cfg;
    cfg.workerCount = 4;
    AsyncIoQueue queue(vfs, cypakyr::test::executor(), cfg);

    auto w = queue.writeFileAsync(vp("/save/slot0.sav"), toBytes("new save"), IoPriority::High)->take();
    CHECK(w.status.ok());
    CHECK_EQ(w.range.size, 8u);
    CHECK(w.data.empty());
    CHECK_EQ(toString(vfs->readAll("/save/slot0.sav").value()), std::string("new save")); // dev mount shadows base
    CHECK(std::filesystem::exists(tmp.path() / "save" / "slot0.sav"));

    // Many concurrent writes, including to the same file (atomic replace: one complete version wins).
    std::atomic<int> ok{0};
    for (int i = 0; i < 200; ++i) {
        const std::string name = "/bulk/f" + std::to_string(i % 50) + ".bin";
        CHECK(queue.writeFile(vp(name), pattern(1000 + static_cast<std::size_t>(i % 50), static_cast<std::uint32_t>(i % 50)),
                              static_cast<IoPriority>(i % 4), [&](IoResult& r) {
                                  if (r.status.ok()) {
                                      ok.fetch_add(1);
                                  }
                              }).ok());
    }
    queue.waitIdle();
    CHECK_EQ(ok.load(), 200);
    bool allIntact = true;
    for (int i = 0; i < 50; ++i) {
        auto data = vfs->readAll("/bulk/f" + std::to_string(i) + ".bin");
        allIntact = allIntact && data && *data == pattern(1000 + static_cast<std::size_t>(i), static_cast<std::uint32_t>(i));
    }
    CHECK(allIntact);
    std::size_t leftovers = 0;
    for (const auto& e : std::filesystem::directory_iterator(tmp.path() / "bulk")) {
        leftovers += e.path().filename().string().find("cypakyr-tmp") != std::string::npos ? 1u : 0u;
    }
    CHECK_EQ(leftovers, 0u);
    CHECK_EQ(vfs->list("/bulk")->size(), 50u);

    // Read-after-write ordering on one worker, cancellation before start, errors.
    {
        AsyncIoQueueConfig one;
        one.workerCount = 1;
        one.startPaused = true;
        AsyncIoQueue serial(vfs, cypakyr::test::executor(), one);
        auto token = CancelToken::create();
        auto cancelled = serial.writeFileAsync(vp("/save/never.sav"), toBytes("x"), IoPriority::Normal, token);
        token.cancel();
        auto write = serial.writeFileAsync(vp("/save/order.sav"), toBytes("written first"), IoPriority::Critical);
        auto read = serial.readFileAsync(vp("/save/order.sav"), IoPriority::Normal);
        serial.resume();
        CHECK(write->take().status.ok());
        auto r = read->take();
        CHECK(r.status.ok() && toString(r.data) == "written first");
        CHECK_EQ(cancelled->take().status.code(), ErrorCode::Cancelled);
        CHECK(!vfs->exists("/save/never.sav"));
    }
    auto ro = std::make_shared<Vfs>();
    CHECK(ro->mount("/", base, 0).ok());
    AsyncIoQueue roQueue(ro, cypakyr::test::executor());
    CHECK_EQ(roQueue.writeFileAsync(vp("/x.bin"), toBytes("x"))->take().status.code(), ErrorCode::Unsupported);
    const auto t = queue.telemetry();
    CHECK(t.bytesWritten >= 8u + 200u * 1000u);
}

void testDebouncerAndMock(TestContext& ctx) {
    MockFileWatcher w(100ms);
    CHECK_EQ(w.backendName(), std::string_view("mock"));
    CHECK(w.watch("/project/assets").ok());
    CHECK_EQ(w.watchedDirectories().size(), 1u);
    std::vector<FileChangeEvent> ev;

    w.inject("/p/a.png", FileChangeKind::Modified);
    w.advance(50ms);
    w.inject("/p/a.png", FileChangeKind::Modified); // burst restarts the quiet period
    w.advance(60ms);
    CHECK_EQ(w.poll(ev), 0u);
    w.advance(50ms);
    CHECK_EQ(w.poll(ev), 1u);
    CHECK(ev.size() == 1u && ev[0].path == std::filesystem::path("/p/a.png") && ev[0].kind == FileChangeKind::Modified);
    ev.clear();
    CHECK_EQ(w.poll(ev), 0u);

    w.inject("/p/new.png", FileChangeKind::Added);
    w.inject("/p/new.png", FileChangeKind::Modified);       // Added + Modified = Added
    w.inject("/p/tmp.swp", FileChangeKind::Added);
    w.inject("/p/tmp.swp", FileChangeKind::Removed);        // transient file: dropped
    w.inject("/p/saved.txt", FileChangeKind::Removed);
    w.inject("/p/saved.txt", FileChangeKind::Added);        // delete + recreate (atomic save) = Modified
    w.inject("/p/gone.txt", FileChangeKind::Modified);
    w.inject("/p/gone.txt", FileChangeKind::Removed);       // = Removed
    w.advance(100ms);
    CHECK_EQ(w.poll(ev), 3u);
    CHECK(ev.size() == 3u && ev[0].path == std::filesystem::path("/p/gone.txt") && ev[0].kind == FileChangeKind::Removed &&
          ev[1].path == std::filesystem::path("/p/new.png") && ev[1].kind == FileChangeKind::Added &&
          ev[2].path == std::filesystem::path("/p/saved.txt") && ev[2].kind == FileChangeKind::Modified);
    CHECK_EQ(std::string(toString(FileChangeKind::Added)), std::string("Added"));

    // Overflow: one event per root and burst, independent from per-file events.
    ev.clear();
    w.inject("/p", FileChangeKind::Overflow);
    w.inject("/p", FileChangeKind::Overflow);
    w.inject("/p/x.txt", FileChangeKind::Modified);
    w.advance(100ms);
    CHECK_EQ(w.poll(ev), 2u);
    CHECK(ev.size() == 2u && ev[0].path == std::filesystem::path("/p") && ev[0].kind == FileChangeKind::Overflow &&
          ev[1].kind == FileChangeKind::Modified);
    CHECK_EQ(std::string(toString(FileChangeKind::Overflow)), std::string("Overflow"));
    w.unwatchAll();
    CHECK(w.watchedDirectories().empty());
}

bool waitForEvent(IFileWatcher& w, const std::filesystem::path& path, FileChangeKind kind,
                  std::vector<FileChangeEvent>& seen) {
    std::error_code ec;
    const auto target = std::filesystem::weakly_canonical(path, ec);
    for (int i = 0; i < 300; ++i) {
        w.poll(seen);
        for (const auto& e : seen) {
            if (std::filesystem::weakly_canonical(e.path, ec) == target && e.kind == kind) {
                return true;
            }
        }
        std::this_thread::sleep_for(20ms);
    }
    return false;
}

void testRealWatcher(TestContext& ctx, std::unique_ptr<IFileWatcher> w) {
    TempDir tmp(std::string("watch_") + std::string(w->backendName()));
    tmp.writeFile("assets/existing.txt", "v1");
    tmp.writeFile("assets/sub/deep.txt", "d1");
    std::this_thread::sleep_for(50ms);
    CHECK(w->watch(tmp.path() / "assets", true).ok());
    CHECK_EQ(w->watch(tmp.path() / "nope", true).code(), ErrorCode::NotFound);
    // Native backends must see changes made right after watch() returns (no settling delay).

    std::vector<FileChangeEvent> seen;
    tmp.writeFile("assets/created.txt", "new");
    CHECK(waitForEvent(*w, tmp.path() / "assets" / "created.txt", FileChangeKind::Added, seen));
    seen.clear();
    std::this_thread::sleep_for(50ms);
    tmp.writeFile("assets/existing.txt", "v2-longer");
    CHECK(waitForEvent(*w, tmp.path() / "assets" / "existing.txt", FileChangeKind::Modified, seen));
    seen.clear();
    tmp.writeFile("assets/sub/deep.txt", "d2-longer");
    CHECK(waitForEvent(*w, tmp.path() / "assets" / "sub" / "deep.txt", FileChangeKind::Modified, seen));
    seen.clear();
    std::filesystem::remove(tmp.path() / "assets" / "created.txt");
    CHECK(waitForEvent(*w, tmp.path() / "assets" / "created.txt", FileChangeKind::Removed, seen));

    // Native event -> virtual path (what the AssetManager hot-reload does).
    Vfs vfs;
    CHECK(vfs.mount("/game", LocalDirMount::create(tmp.path() / "assets").value(), MountPriorities::DevLocal).ok());
    const auto vps = vfs.virtualPathsFromNative(tmp.path() / "assets" / "sub" / "deep.txt");
    CHECK(vps.size() == 1u && vps[0].str() == "/game/sub/deep.txt");
    w->unwatchAll();
    std::cout << "  watcher backend '" << w->backendName() << "' OK\n";
}

// ---------------------------------------------------------------------------------------------------------
// Executors: who runs the queue's work.
// ---------------------------------------------------------------------------------------------------------

/// Host-like executor: one thread of its own, records every post, keeps each piece of work alive for a while
/// after running it (as a pool that destroys its task objects late). The queue's state must survive that.
class LingeringExecutor final : public IIoExecutor {
public:
    explicit LingeringExecutor(std::chrono::milliseconds linger) : linger_(linger) {
        thread_ = std::thread([this] { run(); });
    }
    ~LingeringExecutor() override {
        {
            std::lock_guard lock(mutex_);
            stop_ = true;
        }
        cv_.notify_all();
        thread_.join();
    }
    void post(std::function<void()> work, IoPriority) override {
        posts.fetch_add(1);
        {
            std::lock_guard lock(mutex_);
            work_.push_back(std::move(work));
        }
        cv_.notify_all();
    }
    void drain() {
        std::unique_lock lock(mutex_);
        drained_.wait(lock, [&] { return work_.empty() && !busy_; });
    }
    [[nodiscard]] std::thread::id threadId() const { return thread_.get_id(); }
    std::atomic<int> posts{0};

private:
    void run() {
        std::unique_lock lock(mutex_);
        for (;;) {
            cv_.wait(lock, [&] { return stop_ || !work_.empty(); });
            if (work_.empty()) {
                return;
            }
            auto work = std::move(work_.front());
            work_.pop_front();
            busy_ = true;
            lock.unlock();
            work();
            std::this_thread::sleep_for(linger_);
            work = nullptr; // what the work captured dies only now
            lock.lock();
            busy_ = false;
            drained_.notify_all();
        }
    }

    std::chrono::milliseconds linger_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable drained_;
    std::deque<std::function<void()>> work_;
    bool busy_ = false;
    bool stop_ = false;
    std::thread thread_;
};

/// Runs the work inside post(), on the submitting thread (allowed by the IIoExecutor contract).
class InlineExecutor final : public IIoExecutor {
public:
    void post(std::function<void()> work, IoPriority) override {
        posts.fetch_add(1);
        work();
    }
    std::atomic<int> posts{0};
};

void testStandaloneQueue(TestContext& ctx) {
    // Without an executor the queue owns a ThreadIoExecutor of workerCount threads.
    auto vfs = std::make_shared<Vfs>();
    auto mem = std::make_shared<MemoryMount>();
    CHECK(mem->addFile("f.bin", "standalone").ok());
    CHECK(vfs->mount("/", mem, 0).ok());
    AsyncIoQueueConfig cfg;
    cfg.workerCount = 1;
    cfg.startPaused = true;
    {
        AsyncIoQueue queue(vfs, cfg);
        CHECK_EQ(queue.workerCount(), 1u);
        std::mutex m;
        std::vector<int> order;
        for (int i = 0; i < 12; ++i) {
            CHECK(queue.readFile(vp("/f.bin"), static_cast<IoPriority>(3 - (i % 4)), [&, i](IoResult& r) {
                std::lock_guard lock(m);
                if (r.status.ok() && toString(r.data) == "standalone") {
                    order.push_back(3 - (i % 4));
                }
            }).ok());
        }
        queue.resume();
        queue.waitIdle();
        CHECK_EQ(order.size(), 12u);
        CHECK(std::is_sorted(order.begin(), order.end()));
        CHECK(queue.readFileAsync(vp("/f.bin"))->take().status.ok());
    }
    {
        // Destroyed with work queued: every request completes (Cancelled) before the owned threads go.
        cfg.workerCount = 3;
        std::atomic<int> cancelled{0};
        {
            AsyncIoQueue queue(vfs, cfg);
            for (int i = 0; i < 20; ++i) {
                CHECK(queue.readFile(vp("/f.bin"), IoPriority::Normal, [&](IoResult& r) {
                    cancelled.fetch_add(r.status.code() == ErrorCode::Cancelled ? 1 : 0);
                }).ok());
            }
        }
        CHECK_EQ(cancelled.load(), 20);
    }
    {
        // ThreadIoExecutor alone: runs everything posted, most urgent first, then joins.
        std::atomic<int> ran{0};
        {
            ThreadIoExecutor executor(2);
            CHECK_EQ(executor.threadCount(), 2u);
            for (int i = 0; i < 100; ++i) {
                executor.post([&] { ran.fetch_add(1); }, static_cast<IoPriority>(i % 4));
            }
        }
        CHECK_EQ(ran.load(), 100);
    }
}

void testHostExecutor(TestContext& ctx) {
    // With a host executor, every request runs on the host's thread: the queue starts none.
    auto vfs = std::make_shared<Vfs>();
    auto mem = std::make_shared<MemoryMount>();
    for (int i = 0; i < 16; ++i) {
        CHECK(mem->addFile("f" + std::to_string(i), pattern(500, static_cast<std::uint32_t>(i))).ok());
    }
    CHECK(vfs->mount("/", mem, 0).ok());
    LingeringExecutor host(0ms);
    AsyncIoQueueConfig cfg;
    cfg.workerCount = 4;
    AsyncIoQueue queue(vfs, host, cfg);
    std::atomic<int> offThread{0};
    std::atomic<int> good{0};
    for (int i = 0; i < 16; ++i) {
        CHECK(queue.readFile(vp("/f" + std::to_string(i)), IoPriority::Normal, [&, i](IoResult& r) {
            offThread.fetch_add(std::this_thread::get_id() != host.threadId() ? 1 : 0);
            good.fetch_add(r.status.ok() && r.data == pattern(500, static_cast<std::uint32_t>(i)) ? 1 : 0);
        }).ok());
    }
    queue.waitIdle();
    CHECK_EQ(good.load(), 16);
    CHECK_EQ(offThread.load(), 0);
    // One request per piece of work: a runner hands itself over again after each request.
    CHECK(host.posts.load() >= 16);
}

void testQueueDestroyedWhileRunnerEnds(TestContext& ctx) {
    // The executor keeps the runner's work object (and what it holds) alive after the queue is gone: the
    // queue's state is shared with the runners, so nothing freed is touched, and it is released afterwards.
    LingeringExecutor host(300ms);
    std::weak_ptr<Vfs> weakVfs;
    std::atomic<int> completions{0};
    {
        auto vfs = std::make_shared<Vfs>();
        auto mem = std::make_shared<MemoryMount>();
        CHECK(mem->addFile("a.bin", "abc").ok());
        CHECK(vfs->mount("/", mem, 0).ok());
        weakVfs = vfs;
        AsyncIoQueue queue(std::move(vfs), host);
        CHECK(queue.readFile(vp("/a.bin"), IoPriority::Normal, [&](IoResult& r) {
            completions.fetch_add(r.status.ok() ? 1 : 0);
        }).ok());
        CHECK(queue.readFileAsync(vp("/a.bin"))->take().status.ok());
    } // destroyed while the executor still holds the last runner's work
    CHECK_EQ(completions.load(), 1);
    CHECK(!weakVfs.expired()); // still held by the queue state the runner shares
    host.drain();
    CHECK(weakVfs.expired()); // released once the runner's work is gone
}

void testShutdownFromCallback(TestContext& ctx) {
    // shutdown() called from a completion callback cancels the rest and does not wait for itself.
    auto vfs = std::make_shared<Vfs>();
    auto mem = std::make_shared<MemoryMount>();
    CHECK(mem->addFile("a.bin", "abc").ok());
    CHECK(vfs->mount("/", mem, 0).ok());
    for (IIoExecutor* host : {static_cast<IIoExecutor*>(&cypakyr::test::executor()), static_cast<IIoExecutor*>(nullptr)}) {
        AsyncIoQueueConfig cfg;
        cfg.workerCount = 1;
        cfg.startPaused = true;
        auto queue = host != nullptr ? std::make_unique<AsyncIoQueue>(vfs, *host, cfg)
                                     : std::make_unique<AsyncIoQueue>(vfs, cfg);
        std::atomic<int> ok{0};
        std::atomic<int> cancelled{0};
        std::atomic<bool> shutdownReturned{false};
        CHECK(queue->readFile(vp("/a.bin"), IoPriority::Critical, [&](IoResult& r) {
            ok.fetch_add(r.status.ok() ? 1 : 0);
            queue->shutdown();
            shutdownReturned.store(true);
        }).ok());
        for (int i = 0; i < 5; ++i) {
            CHECK(queue->readFile(vp("/a.bin"), IoPriority::Background, [&](IoResult& r) {
                cancelled.fetch_add(r.status.code() == ErrorCode::Cancelled ? 1 : 0);
            }).ok());
        }
        queue->resume();
        CHECK(queue->waitIdleFor(10s));
        CHECK(shutdownReturned.load());
        CHECK_EQ(ok.load(), 1);
        CHECK_EQ(cancelled.load(), 5);
        CHECK_EQ(queue->readFile(vp("/a.bin"), IoPriority::Normal, nullptr).code(), ErrorCode::Cancelled);
        queue.reset();
    }
    {
        // Two callbacks, in flight at the same time on two threads, both shut the queue down: neither waits
        // for the other.
        AsyncIoQueueConfig cfg;
        cfg.workerCount = 2;
        cfg.startPaused = true;
        AsyncIoQueue queue(vfs, cypakyr::test::executor(), cfg);
        std::atomic<int> arrived{0};
        std::atomic<int> returned{0};
        auto both = [&](IoResult&) {
            arrived.fetch_add(1);
            const auto deadline = std::chrono::steady_clock::now() + 5s;
            while (arrived.load() < 2 && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::yield();
            }
            queue.shutdown();
            returned.fetch_add(1);
        };
        CHECK(queue.readFile(vp("/a.bin"), IoPriority::Normal, both).ok());
        CHECK(queue.readFile(vp("/a.bin"), IoPriority::Normal, both).ok());
        queue.resume();
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (returned.load() < 2 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(1ms);
        }
        CHECK_EQ(arrived.load(), 2);
        CHECK_EQ(returned.load(), 2);
    }
    {
        // The queue destroyed from its own completion callback (standalone: the owned thread is detached).
        auto queue = std::make_unique<AsyncIoQueue>(vfs);
        std::mutex m;
        std::condition_variable cv;
        bool destroyed = false;
        CHECK(queue->readFile(vp("/a.bin"), IoPriority::Normal, [&](IoResult&) {
            queue.reset();
            std::lock_guard lock(m);
            destroyed = true;
            cv.notify_all();
        }).ok());
        std::unique_lock lock(m);
        CHECK(cv.wait_for(lock, 10s, [&] { return destroyed; }));
    }
}

void testInlineExecutor(TestContext& ctx) {
    // post() may run the work before it returns: the queue never calls it with its lock held.
    auto vfs = std::make_shared<Vfs>();
    auto mem = std::make_shared<MemoryMount>();
    CHECK(mem->addFile("a.bin", "inline").ok());
    CHECK(vfs->mount("/", mem, 0).ok());
    InlineExecutor host;
    AsyncIoQueue queue(vfs, host);
    int done = 0;
    for (int i = 0; i < 3; ++i) {
        CHECK(queue.readFile(vp("/a.bin"), IoPriority::Normal, [&](IoResult& r) {
            done += r.status.ok() && toString(r.data) == "inline" ? 1 : 0;
            if (done == 1) {
                // Submitting from inside a callback that runs inside post().
                CHECK(queue.readFile(vp("/a.bin"), IoPriority::High, [&](IoResult& inner) {
                    done += inner.status.ok() ? 10 : 0;
                }).ok());
            }
        }).ok());
    }
    CHECK_EQ(done, 13); // everything ran before readFile returned
    CHECK_EQ(queue.pendingCount(), 0u);
    queue.pause();
    auto later = queue.readFileAsync(vp("/a.bin"));
    CHECK(!later->ready()); // paused: nothing is posted
    queue.resume();
    CHECK(later->ready() && later->take().status.ok());
}

/// Linux: roots on file systems whose changes inotify does not see (WSL's view of Windows drives, network
/// and FUSE file systems) are scanned instead. Watching a directory in the working directory exercises it
/// when the build tree sits on such a file system (a Windows drive seen from WSL).
void testWatcherInWorkingDirectory(TestContext& ctx) {
    std::error_code ec;
    const auto base = std::filesystem::current_path(ec) /
                      ("cypakyr_watch_cwd_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(base, ec);
    if (ec) {
        std::cout << "  watcher in working directory: skipped (not writable)\n";
        return;
    }
    {
        auto w = createFileWatcher(FileWatcherConfig{50ms, 100ms});
        CHECK(w->watch(base, true).ok());
        std::vector<FileChangeEvent> seen;
        {
            std::ofstream(base / "made.txt") << "x";
        }
        CHECK(waitForEvent(*w, base / "made.txt", FileChangeKind::Added, seen));
        w->unwatchAll();
    }
    std::filesystem::remove_all(base, ec);
}

} // namespace

int main() {
    TestContext ctx;
    TestIo testIo; // the suites' queues run on its threads
    testPriorityOrder(ctx);
    testCancellation(ctx);
    testConcurrentRanges(ctx);
    testErrorsBackpressureAndShutdown(ctx);
    testStressMixed(ctx);
    testAsyncWrites(ctx);
    testDebouncerAndMock(ctx);
    testRealWatcher(ctx, createFileWatcher(FileWatcherConfig{50ms, 100ms}));
    testRealWatcher(ctx, createPollingFileWatcher(FileWatcherConfig{50ms, 100ms}));
    testWatcherInWorkingDirectory(ctx);
    testStandaloneQueue(ctx);
    testHostExecutor(ctx);
    testQueueDestroyedWhileRunnerEnds(ctx);
    testShutdownFromCallback(ctx);
    testInlineExecutor(ctx);
    return ctx.summary("AsyncIoRegression");
}
