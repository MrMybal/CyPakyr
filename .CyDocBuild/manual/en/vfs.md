---
id: vfs
title: Virtual file system
description: Resolve portable paths across directories, archives, memory and Android assets.
section: Manual
parent: overview
order: 30
revision: 2
previous: tracing
next: archives
---

## Paths and providers {#paths}

A `VirtualPath` is absolute, case-sensitive UTF-8 with `/` separators, such as `/game/textures/stone.cytex`. Backslashes are normalized; `.` segments and duplicate internal separators are removed. A `..` segment is always rejected. UNC paths, drive prefixes, controls, invalid UTF-8, Windows device names and trailing dots/spaces in segments are also rejected. Percent escapes remain literal filename characters, without URL decoding.

Limits are 1024 bytes per path, 255 per segment and 64 segments. Mounts validate their relative paths again. `LocalDirMount` rejects symlinks escaping its root by default.

| Provider | Use |
| --- | --- |
| `LocalDirMount` | Loose development files and writable directories |
| `PakArchiveMount` | Immutable base, DLC and patch archives |
| `MemoryMount` | Procedural files and temporary content |
| `AndroidApkMount` | APK assets through Android's asset manager |

## Overlay priorities {#priorities}

| Layer | Priority |
| --- | --- |
| `MountPriorities::Base` | 0 |
| `MountPriorities::Dlc` / `Patch` | 100 |
| `MountPriorities::Mod` | 200 |
| `MountPriorities::DevLocal` | 1000 |

Search runs from highest to lowest priority; the most recent mount wins a tie. The first file wins. A tombstone stops the search with `NotFound` and hides lower layers; a higher-priority mod can reintroduce the path.

Use `mount("/game", backend, priority)` and retain its returned `MountId` for `unmount(id)`. Mount changes publish an immutable table, leaving in-flight reads' previous tables alive. `providers(path)` shows contributing layers. `list()` merges directory children and hides tombstones.

## Reads and writes {#reads}

`readAll(path)` returns a `ByteBuffer`. `readRange(path, ByteRange{offset, size})` requires the entire range to lie in the file. `readInto(path, offset, destination)` fills caller memory and can return fewer bytes at end-of-file.

`VfsConfig::maxReadAllSize` defaults to 2 GiB and bounds allocated reads. Use `readInto` or smaller async ranges for large content. Check each `Status` or `Result` before accessing its value.

`write()` selects the highest-priority writable provider covering the path. Archive mounts are read-only. `LocalDirMount` supports atomic whole-file replacement using a unique temporary file followed by rename. There is no range-write API. See [async writes](doc:streaming#writes).

## Native changes {#native}

`nativePath()` exposes a native location when available. `virtualPathsFromNative()` maps a changed disk file to every virtual path backed by it. The [asset manager](doc:assets#reload) connects this mapping and `FileWatcher` to hot-reload.
