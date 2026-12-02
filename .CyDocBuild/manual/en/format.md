---
id: format
title: .cypak format v1
description: Binary layout, integrity tables, compression records and compatibility rules.
section: Reference
parent: archives
order: 90
revision: 1
previous: api
next: troubleshooting
---

## Layout {#layout}

All integers are little-endian. The public constants are in `cypakyr/pak/PakFormat.h`.

```text
[0, 48)             Header
[48, indexOffset)   Data blobs and zero padding
[indexOffset, EOF)  Preamble | entries | blocks | strings | optional page hashes
```

Each nonempty blob starts on `dataAlignment` (4096 by default). The index begins on a 16-byte boundary after the last blob and ends exactly at EOF; extra bytes are rejected.

## Header: 48 bytes {#header}

| Offset | Bytes | Field | Meaning |
| --- | --- | --- | --- |
| 0 | 8 | `magic` | `CYPAKYR` followed by byte `0x01` |
| 8 | 4 | `entryCount` | Number of index entries |
| 12 | 4 | `dataAlignment` | Power of two, at most 1 MiB |
| 16 | 8 | `indexOffset` | Index start, at least 48 |
| 24 | 8 | `indexSize` | `indexOffset + indexSize` equals file size |
| 32 | 4 | `flags` | Bit 0: Patch; bit 1: PageHashes |
| 36 | 4 | `headerChecksum` | Low 32 bits of XXH64 of header with this field zeroed |
| 40 | 8 | `indexChecksum` | XXH64, seed 0, of the complete index |

## Index preamble: 32 bytes {#preamble}

| Offset | Bytes | Field |
| --- | --- | --- |
| 0 | 4 | `entryRecordSize = 64` |
| 4 | 4 | `blockRecordSize = 16` |
| 8 | 4 | `blockCount` |
| 12 | 4 | `stringTableSize` |
| 16 | 8 | `baseIndexChecksum`, previous layer's index identity for a patch |
| 24 | 4 | `pageSize`, power of two from 512 bytes to 1 MiB |
| 28 | 4 | `pageHashCount = ceil(indexOffset / pageSize)`, or 0 when `indexOffset == 48` |

The final two fields must be zero without the PageHashes flag. The index contains the preamble, `entryCount × 64` bytes of entries, `blockCount × 16` bytes of block records, the string table and `pageHashCount × 8` bytes of hashes.

## Entry: 64 bytes {#entries}

| Offset | Bytes | Field | Rule |
| --- | --- | --- | --- |
| 0 | 8 | `pathHash` | `pathHash64(path)`, using the public path-hash seed |
| 8 | 4 | `pathOffset` | Offset within string table |
| 12 | 4 | `pathLength` | Nonempty canonical relative UTF-8 path |
| 16 | 8 | `dataOffset` | Aligned blob offset; 0 for an empty stored payload |
| 24 | 8 | `storedSize` | Stored bytes |
| 32 | 8 | `originalSize` | Uncompressed bytes |
| 40 | 8 | `contentHash` | XXH64, seed 0, of uncompressed content |
| 48 | 4 | `compressorId` | 0: StoredRaw; 0x100–0xFFFF: CyFold; 0x10000+: application |
| 52 | 4 | `flags` | Bit 0: Tombstone, allowed only in patches |
| 56 | 4 | `blockSize` | 0 for StoredRaw; otherwise power of two, 4 KiB to 16 MiB |
| 60 | 4 | `firstBlock` | First block-record index |

Entries are strictly sorted by path bytes without duplicates. Tombstones retain their path identity and have no payload. StoredRaw entries have `storedSize == originalSize`, no compressed blocks and contiguous bytes suitable for range reads or mapped views.

## Compressed blocks: 16 bytes each {#blocks}

| Offset | Bytes | Field |
| --- | --- | --- |
| 0 | 8 | Offset relative to entry `dataOffset` |
| 8 | 4 | Stored block size, greater than zero |
| 12 | 4 | Flags: bit 0 means Raw fallback |

An entry has `ceil(originalSize / blockSize)` consecutive blocks beginning at `firstBlock`. The default block size is 64 KiB. Only blocks overlapping the requested range are decoded. A Raw block is stored without compression and has its original block length.

## Page hashes and compatibility {#pages}

With PageHashes enabled, hash *i* covers file bytes `[max(i × pageSize, 48), min((i + 1) × pageSize, indexOffset))`. The header is excluded; page boundaries use absolute file offsets. The table stores little-endian XXH64 values, 8 bytes per page (about 0.2% overhead at 4 KiB).

The writer defaults to 4096-byte pages; `pageHashSize = 0` omits the table. The reader defaults to `verifyPages = true`, caches successful verification and requires immutable mounted content. `verifyAll()` checks all pages again, including padding. Whole-entry reads also verify content hashes by default.

This is an extension of major format v1. Older archives without the flag remain readable, with zeroes in preamble bytes 24–31. Format-breaking changes require a new magic version byte. The metadata format is separately identified by `# cypakyr-meta 1`.

## Validation and reproducibility {#validation}

Opening validates magic, known flags, header checksum, alignment, actual file bounds and configured size/count limits before trusting allocations. It then verifies index checksum, record sizes, section bounds, paths, path hashes, strict sort order, blob/block bounds, codec layout, tombstones and the exact page-table size. Invalid structures fail with an explicit status.

Determinism comes from canonical sorting, zero padding, no timestamps and deterministic codecs. Deduplication compares hash/size/codec and confirms bytes. [Patch generation](doc:archives#patches) removes unchanged entries and emits tombstones for missing files in the complete new content set.
