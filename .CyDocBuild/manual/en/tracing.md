---
id: tracing
title: Debugging with CyInsightLib
description: Capture CyPakyr timings, I/O metrics and errors in the application's shared tracing session.
section: Manual
parent: build
order: 25
revision: 2
previous: build
next: vfs
---

## Enable instrumentation {#build}

The optional `CYPAKYR_TRACE` switch instruments CyPakyr's implementation, including its CLI, without changing public headers or instrumenting dependency sources. It is independent of optimization and defaults to `OFF`. The default build requires no CyInsightLib headers, runtime or network access; trace arguments and scopes are compiled out.

```sh
python scripts/build.py --build-dir build/trace --config RelWithDebInfo --cli --trace
```

The equivalent CMake option is `-DCYPAKYR_TRACE=ON`. CMake first reuses a host-provided `CyInsightLib::CyInsightLib` target, then looks for an installed CyInsightLib 0.1.1 package. Otherwise it fetches tag `v0.1.1` (revision `bc844721f2c1be0d037cc506be4f7d0d921329a4`) from the public GitHub repository. With `FETCHCONTENT_FULLY_DISCONNECTED=ON` nothing is downloaded: provide the package or set `FETCHCONTENT_SOURCE_DIR_CYINSIGHTLIB` to a local copy.

For offline builds, provide the common package through `CMAKE_PREFIX_PATH`, or set `FETCHCONTENT_SOURCE_DIR_CYINSIGHTLIB` to a checkout of that revision. `CYPAKYR_TRACE_FETCH=OFF` requires an existing target/package. Fetched runtimes are shared, with dependency tests/examples disabled. Their package is installed once alongside an instrumented standalone CyPakyr installation. When embedded through `add_subdirectory`, CyPakyr installation defaults to off; use `CYPAKYR_INSTALL=ON` only when arranging the corresponding dependency exports as well.

## Capture a CLI command {#cli}

```sh
build/trace/cypakyr_cli pack Content base.cypak --trace pack.cytrace
build/trace/cypakyr_cli verify base.cypak --trace verify.cytrace
```

Append `.exe` to the program on Windows. The command starts a session only when `--trace` is supplied, closes its measurement scopes, then stops the session. A capture-start failure prints a warning and the command still runs. A build with instrumentation off rejects `--trace` explicitly. Trace-enabled commands without `--trace` create no capture.

The output is CyInsightLib's `.cytrace` format for your trace-reading tools. Keep captures local as appropriate: they contain source locations and can contain diagnostic messages with file paths. `*.cytrace` is excluded from Git by default.

## Let the host application own the session {#host}

CyPakyr libraries neither create sessions nor open trace files. The application links the **same** enabled `CyInsightLib::CyInsightLib` target and controls `cyi::Session`. For an installed instrumented CyPakyr package, `find_package(CyPakyr CONFIG REQUIRED)` also resolves CyInsightLib; the package exposes `CyPakyr_TRACE` to describe its build mode.

```cpp
#include <cypakyr/CyPakyr.h>
#include <CyInsightLib/CyInsight.hpp>
#include <iostream>

int main() {
    cyi::Session session;
    cyi::Config config;
    config.file = "application.cytrace";
    std::string error;
    if (!session.Start(config, error)) std::cerr << error << '\n';
    {
        CYI_SCOPE("Application content");
        auto memory = std::make_shared<cypakyr::MemoryMount>();
        auto added = memory->addFile("hello.txt", "Hello");
        auto vfs = std::make_shared<cypakyr::Vfs>();
        auto mounted = vfs->mount("/", memory, cypakyr::MountPriorities::Base);
        if (added && mounted) {
            cypakyr::AsyncIoQueue io(vfs);
            auto path = cypakyr::VirtualPath::parse("/hello.txt");
            if (path) (void)io.readFileAsync(path.value())->take();
            io.shutdown();
        }
    }
    session.Stop();
}
```

Link this application to `CyPakyr::CyPakyr` and `CyInsightLib::CyInsightLib`. Keep ABI, architecture, build configuration and C/C++ runtime compatible. Deploy one shared runtime file per process when using DLLs/plugins, and keep it available beside the CLI on Windows or through the configured loader paths on Linux/Android. Never embed independent static runtimes in multiple shared modules.

`session.Read()` provides live snapshots; call it from control/overlay code outside measured work. With `background_thread=false`, call `Pump()` explicitly. Close scopes, destroy asset managers and join I/O producers before `Stop()` and before unloading instrumented modules. Never manage a session in `DllMain` or a DLL static destructor. See the [CyInsightLib integration guide](https://github.com/MrMybal/CyInsightLib/blob/main/docs/Integration.md).

## Available measurements {#measurements}

| Area | Measurements |
| --- | --- |
| VFS and mounts | Mount/unmount, resolution, whole/range reads, caller-buffer reads, lists and writes |
| Archives | Open/validate, page/block checks, whole/range/mapped reads, verification, writing and patch construction |
| I/O workers | Submission, execution, callbacks, waits and shutdown; thread name `CyPakyr.IO` |
| I/O metrics | Submitted/completed/failed/cancelled requests, read/written bytes and request latency in ms |
| Assets | Acquisition, completion polling, decoding, finalization, reload, collection and eviction |
| Registry and metadata | Dependency ordering, cycle detection, scanning and metadata encode/decode |
| Diagnostics | I/O failures and watcher overflow markers |

Sites use the `CyPakyr.` prefix. Third-party internals remain outside these measurements, although their execution contributes to the duration of a CyPakyr operation that calls them. Size session buffers for your workload and inspect dropped-event counts before interpreting a capture.
