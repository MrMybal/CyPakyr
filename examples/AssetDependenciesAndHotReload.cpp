// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Example: a material depending on two textures, loaded by UUID, then hot-reloaded live when a texture file is
// saved on disk (native FileWatcher of the host OS).
#include "cypakyr/CyPakyr.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

using namespace cypakyr;
using namespace std::chrono_literals;

struct Texture {
    std::string pixels;
};

class TextureLoader final : public IAssetLoader<Texture> {
public:
    std::string_view typeName() const noexcept override { return "texture"; }
    Result<std::shared_ptr<Texture>> decodeOnWorker(const AssetLoadContext& ctx) override {
        auto t = std::make_shared<Texture>();
        t->pixels.assign(reinterpret_cast<const char*>(ctx.bytes.data()), ctx.bytes.size());
        return t;
    }
};

struct Material {
    std::shared_ptr<const Texture> albedo;
    std::shared_ptr<const Texture> normal;
};

class MaterialLoader final : public IAssetLoader<Material> {
public:
    std::string_view typeName() const noexcept override { return "material"; }
    Result<std::shared_ptr<Material>> decodeOnWorker(const AssetLoadContext&) override {
        return std::make_shared<Material>();
    }
    Status finalizeOnMain(Material& m, const AssetLoadContext& ctx) override {
        m.albedo = ctx.dependency<Texture>(ctx.record.dependencies.at(0));
        m.normal = ctx.dependency<Texture>(ctx.record.dependencies.at(1));
        return Status::success();
    }
};

static void writeFile(const std::filesystem::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }

int main() {
    const auto dir = std::filesystem::temp_directory_path() / "cypakyr_example_assets";
    std::filesystem::create_directories(dir);
    writeFile(dir / "albedo.tex", "albedo v1");
    writeFile(dir / "normal.tex", "normal v1");
    writeFile(dir / "hull.mat", "material");

    auto vfs = std::make_shared<Vfs>();
    (void)vfs->mount("/game", LocalDirMount::create(dir).value(), MountPriorities::DevLocal, "dev");
    auto io = std::make_shared<AsyncIoQueue>(vfs);
    auto registry = std::make_shared<AssetRegistry>();
    auto uuidOf = [](std::string_view p) { return AssetUuid::fromNameV5(AssetUuid::assetNamespace(), p); };
    auto add = [&](const char* path, const char* type, std::vector<AssetUuid> deps) {
        AssetRecord r;
        r.path = VirtualPath::parse(path).value();
        r.uuid = uuidOf(path);
        r.type = type;
        r.dependencies = std::move(deps);
        (void)registry->add(r);
        return r.uuid;
    };
    const auto albedo = add("/game/albedo.tex", "texture", {});
    const auto normal = add("/game/normal.tex", "texture", {});
    const auto hull = add("/game/hull.mat", "material", {albedo, normal});

    AssetManager assets(vfs, io, registry);
    (void)assets.registerLoader<Texture>(std::make_shared<TextureLoader>());
    (void)assets.registerLoader<Material>(std::make_shared<MaterialLoader>());
    auto watcher = std::shared_ptr<IFileWatcher>(createFileWatcher());
    (void)watcher->watch(dir);
    assets.enableHotReload(watcher);
    assets.onAssetReloaded([](const AssetUuid& id, const Status& st) {
        std::cout << "reloaded " << id.toString() << " -> " << st.toString() << "\n";
    });

    auto material = assets.loadBlocking<Material>(hull).value();
    auto albedoHandle = assets.find<Texture>(albedo);
    std::cout << "material ready, albedo='" << material.get()->albedo->pixels << "' (backend "
              << watcher->backendName() << ")\n";

    writeFile(dir / "albedo.tex", "albedo v2 (saved from the editor)");
    for (int frame = 0; frame < 300 && albedoHandle.version() == 0; ++frame) {
        assets.pollCompleted(2ms); // once per frame
        std::this_thread::sleep_for(10ms);
    }
    std::cout << "albedo handle now '" << albedoHandle.get()->pixels << "' version " << albedoHandle.version() << "\n";
    const bool ok = albedoHandle.version() >= 1;
    material.reset();
    albedoHandle.reset();
    watcher->unwatchAll();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    return ok ? 0 : 1;
}
