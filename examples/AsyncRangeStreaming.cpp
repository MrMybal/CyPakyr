// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Example: CyTexyr-style streaming. Mip / tile pages are read with ReadRange at 4 KB-aligned offsets, the visible
// tiles at Critical priority, prefetch at Background, and a camera cut cancels the stale prefetch.
#include "cypakyr/CyPakyr.h"

#include <atomic>
#include <filesystem>
#include <iostream>

using namespace cypakyr;

int main() {
    const auto dir = std::filesystem::temp_directory_path() / "cypakyr_example_streaming";
    std::filesystem::create_directories(dir);

    // A fake 4 MiB virtual texture: 1024 tiles of 4 KiB.
    constexpr std::uint64_t kTile = 4096;
    ByteBuffer texture(1024 * kTile);
    for (std::size_t i = 0; i < texture.size(); ++i) {
        texture[i] = static_cast<Byte>(i / kTile);
    }
    PakWriter writer;
    (void)writer.addFile("textures/terrain.cytex", texture);
    (void)writer.writeToFile(dir / "streaming.cypak");

    auto vfs = std::make_shared<Vfs>();
    (void)vfs->mount("/", PakArchiveMount::open(dir / "streaming.cypak").value(), MountPriorities::Base);
    AsyncIoQueueConfig cfg;
    cfg.workerCount = 4;
    AsyncIoQueue io(vfs, cfg);
    const auto path = VirtualPath::parse("/textures/terrain.cytex").value();

    std::atomic<int> visible{0};
    std::atomic<int> prefetched{0};
    std::atomic<int> cancelled{0};
    auto prefetchToken = CancelToken::create();
    for (std::uint64_t tile = 0; tile < 1024; ++tile) {
        (void)io.readRange(path, ByteRange{tile * kTile, kTile}, IoPriority::Background, [&](IoResult& r) {
            (r.status.code() == ErrorCode::Cancelled ? cancelled : prefetched).fetch_add(1);
        }, prefetchToken);
    }
    for (std::uint64_t tile = 500; tile < 516; ++tile) {
        (void)io.readRange(path, ByteRange{tile * kTile, kTile}, IoPriority::Critical, [&, tile](IoResult& r) {
            if (r.status.ok() && r.data[0] == static_cast<Byte>(tile)) {
                visible.fetch_add(1);
            }
        });
    }
    prefetchToken.cancel(); // camera cut: the old prefetch is useless now
    io.waitIdle();

    const auto t = io.telemetry();
    std::cout << "visible tiles=" << visible << " prefetched=" << prefetched << " cancelled=" << cancelled << "\n"
              << "throughput=" << t.throughputMBps << " MB/s  p50=" << t.latencyP50Ms << " ms  p99=" << t.latencyP99Ms
              << " ms\n";
    io.shutdown();
    vfs->unmountAll();
    std::filesystem::remove_all(dir);
    return visible == 16 ? 0 : 1;
}
