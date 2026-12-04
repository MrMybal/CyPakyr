# CyPakyr — Version history

## Current status and limits

The library is **0.2.1**. The archive format
remains **.cypak v1**. The separate documentation reader uses **CyDoc 0.2.0**.
This distribution provides source builds.

* The macOS FSEvents backend still needs validation on a macOS host.
* Linux Clang is validated with Cyngine's Clang 23.1.7 under WSL (Ubuntu 24.04); not yet on a native Linux host.
* CyFold codecs and CyKive metadata require their optional bridges, disabled by default.
* XXH64 detects corruption; archives provide neither encryption nor cryptographic signatures.
* Applications supply texture, mesh and audio decoders and GPU integration.
* Watcher overflow rescans resident source stamps; metadata needs an explicit `scanMeta` rescan.

Report problems in the [GitHub issue tracker](https://github.com/MrMybal/CyPakyr/issues).
No per-version bug-ticket list is published. [Français](VERSION.fr.md).

## 0.2.1 — 2026-12-04

Dependency update: no interface change and no behaviour change; the package still asks for 0.2
(`SameMinorVersion`).

* Validated against CySkalyr 0.12.0 (`a1414a4`), which CyPakyr reaches only through CyKive's package (CyKive asks
  for CySkalyr 0.9 and accepts 0.12). CyPakyr includes no CySkalyr header, so nothing in its build changes.
* `docs/BuildManifest.md` lists the current revisions. CySokl 0.3.1, CyKive 0.4.1 and CyFold 0.3.0 now have new
  commit ids, with the same trees as the ones recorded for 0.2.0.
* The official prefixes `build/install` and `build/install-linux` are reinstalled at 0.2.1.

## 0.2.0 — 2026-12-04

Interface additions (`IIoExecutor`, executor-taking `AsyncIoQueue` constructor, `writeFile`, page hashes): minor
version 0.2.0. Code written for 0.1 compiles unchanged; the package asks for 0.2 (`SameMinorVersion`).

* `AsyncIoQueue` owns no thread: its work goes through an `IIoExecutor` (`cypakyr/io/IoExecutor.h`, one
  operation: post a piece of work). One request per piece of work, at most `workerCount` at a time, state shared
  with the running work so that a queue destroyed while a runner ends touches nothing freed.
  `AsyncIoQueue(vfs, executor, config)` starts no thread; `AsyncIoQueue(vfs, config)` keeps the previous
  behaviour with an owned `ThreadIoExecutor` of `workerCount` threads. `shutdown()` called from a completion
  callback delivers the remaining cancellations itself and never waits for its own thread.
* File watchers without threads (win32, inotify, polling): the system queues notifications and `poll()` collects
  them; the polling backend scans inside `poll()`. On Linux, roots on file systems inotify cannot see (Windows
  drives under WSL, NFS, SMB, FUSE) are detected with `statfs()` and scanned instead.
* `PakCompressorRegistry::defaultRegistry()` returns a new registry per call: nothing is kept until exit.
* `CYPAKYR_TRACE_ENABLED` follows `CYINSIGHTLIB_ENABLED` when not defined; optional tracing pins CyInsightLib
  0.1.1 (tag `v0.1.1`, `bc84472`) and an installed package must be 0.1.1. Fix: a traced build under Clang with
  `-Wpedantic -Werror` no longer fails on the `__COUNTER__` of CyInsightLib's macros (C2y extension in Clang 23):
  CyPakyr's targets get `-Wno-c2y-extensions` when the compiler knows it.
* Cyngine build conditions: `CYPAKYR_CYNGINE_STRICT`, `CYPAKYR_CYNGINE_TIER`, no floating-point contraction
  under Clang, `scripts/validate_cyngine.py` (four tiers, Windows and Linux, both bridges), `docs/BuildManifest.md`. Validated against CySokl 0.3.1, CySkalyr 0.11.1, CyKive 0.4.1 and CyFold 0.3.0.
* Official prefixes: `scripts/install_prefixes.py` installs `build/install` (Windows) and `build/install-linux`
  through a verified staging copy. With a bridge on, CyKive / CyFold (and CySkalyr / CySokl for CyKive's package)
  are looked for in the sibling prefix of the platform: `build/install`, `build/install-linux` or
  `build/install-android-<abi>`. `scripts/validate.py` installs into `build/validate-install`.

* Optional CyInsightLib instrumentation for VFS, archives, I/O and assets; CLI `--trace`, shared host sessions and runtime-free default builds.

* Complete English/French manual with the CyDoc 0.2.0 offline reader and CMake installation support.

* `.cypak`: optional page-hash table (header flag bit 1, preamble fields 24–31, default 4 KiB pages): every
  ReadRange / block / zero-copy view is verified; v1-compatible (same magic, older archives still open).
* `AsyncIoQueue::writeFile` / `writeFileAsync` (atomic whole-file writes on workers), `bytesWritten` telemetry.
* `FileWatcher`: `FileChangeKind::Overflow` (win32 buffer overflow / `ERROR_NOTIFY_ENUM_DIR`, inotify
  `IN_Q_OVERFLOW`, FSEvents dropped events).
* `AssetManager`: hot-reload cascade to dependents (`reloadDependents`), `.meta` hot-reload (registry update, new
  dependencies, cycle rejection), stamp-based rescan on watcher overflow, per-category LRU eviction index.
* XXH64 ~5x faster (memcpy loads). Unique temporary names in `LocalDirMount::write`.
* clang-cl strict warnings; on-device `AndroidApkMount` APK test (`scripts/android_apk_test.py`).
* Debug libraries carry a `d` suffix (`cypakyr_vfsd.lib`…): Debug and Release install side by side in one prefix.

## 0.1.0 — 2026-11-29

First complete implementation of the execution plan (milestones 0 → 4).

* **M0** — CMake package, `Status`/`Result`, XXH64 (streaming), `AssetUuid` v4/v5, `VirtualPath` (anti-traversal,
  strict UTF-8), `LocalDirMount`, `MemoryMount`, prioritized copy-on-write `Vfs`.
* **M1** — `.cypak` format v1 (`"CYPAKYR\x01"`), deterministic `PakWriter` (sorted, 4 KB alignment, XXH64
  dedup with byte confirmation), `PakReader` (mmap / pread, O(log N), `ReadRange`, zero-copy views),
  `IPakCompressor` + `StoredRaw`, block compression, patch paks with tombstones and chaining, `diffPaks`,
  `PakArchiveMount`, `cypakyr_cli`.
* **M2** — `CancelToken`, `AsyncIoQueue` (4 priorities, cancellation, futures, backpressure, telemetry),
  `FileWatcher` (win32, inotify, FSEvents, polling, mock) with debouncing, `AndroidApkMount`.
* **M3** — `AssetMeta` + `TextMetaCodec`/`IMetaCodec`, `AssetRegistry` (cycles, scan), `MemoryBudget`,
  `AssetHandle<T>` (generational, ref-counted), `AssetManager` (async graph loading, LRU eviction, atomic hot-reload).
* **M4** — security/corruption regression suite, measurements, scripts, examples, optional
  `CyFoldBridge` / `CyKiveBridge` (OFF by default), consumer handoff.

Format compatibility: `.cypak` v1 and `# cypakyr-meta 1` are frozen; any incompatible change bumps the magic byte /
meta header.
