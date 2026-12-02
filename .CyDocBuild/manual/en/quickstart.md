---
id: quickstart
title: First virtual file
description: Mount an in-memory file and read it through the VFS.
section: Manual
parent: overview
order: 10
revision: 1
previous: overview
next: build
---

## Prepare {#prepare}

Build and install CyPakyr with the [integration guide](doc:build#build). This example needs neither a disk archive nor a custom asset loader. Save it as `main.cpp`:

```cpp
#include <cypakyr/CyPakyr.h>
#include <iostream>
#include <memory>
#include <string>

int main() {
    using namespace cypakyr;
    auto memory = std::make_shared<MemoryMount>();
    auto added = memory->addFile("hello.txt", "Hello from CyPakyr!");
    if (!added) { std::cerr << added.toString(); return 1; }
    Vfs vfs;
    auto mounted = vfs.mount("/game", memory, MountPriorities::Base);
    if (!mounted) { std::cerr << mounted.status().toString(); return 1; }
    auto bytes = vfs.readAll("/game/hello.txt");
    if (!bytes) { std::cerr << bytes.status().toString(); return 1; }
    std::cout << std::string(bytes->begin(), bytes->end()) << '\n';
}
```

## Compile and run {#program}

Create this `CMakeLists.txt` beside the program:

```cmake
cmake_minimum_required(VERSION 3.24)
project(HelloCyPakyr LANGUAGES CXX)
find_package(CyPakyr 0.1 CONFIG REQUIRED)
add_executable(hello main.cpp)
target_link_libraries(hello PRIVATE CyPakyr::CyPakyr)
```

Configure with `-DCMAKE_PREFIX_PATH` pointing to your CyPakyr installation, build, then run `hello` (`hello.exe` on Windows). It prints `Hello from CyPakyr!`.

## Change the provider {#next-steps}

The path stays `/game/hello.txt` when the provider changes. Use `LocalDirMount::create("Content")` for loose files or `PakArchiveMount::open("base.cypak")` for an archive. Check the returned `Result` before calling `value()`. Higher-priority mounts override selected files; see [overlay resolution](doc:vfs#priorities).
