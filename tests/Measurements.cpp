// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Performance measurements (informative, never fail on speed): XXH64, packing MB/s, .cypak read GB/s (mmap and
// positional), O(log N) lookup, AsyncIoQueue throughput / latency. Build with CYPAKYR_BUILD_MEASUREMENTS=ON in a
// Release configuration; results are printed and written to measurements.json next to the binary.
#include "TestHarness.h"

#include <chrono>
#include <cstring>
#include <fstream>
#include <sstream>

using namespace cypakyr;
using namespace cypakyr::test;
using Clock = std::chrono::steady_clock;

namespace {

double seconds(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }

ByteBuffer noise(std::size_t size, std::uint32_t seed) {
    ByteBuffer b(size);
    std::uint64_t x = seed * 0x9E3779B97F4A7C15ull + 1;
    for (auto& v : b) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        v = static_cast<Byte>(x);
    }
    return b;
}

struct Report {
    std::ostringstream json;
    bool first = true;
    void add(const std::string& key, double value, const char* unit) {
        std::cout << "  " << key << " = " << value << " " << unit << "\n";
        json << (first ? "" : ",\n") << "  \"" << key << "\": " << value;
        first = false;
    }
};

} // namespace

int main() {
    TestContext ctx;
    Report report;
    std::cout << "[Measurements] CyPakyr " << CYPAKYR_VERSION_STRING << "\n";

    // XXH64.
    {
        const ByteBuffer data = noise(64u << 20, 1);
        const auto t0 = Clock::now();
        std::uint64_t h = 0;
        for (int i = 0; i < 4; ++i) {
            h ^= xxh64(data, static_cast<std::uint64_t>(i));
        }
        const auto t1 = Clock::now();
        CHECK(h != 0);
        report.add("xxh64_GBps", 4.0 * static_cast<double>(data.size()) / seconds(t0, t1) / 1e9, "GB/s");
    }

    TempDir tmp("measure");
    const auto pakPath = tmp.path() / "bench.cypak";
    constexpr std::size_t kFiles = 2000;
    constexpr std::size_t kFileSize = 64u * 1024u; // 128 MiB of content
    // Packing (disk sink, deduplication on, 4 KB alignment).
    {
        PakWriter writer;
        for (std::size_t i = 0; i < kFiles; ++i) {
            // 1 file out of 8 duplicates another one (dedup work).
            const auto seed = static_cast<std::uint32_t>(i % 8 == 7 ? i - 1 : i);
            CHECK(writer.addFile("data/" + std::to_string(i / 100) + "/f" + std::to_string(i) + ".bin",
                                 noise(kFileSize, seed)).ok());
        }
        const auto t0 = Clock::now();
        auto stats = writer.writeToFile(pakPath);
        const auto t1 = Clock::now();
        CHECK(stats.ok());
        report.add("pack_MBps", static_cast<double>(kFiles * kFileSize) / seconds(t0, t1) / (1024.0 * 1024.0), "MB/s");
        report.add("pack_dedup_entries", static_cast<double>(stats->dedupedEntryCount), "entries");
    }

    for (bool mapped : {true, false}) {
        PakOpenOptions o;
        o.memoryMap = mapped;
        o.verifyContentOnReadAll = false;
        const auto t0 = Clock::now();
        auto reader = PakReader::open(pakPath, o).value();
        const auto t1 = Clock::now();
        report.add(std::string("open_ms_") + (mapped ? "mmap" : "pread"), seconds(t0, t1) * 1000.0, "ms");
        ByteBuffer page(1u << 20);
        std::uint64_t total = 0;
        const auto r0 = Clock::now();
        for (int pass = 0; pass < 2; ++pass) {
            for (std::size_t i = 0; i < reader->entryCount(); ++i) {
                total += reader->readRange(i, 0, page).value();
            }
        }
        const auto r1 = Clock::now();
        report.add(std::string("read_GBps_") + (mapped ? "mmap" : "pread"),
                   static_cast<double>(total) / seconds(r0, r1) / 1e9, "GB/s");
        // 4 KB aligned random tile reads (CyTexyr SVT pattern).
        std::mt19937 rng(3);
        ByteBuffer tile(4096);
        const auto q0 = Clock::now();
        for (int i = 0; i < 100000; ++i) {
            const std::size_t e = rng() % reader->entryCount();
            (void)reader->readRange(e, (rng() % 16) * 4096ull, tile);
        }
        const auto q1 = Clock::now();
        report.add(std::string("tile4k_reads_per_s_") + (mapped ? "mmap" : "pread"), 100000.0 / seconds(q0, q1), "reads/s");
    }

    // O(log N) lookups over 100k entries.
    {
        PakWriter writer;
        for (int i = 0; i < 100000; ++i) {
            CHECK(writer.addFile("dir" + std::to_string(i % 97) + "/asset_" + std::to_string(i) + ".bin", ByteBuffer{}).ok());
        }
        ByteBuffer bytes;
        CHECK(writer.writeToMemory(bytes).ok());
        auto reader = PakReader::openMemory(std::move(bytes)).value();
        std::vector<std::string> keys;
        for (int i = 0; i < 1000; ++i) {
            const int k = (i * 7919) % 100000;
            keys.push_back("dir" + std::to_string(k % 97) + "/asset_" + std::to_string(k) + ".bin");
        }
        std::size_t hits = 0;
        const auto t0 = Clock::now();
        for (int rep = 0; rep < 200; ++rep) {
            for (const auto& k : keys) {
                hits += reader->find(k).has_value() ? 1u : 0u;
            }
        }
        const auto t1 = Clock::now();
        CHECK_EQ(hits, 200000u);
        report.add("lookup_ns_100k_entries", seconds(t0, t1) * 1e9 / 200000.0, "ns");
    }

    // AsyncIoQueue: 4 KB random ranges over the mapped archive.
    {
        auto vfs = std::make_shared<Vfs>();
        CHECK(vfs->mount("/", PakArchiveMount::open(pakPath).value(), 0).ok());
        AsyncIoQueueConfig cfg;
        cfg.workerCount = 4;
        AsyncIoQueue queue(vfs, cfg);
        std::atomic<int> ok{0};
        std::mt19937 rng(9);
        const auto t0 = Clock::now();
        for (int i = 0; i < 20000; ++i) {
            const std::size_t f = rng() % kFiles;
            auto path = VirtualPath::parse("/data/" + std::to_string(f / 100) + "/f" + std::to_string(f) + ".bin").value();
            (void)queue.readRange(path, ByteRange{(rng() % 16) * 4096ull, 4096}, static_cast<IoPriority>(i % 4),
                                  [&](IoResult& r) {
                                      if (r.status.ok()) {
                                          ok.fetch_add(1);
                                      }
                                  });
        }
        queue.waitIdle();
        const auto t1 = Clock::now();
        CHECK_EQ(ok.load(), 20000);
        const auto t = queue.telemetry();
        report.add("asyncio_requests_per_s", 20000.0 / seconds(t0, t1), "req/s");
        report.add("asyncio_latency_p50_ms", t.latencyP50Ms, "ms");
        report.add("asyncio_latency_p99_ms", t.latencyP99Ms, "ms");
    }

    std::ofstream("measurements.json") << "{\n" << report.json.str() << "\n}\n";
    return ctx.summary("Measurements");
}
