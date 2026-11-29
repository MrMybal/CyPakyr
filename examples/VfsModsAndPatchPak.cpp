// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Example: base game pak + incremental patch pak (with a tombstone) + user mod + dev-local override.
#include "cypakyr/CyPakyr.h"

#include <filesystem>
#include <iostream>

using namespace cypakyr;

static ByteBuffer bytes(std::string_view s) { return ByteBuffer(s.begin(), s.end()); }

int main() {
    const auto dir = std::filesystem::temp_directory_path() / "cypakyr_example_mods";
    std::filesystem::create_directories(dir / "dev" / "meshes");

    // 1. Ship v1.0: base.cypak (deterministic, 4 KB aligned, deduplicated).
    PakWriter base;
    (void)base.addFile("meshes/ship.bin", bytes("ship v1.0"));
    (void)base.addFile("meshes/legacy.bin", bytes("legacy mesh"));
    (void)base.addFile("textures/sky.tex", bytes("sky"));
    if (auto st = base.writeToFile(dir / "base.cypak"); !st) {
        std::cerr << st.status().toString() << "\n";
        return 1;
    }
    auto baseReader = PakReader::open(dir / "base.cypak").value();

    // 2. Ship v1.2 as an incremental patch: only changed files + tombstones for removed ones.
    PakWriter patch;
    (void)patch.addFile("meshes/ship.bin", bytes("ship v1.2"));
    (void)patch.addFile("textures/sky.tex", bytes("sky"));
    (void)patch.addFile("meshes/comet.bin", bytes("new comet"));
    auto summary = patch.makePatchAgainst(*baseReader).value();
    (void)patch.writeToFile(dir / "patch_1_2.cypak");
    std::cout << "patch: +" << summary.added.size() << " ~" << summary.modified.size() << " -"
              << summary.removed.size() << " (=" << summary.unchanged << " unchanged dropped)\n";

    // 3. Mount everything with priorities: Base 0 < Patch 100 < Mods 200 < DevLocal 1000.
    Vfs vfs;
    (void)vfs.mount("/game", std::make_shared<PakArchiveMount>(baseReader), MountPriorities::Base, "base");
    (void)vfs.mount("/game", PakArchiveMount::open(dir / "patch_1_2.cypak").value(), MountPriorities::Patch, "patch");
    auto mod = std::make_shared<MemoryMount>(false);
    (void)mod->addFile("textures/sky.tex", "modded purple sky");
    (void)vfs.mount("/game", mod, MountPriorities::Mod, "mod");
    (void)LocalDirMount::create(dir / "dev").value()->write("meshes/ship.bin", bytes("ship WIP in editor"));
    (void)vfs.mount("/game", LocalDirMount::create(dir / "dev").value(), MountPriorities::DevLocal, "dev");

    for (const char* p : {"/game/meshes/ship.bin", "/game/meshes/comet.bin", "/game/meshes/legacy.bin",
                          "/game/textures/sky.tex", "/game/../secret"}) {
        auto data = vfs.readAll(p);
        std::cout << p << " -> ";
        if (data) {
            std::cout << "\"" << std::string(data->begin(), data->end()) << "\" from "
                      << vfs.resolve(p)->mount->kind() << "\n";
        } else {
            std::cout << data.status().toString() << "\n";
        }
    }
    std::cout << "listing /game/meshes:";
    for (const auto& e : vfs.list("/game/meshes").value()) {
        std::cout << " " << e.name;
    }
    std::cout << "\n";
    std::filesystem::remove_all(dir);
    return 0;
}
