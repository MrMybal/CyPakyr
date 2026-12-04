---
id: quickstart
title: Premier fichier virtuel
description: Monter un fichier en mémoire et le lire à travers le VFS.
section: Manuel
parent: overview
order: 10
sourceRevision: 1
previous: overview
next: build
---

## Préparation {#prepare}

Compilez et installez CyPakyr avec le [guide d'intégration](doc:build#build). Cet exemple ne nécessite ni archive sur disque ni chargeur d'assets personnalisé. Enregistrez-le dans `main.cpp` :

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

## Compiler et lancer {#program}

Créez ce fichier `CMakeLists.txt` à côté du programme :

```cmake
cmake_minimum_required(VERSION 3.24)
project(HelloCyPakyr LANGUAGES CXX)
find_package(CyPakyr 0.2 CONFIG REQUIRED)
add_executable(hello main.cpp)
target_link_libraries(hello PRIVATE CyPakyr::CyPakyr)
```

Configurez avec `-DCMAKE_PREFIX_PATH` pointant vers votre installation de CyPakyr, compilez puis lancez `hello` (`hello.exe` sous Windows). Il affiche `Hello from CyPakyr!`.

## Changer le fournisseur {#next-steps}

Le chemin reste `/game/hello.txt` quand le fournisseur change. Utilisez `LocalDirMount::create("Content")` pour des fichiers séparés ou `PakArchiveMount::open("base.cypak")` pour une archive. Vérifiez le `Result` avant d'appeler `value()`. Les montages de priorité supérieure remplacent certains fichiers ; voir [la résolution des couches](doc:vfs#priorities).
