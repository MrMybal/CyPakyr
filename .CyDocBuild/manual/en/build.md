---
id: build
title: Build and integration
description: Compile the C++20 library and consume its installed CMake targets.
section: Manual
parent: overview
order: 20
revision: 3
previous: quickstart
next: tracing
---

## Requirements {#requirements}

Use CMake 3.24+, a C++20 compiler and Ninja for the supplied presets. On Windows, run presets in a Visual Studio x64 developer shell. The Python helpers can find Visual Studio 2022 and prepare its environment; they require Python 3.10+. The default build needs no third-party C++ package and downloads nothing during configuration.

## Build and install {#build}

```sh
git clone https://github.com/MrMybal/CyPakyr.git
cd CyPakyr
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release
ctest --preset windows-msvc-release
cmake --install build/windows-msvc-release --prefix build/install
```

On Linux/macOS, substitute `unix-release`. Platform backends still need validation on the target. Alternatively, use the helper:

```sh
python scripts/build.py --config Release --tests --examples --cli --werror --test-after-build --install-prefix build/install
```

Installation includes headers, libraries, CMake files and the generated `Documentation/` folder when present. Debug libraries have a `d` suffix; match the application's configuration to the library.

## Consume the package {#consume}

```cmake
find_package(CyPakyr 0.2 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE CyPakyr::CyPakyr)
```

Pass the installation prefix through `CMAKE_PREFIX_PATH`. To link fewer modules, use `CyPakyr::Vfs`, `CyPakyr::Packer` and/or `CyPakyr::Assets` instead. Include `<cypakyr/CyPakyr.h>` or individual public headers.

## Options and bridges {#options}

| CMake option | Purpose |
| --- | --- |
| `CYPAKYR_TRACE` | Optional [CyInsightLib instrumentation](doc:tracing), default OFF |
| `CYPAKYR_BUILD_CLI` / `CYPAKYR_BUILD_EXAMPLES` | Build the CLI / three examples |
| `CYPAKYR_BUILD_TESTS` / `CYPAKYR_BUILD_MEASUREMENTS` | Regression suites / performance measurements |
| `CYPAKYR_WARNINGS_AS_ERRORS` | Treat compiler warnings as errors |
| `CYPAKYR_SANITIZE_ADDRESS` / `CYPAKYR_SANITIZE_THREAD` | Supported compiler's sanitizer configuration |
| `CYPAKYR_ENABLE_CYFOLD` | Optional CyFold compression bridge |
| `CYPAKYR_ENABLE_CYKIVE` | Optional CyKive binary metadata bridge |
| `CYPAKYR_CYNGINE_STRICT` / `CYPAKYR_CYNGINE_TIER` | Cyngine's compiler options / one of its build tiers (`Debug`, `Development`, `Test`, `Shipping`); Clang only |

`python scripts/validate_cyngine.py` builds CySokl, CySkalyr, CyKive, CyFold and CyPakyr with the Cyngine engine's pinned Clang toolchain in all four tiers and runs every suite (`--wsl` adds Linux, `--cyinsight-source` enables tracing). It needs a prepared CyngineCore checkout next to CyPakyr.

Both bridges default to `OFF`. Enable them only when their CMake packages are available; provide installation prefixes through `CMAKE_PREFIX_PATH`. Without it, CMake looks in the official prefix of the sibling checkouts (`../CyKive`, `../CyFold`, and `../CySkalyr`, `../CySokl` for CyKive's package) that matches the platform: `build/install` on Windows, `build/install-linux` on Linux, `build/install-android-<abi>` on Android. They are independent of CyDoc and the manual reader.

For Android, run `python scripts/build_android.py --help` for NDK, ABI and API-level arguments. `AndroidApkMount` uses the application's `AAssetManager`. Keep `.cypak` assets uncompressed in the APK for direct file-descriptor reads; otherwise the asset stream fallback is used.
