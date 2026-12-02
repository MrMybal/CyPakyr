# CyPakyr — Version history

## Current status and limits

The library is **0.1.0**, with the development changes below. The archive format
remains **.cypak v1**. The separate documentation reader uses **CyDoc 0.2.0**.
This distribution provides source builds.

* The macOS FSEvents backend still needs validation on a macOS host.
* Linux Clang outside Android has no recorded project campaign.
* CyFold codecs and CyKive metadata require their optional bridges, disabled by default.
* XXH64 detects corruption; archives provide neither encryption nor cryptographic signatures.
* Applications supply texture, mesh and audio decoders and GPU integration.
* Watcher overflow rescans resident source stamps; metadata needs an explicit `scanMeta` rescan.

Report problems in the [GitHub issue tracker](https://github.com/MrMybal/CyPakyr/issues).
No per-version bug-ticket list is published. [Français](VERSION.fr.md).

## Unreleased (after 0.1.0)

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
