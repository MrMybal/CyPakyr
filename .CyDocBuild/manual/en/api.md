---
id: api
title: Public API contracts
description: Select headers and modules and handle values, errors and lifetimes.
section: Reference
parent: overview
kind: api
order: 80
revision: 2
previous: assets
next: format
---

## Modules and includes {#modules}

| Target | Public headers | Role |
| --- | --- | --- |
| `CyPakyr::Vfs` | `core/`, `vfs/`, `io/`, `pak/PakReader.h`, `pak/PakCompressor.h` | Status, hashing, UUIDs, byte sources, mounts, reads, scheduling and watchers |
| `CyPakyr::Packer` | `pak/PakWriter.h` | Archive creation, patches and `diffPaks` |
| `CyPakyr::Assets` | `assets/` | Registry, metadata, handles, loaders and budgets |
| `CyPakyr::CyPakyr` | `CyPakyr.h` | Aggregate target and umbrella header |

Headers are relative to `<cypakyr/...>`. Optional bridge targets expose `bridges/CyFoldBridge.h` and `bridges/CyKiveBridge.h`; their headers are installed only when enabled.

## Errors and values {#errors}

`Status::ok()` or its boolean conversion reports success. `code()` gives the stable `ErrorCode`; `toString()` supplies diagnostic text. `Result<T>` contains a value or a failure status. Check it before `value()`, dereferencing or `operator->`. Move a value when ownership is transferred.

Important codes include `NotFound`, `InvalidPath`, `PathTraversal`, `Corrupt`, `ChecksumMismatch`, `Truncated`, `Unsupported`, `LimitExceeded`, `Busy`, `Cancelled`, `DependencyCycle`, `DependencyFailed`, `TypeMismatch` and `OutOfBudget`. See [remedies](doc:troubleshooting#errors).

## File and archive signatures {#files}

```cpp
Result<MountId> Vfs::mount(std::string_view mountPoint,
    std::shared_ptr<IMount> backend, MountPriority priority, std::string name = {});
Result<ByteBuffer> Vfs::readAll(std::string_view path) const;
Result<ByteBuffer> Vfs::readRange(std::string_view path, ByteRange range) const;
Status Vfs::write(const VirtualPath& path, ByteSpan data);
std::optional<std::size_t> PakReader::find(std::string_view relPath) const noexcept;
Result<ByteBuffer> PakReader::readAll(std::size_t index,
    std::uint64_t maxSize = ~0ull) const;
Status PakReader::verifyAll() const;
```

Mount paths are absolute; archive entry paths are relative. A `ByteRange` contains byte offset and size. Buffers own their bytes; spans and entry path string views require the owning reader/data to remain alive. Keep mapped archives immutable. [VFS](doc:vfs), [archive](doc:archives) and [I/O](doc:streaming) pages explain the overloads and operation contracts.

## Threads and ownership {#threads}

VFS methods and immutable archive readers support concurrent access. Async callbacks run on threads of the I/O queue's executor (its own `ThreadIoExecutor`, or the host's `IIoExecutor`: then CyPakyr starts no thread). File watchers have no thread; `poll()` collects their events. Asset finalization and completion polling belong on the main thread. A loader's worker decoding can run concurrently for different assets. Asset handles use reference counting; `get()` returns an immutable shared snapshot. See [the asset lifecycle](doc:assets#handles) before releasing managers or implementing GPU cleanup.
