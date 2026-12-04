---
id: troubleshooting
title: Troubleshooting and limits
description: Diagnose mounting, archive, streaming, asset and platform problems.
section: Manual
parent: overview
order: 100
revision: 2
previous: format
next:
---

## Start with the error {#errors}

Log `status.toString()` at the failed operation. Avoid calling `Result::value()` after an error.

| Symptom or code | Check and remedy |
| --- | --- |
| `NotFound` | Check case, absolute virtual path, mount prefix, priority and tombstones with `providers()` |
| `InvalidPath` / `PathTraversal` | Use portable UTF-8 paths, remove device/drive prefixes and reject `..` in the input |
| `ChecksumMismatch`, `Corrupt`, `Truncated` | Run CLI `verify`; restore or rebuild the archive instead of disabling verification |
| `Unsupported` on compressed reads | Register the archive's codec in the reader |
| `Unsupported` on `mappedView` | Use `readRange` for compressed or non-mapped sources |
| `Unsupported` on write | Mount a writable provider covering that virtual path |
| `LimitExceeded` | Check input sizes and configured bounds; use smaller ranges for large files |
| `Busy` | Reduce outstanding requests, increase justified queue capacity or retry later |
| `Cancelled` | Treat as completed cancellation; release data for work no longer needed |
| Asset stays Loading | Call `pollCompleted()` regularly on the main thread and inspect dependencies |
| `DependencyCycle` / `DependencyFailed` | Repair registry dependencies and inspect the failing dependency |
| `TypeMismatch` | Align metadata type and registered loader; hot-reload cannot change a resident asset's type |
| `OutOfBudget` | Release unused handles, collect eligible assets or increase the category budget |

## Reload does not appear {#reload}

Watch the native development directory before calling `enableHotReload`. Ensure the changed file maps into the VFS and registry. Poll completions on the main thread. Failed reloads deliberately preserve the old object; inspect notifications and handle errors. On overflow, resident source stamps are rescanned, while lost metadata events require an explicit metadata rescan.

## Build or install fails {#build}

For `find_package` errors, point `CMAKE_PREFIX_PATH` at the installation prefix, not its `include/` directory. Match Debug/Release configurations. On Windows, use an x64 compiler environment or the Python helper. Optional bridge dependencies are unnecessary when the bridge options remain `OFF`.

## Platform and format limits {#limits}

The macOS FSEvents backend has not been validated on a macOS host in the recorded project campaign. Linux Clang is validated with the Cyngine engine's Clang 23.1.7 under WSL (Ubuntu 24.04), not yet on a native Linux host; Windows clang-cl and the Android NDK are separate targets. Android APK access requires Android's native asset manager and appropriate packaging.

Built-in archives use `StoredRaw`; additional compression needs matching codecs. No encryption, cryptographic signature, partial write API, texture decoder, mesh decoder or GPU backend is supplied. Immutable mounted archives must not be modified in place. The library version, archive format version and CyDoc reader version are separate contracts.
