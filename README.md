# CyPakyr

**File system & data layer of Cyngine** — standalone C++20 (MIT, zero third-party dependency):

* **VFS** with prioritized overlay mounts — Base 0 < DLC/Patch 100 < Mods 200 < DevLocal 1000 — over loose
  directories, `.cypak` archives, memory and Android APK assets; strict anti path-traversal.
* **`.cypak` archives** — bit-for-bit deterministic, magic `"CYPAKYR\x01"`, XXH64 content deduplication, 4 KB-aligned
  blobs (DMA / mmap / zero-copy), `ReadRange` that decodes only the touched blocks, incremental **patch paks with
  tombstones**, pluggable `IPakCompressor` (built-in `StoredRaw`, CyFold codecs via the optional bridge).
* **`AsyncIoQueue`** — 4 priority levels, `CancelToken` cancellation, concurrent range reads, telemetry (MB/s, p50/p99).
* **`FileWatcher`** — win32 / inotify / FSEvents / polling backends + deterministic `MockFileWatcher`.
* **`AssetManager`** — 128-bit `AssetUuid`, generational `AssetHandle<T>`, async loading with dependency graph and
  cycle detection, per-category memory budgets with safe LRU eviction, atomic live hot-reload, standalone `.meta`.

```cpp
#include <cypakyr/CyPakyr.h>
using namespace cypakyr;

auto vfs = std::make_shared<Vfs>();
vfs->mount("/game", PakArchiveMount::open("base.cypak").value(), MountPriorities::Base);
vfs->mount("/game", PakArchiveMount::open("patch_1_2.cypak").value(), MountPriorities::Patch);
vfs->mount("/game", LocalDirMount::create("D:/MyGame/Content").value(), MountPriorities::DevLocal);

auto io = std::make_shared<AsyncIoQueue>(vfs);
AssetManager assets(vfs, io, registry);
assets.registerLoader<Texture>(std::make_shared<MyTextureLoader>());
AssetHandle<Texture> albedo = assets.loadAsync<Texture>(albedoUuid, IoPriority::High);
// every frame:
assets.pollCompleted(std::chrono::milliseconds(2));
if (auto tex = albedo.get()) { /* draw */ }
```

## Build

```bash
cmake --preset windows-msvc-release        # or unix-release
cmake --build --preset windows-msvc-release
ctest --preset windows-msvc-release
cmake --install build/windows-msvc-release --prefix build/install
```

Consumers: `find_package(CyPakyr CONFIG REQUIRED)` then link `CyPakyr::CyPakyr` (or `CyPakyr::Vfs`,
`CyPakyr::Packer`, `CyPakyr::Assets`). Options: `CYPAKYR_BUILD_TESTS`, `CYPAKYR_BUILD_MEASUREMENTS`,
`CYPAKYR_BUILD_EXAMPLES`, `CYPAKYR_BUILD_CLI`, `CYPAKYR_SANITIZE_ADDRESS`, `CYPAKYR_SANITIZE_THREAD`,
`CYPAKYR_WARNINGS_AS_ERRORS`, `CYPAKYR_ENABLE_CYFOLD` (OFF), `CYPAKYR_ENABLE_CYKIVE` (OFF).
Helpers: `scripts/build.py`, `scripts/validate.py`, `scripts/build_android.py`.

## Documentation
[Architecture](docs/Architecture.md) · [VFS & priorities](docs/VfsAndMountPriorities.md) ·
[.cypak format](docs/PakFormatSpec.md) · [Async streaming & hot-reload](docs/AsyncStreamingAndHotReload.md) ·
[Asset manager & UUID](docs/AssetManagerAndUuid.md) · [Validation](docs/Validation.md) ·
[Consumer handoff](docs/ConsumerHandoff.md) · [Execution plan](docs/ExecutionPlan.md) · [Français](README.fr.md)

License: MIT — Copyright © 2026 MrMybal CyberAlien.
