// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Jalon 0 contracts: XXH64, AssetUuid 128-bit, VirtualPath anti-traversal, multi-mount VFS resolution.
#include "TestHarness.h"

#include <set>
#include <thread>

using namespace cypakyr;
using namespace cypakyr::test;

namespace {

void testXxh64(TestContext& ctx) {
    // Reference vectors of the canonical xxHash 64-bit algorithm.
    CHECK_EQ(xxh64(std::string_view("")), 0xEF46DB3751D8E999ull);
    CHECK_EQ(xxh64(std::string_view("a")), 0xD24EC4F1A98C6E5Bull);
    CHECK_EQ(xxh64(std::string_view("abc")), 0x44BC2CF5AD770999ull);
    const std::string_view nobody = "Nobody inspects the spammish repetition";
    CHECK_EQ(xxh64(nobody), 0xFBCEA83C8A378BF1ull);
    // Seeded path: official xxhsum sanity vector XXH64(empty, seed = PRIME32_1).
    CHECK_EQ(xxh64(nullptr, 0, 2654435761ull), 0xAC75FDA2929B17EFull);
    CHECK(xxh64(nobody, 20141025) != xxh64(nobody));
    CHECK_EQ(xxh64(nullptr, 0), 0xEF46DB3751D8E999ull);

    // Streaming == one-shot for every split point and several sizes.
    std::mt19937 rng(1234);
    for (std::size_t size : {0u, 1u, 3u, 4u, 7u, 8u, 31u, 32u, 33u, 63u, 64u, 100u, 1000u, 4099u}) {
        ByteBuffer data(size);
        for (auto& b : data) {
            b = static_cast<Byte>(rng());
        }
        const std::uint64_t expected = xxh64(data, 77);
        bool allMatch = true;
        for (std::size_t split = 0; split <= size; split += (size / 7) + 1) {
            Xxh64Hasher h(77);
            h.update(data.data(), split);
            h.update(data.data() + split, size - split);
            allMatch = allMatch && h.digest() == expected;
        }
        Xxh64Hasher byteWise(77);
        for (auto b : data) {
            byteWise.update(&b, 1);
        }
        CHECK(allMatch);
        CHECK_EQ(byteWise.digest(), expected);
    }
    // Path hash uses its own seed (different from content hash) and is stable.
    CHECK(pathHash64("/game/a.bin") != xxh64(std::string_view("/game/a.bin")));
    CHECK_EQ(pathHash64("/game/a.bin"), pathHash64("/game/a.bin"));
}

void testUuid(TestContext& ctx) {
    // RFC 4122 v5 reference: uuid5(NAMESPACE_DNS, "python.org").
    const auto v5 = AssetUuid::fromNameV5(AssetUuid::dnsNamespace(), "python.org");
    CHECK_EQ(v5.toString(), std::string("886313e1-3b8a-5372-9b90-0c9aee199e5d"));
    CHECK_EQ(v5.version(), 5);
    CHECK(AssetUuid::fromNameV5(AssetUuid::assetNamespace(), "/game/ship.mesh") ==
          AssetUuid::fromNameV5(AssetUuid::assetNamespace(), "/game/ship.mesh"));
    CHECK(AssetUuid::fromNameV5(AssetUuid::assetNamespace(), "/game/ship.mesh") !=
          AssetUuid::fromNameV5(AssetUuid::assetNamespace(), "/game/ship2.mesh"));

    std::set<AssetUuid> seen;
    bool allV4 = true;
    for (int i = 0; i < 10000; ++i) {
        const auto id = AssetUuid::generateV4();
        allV4 = allV4 && id.version() == 4 && (id.bytes()[8] & 0xC0) == 0x80;
        seen.insert(id);
    }
    CHECK(allV4);
    CHECK_EQ(seen.size(), 10000u);

    const auto id = AssetUuid::generateV4();
    const auto parsed = AssetUuid::parse(id.toString());
    CHECK(parsed.has_value() && *parsed == id);
    const auto braced = AssetUuid::parse("{886313E1-3B8A-5372-9B90-0C9AEE199E5D}");
    CHECK(braced.has_value() && *braced == v5);
    CHECK(!AssetUuid::parse("886313e1-3b8a-5372-9b90-0c9aee199e5").has_value());
    CHECK(!AssetUuid::parse("886313e1_3b8a-5372-9b90-0c9aee199e5d").has_value());
    CHECK(!AssetUuid::parse("886313e1-3b8a-5372-9b90-0c9aee199e5g").has_value());
    CHECK(!AssetUuid::parse("").has_value());
    CHECK(AssetUuid().isNil());
    CHECK(!id.isNil());
    const auto halves = AssetUuid::fromHalves(id.high(), id.low());
    CHECK(halves == id);
    CHECK(std::hash<AssetUuid>{}(id) == std::hash<AssetUuid>{}(*parsed));
    CHECK(AssetUuid::fromHalves(0, 1) < AssetUuid::fromHalves(0, 2));
}

void testVirtualPath(TestContext& ctx) {
    auto ok = [&](std::string_view in, std::string_view expected) {
        auto p = VirtualPath::parse(in);
        ctx.check(p.ok() && p->str() == expected, std::string(in).c_str(), __FILE__, __LINE__);
    };
    auto rejected = [&](std::string_view in, ErrorCode code) {
        auto p = VirtualPath::parse(in);
        ctx.check(!p.ok() && p.code() == code, std::string(in).c_str(), __FILE__, __LINE__);
    };

    ok("/engine/shaders/agx.spv", "/engine/shaders/agx.spv");
    ok("engine/shaders/agx.spv", "/engine/shaders/agx.spv");
    ok("\\engine\\shaders\\agx.spv", "/engine/shaders/agx.spv");
    ok("/game//meshes///ship.cyprisme/", "/game/meshes/ship.cyprisme");
    ok("/./game/./a", "/game/a");
    ok("", "/");
    ok("/", "/");
    ok("/données/éàü/日本.txt", "/données/éàü/日本.txt");
    ok("/a/.hidden", "/a/.hidden");
    ok("/a/..b/c..d", "/a/..b/c..d");

    rejected("/game/../secret", ErrorCode::PathTraversal);
    rejected("../etc/passwd", ErrorCode::PathTraversal);
    rejected("/a/b/..", ErrorCode::PathTraversal);
    rejected("..\\..\\windows", ErrorCode::PathTraversal);
    rejected("/a/./../b", ErrorCode::PathTraversal);
    rejected("C:\\Windows\\system32", ErrorCode::InvalidPath);
    rejected("/a/file.txt:stream", ErrorCode::InvalidPath);
    rejected("file://etc/passwd", ErrorCode::InvalidPath);
    rejected("//server/share/file", ErrorCode::InvalidPath);
    rejected("\\\\?\\C:\\x", ErrorCode::InvalidPath);
    rejected(std::string_view("/a\0b", 4), ErrorCode::InvalidPath);
    rejected("/a/\x01", ErrorCode::InvalidPath);
    rejected("/a/b*", ErrorCode::InvalidPath);
    rejected("/a/b?", ErrorCode::InvalidPath);
    rejected("/a/<b>", ErrorCode::InvalidPath);
    rejected("/a/b|c", ErrorCode::InvalidPath);
    rejected("/a/\"b\"", ErrorCode::InvalidPath);
    rejected("/a/trailingdot.", ErrorCode::InvalidPath);
    rejected("/a/...", ErrorCode::InvalidPath);
    rejected("/a/trailingspace ", ErrorCode::InvalidPath);
    rejected("/a/CON", ErrorCode::InvalidPath);
    rejected("/a/nul.txt", ErrorCode::InvalidPath);
    rejected("/a/com1.tar.gz", ErrorCode::InvalidPath);
    rejected("/a/\xC0\xAE\xC0\xAE/b", ErrorCode::InvalidPath); // overlong-encoded ".."
    rejected("/a/\xE0\x80\xAF", ErrorCode::InvalidPath);       // overlong '/'
    rejected("/a/\xED\xA0\x80", ErrorCode::InvalidPath);       // UTF-16 surrogate
    rejected("/a/\xFF", ErrorCode::InvalidPath);
    rejected("/a/\xC3", ErrorCode::InvalidPath); // truncated sequence
    rejected(std::string(300, 'x'), ErrorCode::InvalidPath);
    rejected(std::string(1100, '/') + "a", ErrorCode::InvalidPath);
    {
        std::string deep;
        for (int i = 0; i < 65; ++i) {
            deep += "/d";
        }
        rejected(deep, ErrorCode::InvalidPath);
    }
    CHECK(VirtualPath::parse("/a/com10").ok());
    CHECK(VirtualPath::parse("/a/console").ok());

    const auto p = VirtualPath::parse("/game/meshes/ship.cyprisme").value();
    CHECK_EQ(p.filename(), std::string_view("ship.cyprisme"));
    CHECK_EQ(p.extension(), std::string_view(".cyprisme"));
    CHECK_EQ(p.parent().str(), std::string("/game/meshes"));
    CHECK_EQ(p.parent().parent().parent().str(), std::string("/"));
    CHECK(VirtualPath().isRoot());
    CHECK(VirtualPath().parent().isRoot());
    CHECK(VirtualPath::parse("/a/.hidden")->extension().empty());

    const auto game = VirtualPath::parse("/game").value();
    CHECK(p.isUnder(game));
    CHECK(p.isUnder(VirtualPath()));
    CHECK(!p.isUnder(VirtualPath::parse("/gam").value()));
    CHECK(!VirtualPath::parse("/gameplay/x")->isUnder(game));
    CHECK_EQ(p.relativeTo(game), std::string_view("meshes/ship.cyprisme"));
    CHECK_EQ(p.relativeTo(VirtualPath()), std::string_view("game/meshes/ship.cyprisme"));
    CHECK(game.relativeTo(game).empty());

    CHECK_EQ(game.join("a/b")->str(), std::string("/game/a/b"));
    CHECK_EQ(VirtualPath().join("x")->str(), std::string("/x"));
    CHECK_EQ(game.join("../x").code(), ErrorCode::PathTraversal);
    CHECK_EQ(game.join("/abs").code(), ErrorCode::InvalidPath);

    CHECK(VirtualPath::validateRelative("a/b/c").ok());
    CHECK(VirtualPath::validateRelative("").ok());
    CHECK(!VirtualPath::validateRelative("/a").ok());
    CHECK(!VirtualPath::validateRelative("a//b").ok());
    CHECK(!VirtualPath::validateRelative("a/./b").ok());
    CHECK(!VirtualPath::validateRelative("a\\b").ok());
    CHECK_EQ(VirtualPath::validateRelative("a/../b").code(), ErrorCode::PathTraversal);
    CHECK_EQ(VirtualPath::normalizeRelative("a\\b\\.\\c").value(), std::string("a/b/c"));
    CHECK(p == VirtualPath::parse("game\\meshes\\ship.cyprisme").value());
    CHECK(std::hash<VirtualPath>{}(p) == static_cast<std::size_t>(pathHash64(p.str())));
}

void testMemoryMountAndPriorities(TestContext& ctx) {
    Vfs vfs;
    auto base = std::make_shared<MemoryMount>(false);
    auto dlc = std::make_shared<MemoryMount>(false);
    auto mods = std::make_shared<MemoryMount>(false);
    auto dev = std::make_shared<MemoryMount>(true);
    CHECK(base->addFile("meshes/ship.bin", "base-ship").ok());
    CHECK(base->addFile("meshes/rock.bin", "base-rock").ok());
    CHECK(base->addFile("textures/sky.tex", "base-sky").ok());
    CHECK(dlc->addFile("meshes/ship.bin", "dlc-ship").ok());
    CHECK(dlc->addFile("meshes/dlc_only.bin", "dlc-only").ok());
    CHECK(mods->addFile("textures/sky.tex", "mod-sky").ok());
    CHECK(base->addFile("../escape", "x").code() == ErrorCode::PathTraversal);
    CHECK(base->addFile("", "x").code() == ErrorCode::InvalidPath);

    const auto baseId = vfs.mount("/game", base, MountPriorities::Base, "base").value();
    const auto dlcId = vfs.mount("/game", dlc, MountPriorities::Dlc, "dlc").value();
    const auto modId = vfs.mount("/game", mods, MountPriorities::Mod, "mods").value();
    CHECK(baseId != dlcId && dlcId != modId);
    CHECK_EQ(vfs.mounts().size(), 3u);
    CHECK_EQ(vfs.mounts().front().name, std::string("mods"));

    CHECK_EQ(toString(vfs.readAll("/game/meshes/ship.bin").value()), std::string("dlc-ship"));
    CHECK_EQ(toString(vfs.readAll("/game/meshes/rock.bin").value()), std::string("base-rock"));
    CHECK_EQ(toString(vfs.readAll("/game/textures/sky.tex").value()), std::string("mod-sky"));
    CHECK_EQ(vfs.resolve("/game/meshes/ship.bin")->mountId, dlcId);
    CHECK_EQ(vfs.providers(VirtualPath::parse("/game/meshes/ship.bin").value()).size(), 2u);
    CHECK_EQ(vfs.readAll("/game/missing.bin").code(), ErrorCode::NotFound);
    CHECK_EQ(vfs.readAll("/game/../game/meshes/ship.bin").code(), ErrorCode::PathTraversal);
    CHECK_EQ(vfs.readAll("/game/meshes").code(), ErrorCode::NotFound);

    // Dev-local mount (priority 1000) wins over everything, even mounted first.
    const auto devId = vfs.mount("/game", dev, MountPriorities::DevLocal, "dev").value();
    CHECK(vfs.write(VirtualPath::parse("/game/meshes/rock.bin").value(), toBytes("dev-rock")).ok());
    CHECK_EQ(toString(vfs.readAll("/game/meshes/rock.bin").value()), std::string("dev-rock"));
    CHECK(vfs.unmount(devId).ok());
    CHECK_EQ(toString(vfs.readAll("/game/meshes/rock.bin").value()), std::string("base-rock"));
    CHECK_EQ(vfs.unmount(devId).code(), ErrorCode::NotFound);

    // Same priority: most recent mount wins.
    auto hotfix = std::make_shared<MemoryMount>(false);
    CHECK(hotfix->addFile("meshes/ship.bin", "hotfix-ship").ok());
    const auto hotfixId = vfs.mount("/game", hotfix, MountPriorities::Dlc, "hotfix").value();
    CHECK_EQ(toString(vfs.readAll("/game/meshes/ship.bin").value()), std::string("hotfix-ship"));
    CHECK(vfs.unmount(hotfixId).ok());

    // Merged listing.
    auto listing = vfs.list("/game/meshes").value();
    CHECK_EQ(listing.size(), 3u);
    CHECK(listing.size() == 3u && listing[0].name == "dlc_only.bin" && listing[1].name == "rock.bin" &&
          listing[2].name == "ship.bin");
    auto root = vfs.list("/").value();
    CHECK(root.size() == 1u && root[0].name == "game" && root[0].isDirectory);
    auto gameDir = vfs.list("/game").value();
    CHECK(gameDir.size() == 2u && gameDir[0].name == "meshes" && gameDir[0].isDirectory);
    CHECK(vfs.stat("/game/meshes")->isDirectory);
    CHECK(vfs.stat("/")->isDirectory);
    CHECK_EQ(vfs.stat("/game/meshes/ship.bin")->size, 8u);
    CHECK_EQ(vfs.list("/nope").code(), ErrorCode::NotFound);

    // Ranges.
    CHECK_EQ(toString(vfs.readRange("/game/meshes/rock.bin", ByteRange{5, 4}).value()), std::string("rock"));
    CHECK_EQ(vfs.readRange("/game/meshes/rock.bin", ByteRange{5, 5}).code(), ErrorCode::InvalidArgument);
    CHECK_EQ(vfs.readRange("/game/meshes/rock.bin", ByteRange{~0ull, 2}).code(), ErrorCode::InvalidArgument);
    CHECK(vfs.readRange("/game/meshes/rock.bin", ByteRange{9, 0})->empty());
    ByteBuffer dst(4);
    CHECK_EQ(vfs.readInto(VirtualPath::parse("/game/meshes/rock.bin").value(), 0, dst).value(), 4u);
    CHECK_EQ(toString(dst), std::string("base"));

    // Read-only write is refused, nested mount points work.
    CHECK_EQ(vfs.write(VirtualPath::parse("/game/x").value(), toBytes("x")).code(), ErrorCode::Unsupported);
    auto engine = std::make_shared<MemoryMount>(false);
    CHECK(engine->addFile("agx.spv", "spirv").ok());
    CHECK(vfs.mount("/engine/shaders", engine, MountPriorities::Base).ok());
    CHECK_EQ(toString(vfs.readAll("/engine/shaders/agx.spv").value()), std::string("spirv"));
    auto rootAfter = vfs.list("/").value();
    CHECK(rootAfter.size() == 2u && rootAfter[0].name == "engine");
    CHECK(vfs.stat("/engine")->isDirectory);

    // Allocation guard.
    Vfs small(VfsConfig{4});
    CHECK(small.mount("/", base, 0).ok());
    CHECK_EQ(small.readAll("/meshes/ship.bin").code(), ErrorCode::LimitExceeded);
    CHECK(vfs.generation() > 0);
    CHECK_EQ(vfs.mount("/game/../x", base, 0).code(), ErrorCode::PathTraversal);
    CHECK_EQ(vfs.mount("/x", nullptr, 0).code(), ErrorCode::InvalidArgument);
}

void testLocalDirMount(TestContext& ctx) {
    TempDir tmp("contracts_local");
    tmp.writeFile("root/shaders/agx.spv", "spirv-agx");
    tmp.writeFile("root/readme.txt", "hello");
    tmp.writeFile("secret.txt", "TOP SECRET");

    CHECK_EQ(LocalDirMount::create(tmp.path() / "nope").code(), ErrorCode::NotFound);
    auto mount = LocalDirMount::create(tmp.path() / "root", LocalDirMount::Options{true, false}).value();
    Vfs vfs;
    CHECK(vfs.mount("/", mount, MountPriorities::DevLocal, "dev").ok());
    CHECK_EQ(toString(vfs.readAll("/shaders/agx.spv").value()), std::string("spirv-agx"));
    CHECK_EQ(toString(vfs.readRange("/shaders/agx.spv", ByteRange{6, 3}).value()), std::string("agx"));
    CHECK_EQ(vfs.readAll("/../secret.txt").code(), ErrorCode::PathTraversal);
    CHECK_EQ(mount->readAll("../secret.txt", 1u << 20).code(), ErrorCode::PathTraversal);
    CHECK_EQ(mount->readAll("shaders/../../secret.txt", 1u << 20).code(), ErrorCode::PathTraversal);
    CHECK(!mount->readAll("..\\secret.txt", 1u << 20).ok());
    CHECK(!mount->stat("/secret.txt").ok());
    CHECK(!mount->readAll("C:/Windows/win.ini", 1u << 20).ok());
    CHECK_EQ(vfs.stat("/shaders/agx.spv")->size, 9u);
    CHECK(vfs.stat("/shaders/agx.spv")->modifiedTicks != 0);
    CHECK(vfs.stat("/shaders")->isDirectory);

    auto listing = vfs.list("/").value();
    CHECK(listing.size() == 2u && listing[0].name == "readme.txt" && listing[1].name == "shaders");

    CHECK(vfs.write(VirtualPath::parse("/new/dir/file.bin").value(), toBytes("written")).ok());
    CHECK_EQ(toString(vfs.readAll("/new/dir/file.bin").value()), std::string("written"));
    CHECK(std::filesystem::exists(tmp.path() / "root" / "new" / "dir" / "file.bin"));

    // Native <-> virtual mapping (used by hot-reload).
    const auto native = vfs.nativePath(VirtualPath::parse("/shaders/agx.spv").value());
    CHECK(native.has_value());
    const auto back = vfs.virtualPathsFromNative(tmp.path() / "root" / "shaders" / "agx.spv");
    CHECK(back.size() == 1u && back[0].str() == "/shaders/agx.spv");
    CHECK(vfs.virtualPathsFromNative(tmp.path() / "secret.txt").empty());

    // Symlink escaping the root is refused (skipped when the OS denies symlink creation).
    std::error_code ec;
    std::filesystem::create_symlink(tmp.path() / "secret.txt", tmp.path() / "root" / "link.txt", ec);
    if (!ec) {
        CHECK_EQ(vfs.readAll("/link.txt").code(), ErrorCode::NotFound);
        CHECK_EQ(mount->readAll("link.txt", 1u << 20).code(), ErrorCode::PathTraversal);
        auto permissive =
            LocalDirMount::create(tmp.path() / "root", LocalDirMount::Options{false, true}).value();
        CHECK_EQ(toString(permissive->readAll("link.txt", 1u << 20).value()), std::string("TOP SECRET"));
    } else {
        std::cout << "  (symlink test skipped: " << ec.message() << ")\n";
    }

    // Dev-local overrides a base archive-like memory mount.
    auto base = std::make_shared<MemoryMount>(false);
    CHECK(base->addFile("readme.txt", "base-readme").ok());
    CHECK(base->addFile("base_only.txt", "base-only").ok());
    CHECK(vfs.mount("/", base, MountPriorities::Base, "base").ok());
    CHECK_EQ(toString(vfs.readAll("/readme.txt").value()), std::string("hello"));
    CHECK_EQ(toString(vfs.readAll("/base_only.txt").value()), std::string("base-only"));
}

void testConcurrentMountAndRead(TestContext& ctx) {
    Vfs vfs;
    auto base = std::make_shared<MemoryMount>(false);
    CHECK(base->addFile("a.bin", "AAAA").ok());
    CHECK(vfs.mount("/", base, 0).ok());
    std::atomic<bool> stop{false};
    std::atomic<int> bad{0};
    std::vector<std::thread> readers;
    for (int t = 0; t < 4; ++t) {
        readers.emplace_back([&] {
            while (!stop.load()) {
                auto r = vfs.readAll("/a.bin");
                if (!r || (toString(*r) != "AAAA" && toString(*r) != "BBBB")) {
                    bad.fetch_add(1);
                }
            }
        });
    }
    for (int i = 0; i < 300; ++i) {
        auto overlay = std::make_shared<MemoryMount>(false);
        (void)overlay->addFile("a.bin", "BBBB");
        auto id = vfs.mount("/", overlay, 100);
        if (id) {
            (void)vfs.unmount(*id);
        }
    }
    stop = true;
    for (auto& t : readers) {
        t.join();
    }
    CHECK_EQ(bad.load(), 0);
}

} // namespace

int main() {
    TestContext ctx;
    testXxh64(ctx);
    testUuid(ctx);
    testVirtualPath(ctx);
    testMemoryMountAndPriorities(ctx);
    testLocalDirMount(ctx);
    testConcurrentMountAndRead(ctx);
    return ctx.summary("Contracts");
}
