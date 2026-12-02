---
id: overview
title: CyPakyr
description: Files, archives, streaming and UUID assets for C++20 applications.
section: Manual
order: 0
revision: 2
previous:
next: quickstart
---

## Purpose {#purpose}

CyPakyr is the standalone file and data layer of Cyngine. Engines and tools use it to address content through a virtual file system, create deterministic `.cypak` archives, stream byte ranges and manage assets by UUID. The default C++20 build uses standard-library and operating-system APIs without third-party C++ packages.

Your application supplies texture, mesh and audio loaders. CyPakyr handles file access, dependencies, scheduling and lifetime; it does not decode those formats or upload GPU resources itself.

## Choose a workflow {#workflows}

| Goal | Guide |
| --- | --- |
| Read a virtual file | [First program](doc:quickstart) |
| Build and consume the CMake package | [Build and integration](doc:build) |
| Layer directories, base content, patches and mods | [Virtual file system](doc:vfs) |
| Create, inspect, verify or patch an archive | [Archives](doc:archives), [CLI](doc:cli) |
| Load without blocking and cancel obsolete work | [Asynchronous I/O](doc:streaming) |
| Load dependencies and reload edited content | [Asset management](doc:assets) |
| Inspect public contracts | [API reference](doc:api), [archive format](doc:format) |
| Capture CPU timings and I/O metrics | [CyInsightLib tracing](doc:tracing) |
| Diagnose a failure | [Troubleshooting](doc:troubleshooting) |

## Data flow {#data-flow}

```diagram
{"type":"flow","title":"Reading content","description":"Optional asynchronous I/O resolves virtual paths through the VFS.","nodes":[{"id":"app","label":"Application","x":0,"y":0},{"id":"io","label":"AsyncIoQueue","x":240,"y":0},{"id":"vfs","label":"VFS and mounts","x":480,"y":0}],"edges":[{"from":"app","to":"io","label":"Read or load"},{"from":"io","to":"vfs","label":"Virtual path"}]}
```

The VFS chooses the highest-priority provider: a directory, memory, archive or Android APK asset. The asset manager adds typed handles, dependencies, memory budgets and hot-reload on top of asynchronous I/O.

## Version and license {#version}

The library version is **0.1.0**, with further development changes recorded in the repository's `VERSION.md`. The archive major format remains **v1**. The manual reader is generated with **CyDoc 0.2.0**, a separate component.

CyPakyr uses the MIT license. Retain its license and the documentation reader's bundled notices when redistributing them. Optional CyFold and CyKive bridges are disabled by default. See [platform limits](doc:troubleshooting#limits).
