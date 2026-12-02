---
id: assets
title: Asset management and hot-reload
description: Use UUID records, typed handles, dependencies and memory budgets.
section: Manual
parent: overview
order: 70
revision: 1
previous: streaming
next: api
---

## UUIDs and metadata {#metadata}

`AssetUuid::generateV4()` creates a random UUID. `fromNameV5(namespace, name)` creates a reproducible one; `assetNamespace()` supplies a fixed namespace. Store UUIDs in scene references so moving a file only changes its registry path.

`AssetRegistry` indexes UUID, path, type, category and dependencies. `scanMeta(vfs, root, codec)` scans sidecars such as `ship.mesh.meta` for `ship.mesh`. The built-in `TextMetaCodec` uses this deterministic text format:

```text
# cypakyr-meta 1
uuid = 886313e1-3b8a-5372-9b90-0c9aee199e5d
type = mesh
category = meshes
dependency = 6ba7b810-9dad-11d1-80b4-00c04fd430c8
prop.lod.count = 4
```

Each dependency must have its own record. `dependencyOrder()` reports missing dependencies or cycles. `IMetaCodec` supports other formats; `CyKiveMetaCodec` requires the optional bridge.

## Supply a loader {#loaders}

Implement `IAssetLoader<T>` and register it with `registerLoader<T>()`. `typeName()` must match the registry type. `decodeOnWorker(context)` decodes CPU data and may run concurrently. `finalizeOnMain(asset, context)` runs within `pollCompleted()` once dependencies are ready, and can retrieve them through `context.dependency<D>(uuid)`. Put GPU uploads there. `memoryCost()` reports budget cost; `onUnload()` runs when the manager drops its reference.

Construct `AssetManager` with shared VFS, I/O queue and registry objects. Call `loadAsync<T>(uuid, priority)`, then regularly call `pollCompleted()` on the main thread (default time budget: 2 ms, with at least one completion handled). Tools can use `loadBlocking<T>()`.

## Handles and memory {#handles}

`AssetHandle<T>` combines a slot and generation with reference counting. `state()` distinguishes `Loading`, `Ready`, `Failed` and `Unloaded`; inspect `error()` for failures. `get()` returns a shared immutable snapshot. The snapshot can outlive a reload or manager destruction; the handle itself is invalidated when the manager is destroyed.

`setBudget(category, bytes)` sets a category budget. Only Ready assets with no external handle references are eligible for LRU eviction. Resident dependents retain handles on their dependencies. Soft budgets allow a visible overrun when everything is referenced; `hardBudgets` instead fails a load with `OutOfBudget`. Release unused handles and call `collectGarbage()` when appropriate.

## Hot-reload {#reload}

Attach an already-configured watcher with `enableHotReload()`. Changed source files are reread and decoded into temporary objects, finalized on the main thread, then swapped into their existing slots. The handle stays the same and `version()` increases. Failed reloads keep the previous working object. Old snapshots remain valid.

Successful reloads cascade to resident dependents by default (`reloadDependents`). Changed `.meta` files update dependencies and categories; invalid metadata, cycles and type changes are rejected. Removed source events preserve the last working object. On watcher overflow, resident sources are compared by size/time stamps; rescan metadata explicitly if metadata events were lost.
