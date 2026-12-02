---
id: cli
title: Command-line archive tool
description: Pack, verify, inspect, compare, patch and extract .cypak files.
section: Manual
parent: archives
order: 50
revision: 1
previous: archives
next: streaming
---

## Run the tool {#run}

Enable `CYPAKYR_BUILD_CLI=ON` or use the release preset. Run `cypakyr_cli` from the build directory (append `.exe` on Windows), or add that directory to your command search path. With no command it prints usage and returns 2. Success returns 0; operational failure returns 1.

## Pack and inspect {#pack}

```sh
cypakyr_cli pack Content base.cypak
cypakyr_cli verify base.cypak
cypakyr_cli info base.cypak
cypakyr_cli list base.cypak
```

`pack` recursively includes regular files. `--prefix P` adds a relative archive prefix, `--align N` selects blob alignment and `--no-dedup` disables deduplication. Use a power-of-two alignment at most 1 MiB. Keep output archives outside the input directory so a later pack does not include them. Invalid portable filenames cause an error rather than silent renaming.

## Create a patch {#patch}

```sh
cypakyr_cli patch UpdatedContent patch1.cypak --base base.cypak
cypakyr_cli patch NextContent patch2.cypak --base base.cypak --base patch1.cypak
```

Each source directory is the **complete desired content tree**. A missing file becomes a tombstone. Repeat `--base` in application order, base first and newest patch last. `--align N` is also available.

## Compare and extract {#extract}

```sh
cypakyr_cli diff old.cypak new.cypak
cypakyr_cli unpack base.cypak ExtractedContent
```

`diff` reports added, removed, modified and unchanged paths between two individual archives. `unpack` extracts an individual archive. Use VFS mounts for the effective view of base plus patch layers; see [overlay rules](doc:vfs#priorities).
