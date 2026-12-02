---
id: archives
title: Archives and patches
description: Create deterministic archives, verify byte ranges and build incremental patch layers.
section: Manual
parent: overview
order: 40
revision: 1
previous: vfs
next: cli
---

## Create an archive {#create}

`PakWriter` accepts memory, lazily read disk files or a directory tree. Paths are canonical relative names. Insertion order does not affect output: paths are sorted, padding is zeroed and no timestamps are written. Compressed output also requires deterministic codecs.

```cpp
cypakyr::Status createArchive() {
    cypakyr::PakWriter writer;
    auto added = writer.addDirectory("Content");
    if (!added) return added;
    auto written = writer.writeToFile("base.cypak");
    return written ? cypakyr::Status::success() : written.status();
}
```

Defaults are 4096-byte blob alignment, `StoredRaw`, deduplication and 4096-byte page hashes. Deduplication compares hash, original size and codec, then confirms equality byte for byte. `writeToMemory()` supports generated content.

## Read and verify {#read}

`PakReader::open()` validates header, index and bounds. `find(relativePath)` returns an optional entry index for `readAll(index)`, `readRange(index, offset, destination)` or `mappedView(index)`.

`mappedView()` requires memory-mapped `StoredRaw` content; keep the reader alive while using its span. Other sources and compressed entries return `Unsupported` for zero-copy access. Range reads decode only overlapping compressed blocks.

Page hashes verify every touched data page when a table is present and `verifyPages` is enabled. Verified pages are cached: mounted archives must stay immutable. `readAll()` also checks the uncompressed content hash by default; `verifyAll()` checks all entries and pages again. Older archives without page hashes cannot provide the same range verification. XXH64 detects corruption; it is not cryptographic authentication or encryption.

## Compression {#compression}

`IPakCompressor` is a pluggable codec interface. `StoredRaw` is built in. Other codecs use independent blocks, 64 KiB by default, with raw fallback for incompressible blocks. Register matching codecs in the writer and reader's `PakCompressorRegistry`. CyFold codecs require the optional bridge.

## Incremental patches {#patches}

Give `makePatchAgainst(layers)` the **complete new content set**, rather than only changed files. Supply layers from base to newest patch. Unchanged files are omitted, new or modified files remain, and absent files become tombstones.

Mount the result above the base. For equal-priority patches, mount oldest to newest. A tombstone hides the lower file and its listing entry. `baseIndexChecksum` records the previous layer's index identity; keep the intended chain together. See [the CLI workflow](doc:cli#patch) and [format reference](doc:format).
