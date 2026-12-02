<table width="100%">
  <tr>
    <td width="300" align="left" valign="top">
      <a href="Documentation/Documentation.html#/en/overview">Manual (local HTML)</a><br>
      <a href="https://github.com/MrMybal/CyPakyr">Repository</a><br><br>
      <sub>README</sub><br>
      <a href="README.md">English</a> · <a href="README.fr.md">Français</a>
    </td>
    <td width="400" align="center" valign="middle">
      <strong>CyPakyr</strong><br><sub>C++20 · VFS · .cypak · Assets</sub>
    </td>
    <td width="300" align="right" valign="top">
      <p><sub>Library license</sub><br><a href="LICENSE"><strong>MIT</strong></a></p>
      <p><sub>Version</sub><br><a href="VERSION.md"><strong>0.1.0 + development changes</strong></a><br><strong>IN DEVELOPMENT</strong></p>
      <p><a href="https://github.com/MrMybal/CyPakyr/archive/refs/heads/main.zip">Download source</a><br><sub>Windows · Linux · Android backends</sub></p>
    </td>
  </tr>
</table>

<h1 align="center">CyPakyr</h1>

The standalone file and data layer of Cyngine, for C++20 game engines and content tools. Read virtual paths from directories, memory, archives or Android APK assets; schedule streaming I/O and manage typed assets by UUID.

> **IN DEVELOPMENT · Library 0.1.0**
>
> The source includes additional changes after 0.1.0. Read the [version notes and known limits](VERSION.md). The archive format remains v1; the documentation uses the separate CyDoc 0.2.0 reader.

## Working with CyPakyr

Mount base content, DLC, patches, mods and development directories at the same virtual root. Priorities select the visible file; patch tombstones hide deleted content. Build `.cypak` archives with the CLI or `PakWriter`, stream only the byte ranges you need, and supply application-specific asset loaders for textures, meshes or audio.

- **VFS:** portable UTF-8 paths, traversal rejection, concurrent reads and copy-on-write mount tables.
- **Archives:** deterministic output, content deduplication, 4 KiB alignment, mmap/positional reads, block codecs and incremental patches.
- **Integrity:** content checksums and optional page hashes for range reads; XXH64 is a corruption check, not cryptographic authentication.
- **Asynchronous I/O:** four priorities, cancellation, futures/callbacks, whole-file writes and telemetry.
- **Assets:** UUID registry, generational handles, dependencies, memory budgets, LRU eviction and atomic hot-reload with dependency cascades.
- **File changes:** win32, inotify, FSEvents and polling backends, plus a deterministic mock watcher. macOS remains unvalidated.

Enable optional [CyInsightLib tracing](Documentation/Documentation.html#/en/tracing) with `CYPAKYR_TRACE=ON` or `scripts/build.py --trace`. The CLI accepts `--trace capture.cytrace`; library users control their own shared session. Only CyPakyr sources are instrumented. The default build stays independent of this diagnostic runtime.

---

## Installation

Build from source with **CMake 3.24+**, a **C++20 compiler** and **Ninja** for the presets. The default C++ library has no third-party dependency and performs no configure-time downloads. The Python helpers require Python 3.10+; Node.js is needed only to regenerate the manual.

After cloning or extracting the source, open [Documentation/Documentation.html](Documentation/Documentation.html#/en/overview) from your local checkout. Keep its `DocData/` directory alongside it. The English/French reader runs without a server; GitHub's file viewer does not execute this HTML manual.

## Source and build

```sh
git clone https://github.com/MrMybal/CyPakyr.git
cd CyPakyr
```

In a Visual Studio x64 developer shell on Windows:

```sh
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release
ctest --preset windows-msvc-release
cmake --install build/windows-msvc-release --prefix build/install
```

Use `unix-release` on Linux/macOS, with target validation required for macOS. The portable helper can prepare Visual Studio automatically:

```sh
python scripts/build.py --config Release --tests --examples --cli --werror --test-after-build
```

Consume an installed package with its prefix in `CMAKE_PREFIX_PATH`:

```cmake
find_package(CyPakyr 0.1 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE CyPakyr::CyPakyr)
```

Individual targets are `CyPakyr::Vfs`, `CyPakyr::Packer` and `CyPakyr::Assets`. The optional `CYPAKYR_ENABLE_CYFOLD` and `CYPAKYR_ENABLE_CYKIVE` bridges default to `OFF`. See the [integration guide](Documentation/Documentation.html#/en/build), [examples](examples/) and [CMake options](CMakeLists.txt).

---

## License

CyPakyr uses the [MIT license](LICENSE). Copyright © 2026 MrMybal CyberAlien.

| Library · source | License · terms | Use / scope |
| --- | --- | --- |
| CyPakyr C++ library | [MIT](LICENSE) | Core runtime; no required third-party C++ libraries |
| [CyInsightLib 0.1.0](https://github.com/MrMybal/CyInsightLib) | [MIT notice](third_party/licenses/CyInsightLib.txt) | Optional shared diagnostic runtime, only with `CYPAKYR_TRACE=ON` |
| [CyDoc 0.2.0](https://github.com/MrMybal/CyDoc) | [MIT notice](Documentation/DocData/licenses/cydoc.txt) | Documentation generation and bundled offline reader |
| [Marked](https://github.com/markedjs/marked) | [MIT notice](Documentation/DocData/licenses/marked.txt) | Build-time Markdown compilation |
| [PrismJS](https://github.com/PrismJS/prism) | [MIT notice](Documentation/DocData/licenses/prismjs.txt) | Build-time code highlighting |
| [esbuild](https://github.com/evanw/esbuild) | [MIT notice](Documentation/DocData/licenses/esbuild.txt) | Documentation build tool and platform executable |

The documentation toolchain is pinned separately in `.CyDocBuild/`. Preserve the full notices distributed with the reader. CyFold/CyKive are optional external integrations; retain the terms supplied with those packages when enabling them.

## References

- [English manual](Documentation/Documentation.html#/en/overview) · [French manual](Documentation/Documentation.html#/fr/overview)
- [Version notes](VERSION.md) · [Issue tracker](https://github.com/MrMybal/CyPakyr/issues)
- [Source repository](https://github.com/MrMybal/CyPakyr) · [Consumer integration notes](docs/ConsumerHandoff.md)

<details>
<summary><strong>AI Usage</strong></summary>

- [Manual and integration guide for agents](Documentation/DocAI.md)

</details>
