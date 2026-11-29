// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Jalon 1: .cypak determinism, deduplication, 4 KB alignment, ReadRange, block codecs, patch paks + tombstones,
// VFS overlay of Base / DLC / Patch / Mods / Dev-local.
#include "TestCodecs.h"
#include "TestHarness.h"

#include <cstring>

using namespace cypakyr;
using namespace cypakyr::test;

namespace {

ByteBuffer pattern(std::size_t size, std::uint32_t seed) {
    ByteBuffer b(size);
    std::uint32_t x = seed * 2654435761u + 1;
    for (auto& v : b) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        v = static_cast<Byte>(x);
    }
    return b;
}

ByteBuffer runs(std::size_t size) {
    ByteBuffer b(size);
    for (std::size_t i = 0; i < size; ++i) {
        b[i] = static_cast<Byte>((i / 300) % 7);
    }
    return b;
}

ByteBuffer build(PakWriter& w) {
    ByteBuffer out;
    auto st = w.writeToMemory(out);
    if (!st) {
        std::cerr << "write failed: " << st.status().toString() << "\n";
    }
    return out;
}

void testDeterminismAndHeader(TestContext& ctx) {
    PakWriter a;
    CHECK(a.addFile("textures/sky.cytex", pattern(10000, 1)).ok());
    CHECK(a.addFile("meshes/ship.cyprisme", pattern(5000, 2)).ok());
    CHECK(a.addFile("audio/theme.cyphon", pattern(70000, 3)).ok());
    CHECK(a.addFile("empty.txt", ByteBuffer{}).ok());
    CHECK(a.addFile("Zeta/upper.bin", pattern(10, 4)).ok());
    PakWriter b; // reverse insertion order, Windows separators
    CHECK(b.addFile("Zeta\\upper.bin", pattern(10, 4)).ok());
    CHECK(b.addFile("empty.txt", ByteBuffer{}).ok());
    CHECK(b.addFile("audio/theme.cyphon", pattern(70000, 3)).ok());
    CHECK(b.addFile("./meshes//ship.cyprisme", pattern(5000, 2)).ok());
    CHECK(b.addFile("textures/sky.cytex", pattern(10000, 1)).ok());
    const ByteBuffer pa = build(a);
    const ByteBuffer pb = build(b);
    CHECK(!pa.empty());
    CHECK(pa == pb); // bit-for-bit deterministic
    CHECK(build(a) == pa);
    CHECK(std::memcmp(pa.data(), "CYPAKYR\x01", 8) == 0);

    TempDir tmp("pak_det");
    CHECK(a.writeToFile(tmp.path() / "a.cypak").ok());
    auto fromFile = openFileByteSource(tmp.path() / "a.cypak", false).value();
    ByteBuffer fileBytes(static_cast<std::size_t>(fromFile->size()));
    CHECK(readExact(*fromFile, 0, fileBytes).ok());
    CHECK(fileBytes == pa);
    CHECK(!std::filesystem::exists(tmp.path() / "a.cypak.tmp"));

    auto reader = PakReader::openMemory(pa).value();
    CHECK_EQ(reader->entryCount(), 5u);
    CHECK(!reader->isPatch());
    CHECK_EQ(reader->header().dataAlignment, 4096u);
    // Canonical byte-wise order: uppercase 'Z' (0x5A) sorts before lowercase.
    CHECK_EQ(reader->entry(0).path, std::string_view("Zeta/upper.bin"));
    CHECK_EQ(reader->entry(1).path, std::string_view("audio/theme.cyphon"));
    CHECK_EQ(reader->entry(4).path, std::string_view("textures/sky.cytex"));
    for (const auto& e : reader->entries()) {
        CHECK(e.storedSize == 0 || e.dataOffset % 4096 == 0);
        CHECK_EQ(e.pathHash, pathHash64(e.path));
    }
    CHECK_EQ(reader->readAll(*reader->find("audio/theme.cyphon")).value(), pattern(70000, 3));
    CHECK(reader->readAll(*reader->find("empty.txt"))->empty());
    CHECK(reader->verifyAll().ok());
    CHECK(!reader->find("audio").has_value());
    CHECK(reader->isDirectory("audio"));
    CHECK(!reader->isDirectory("aud"));

    // Custom alignment.
    PakWriteOptions o512;
    o512.dataAlignment = 512;
    PakWriter c(o512);
    CHECK(c.addFile("a", pattern(1000, 5)).ok());
    CHECK(c.addFile("b", pattern(1000, 6)).ok());
    auto rc = PakReader::openMemory(build(c)).value();
    CHECK_EQ(rc->header().dataAlignment, 512u);
    CHECK(rc->entry(0).dataOffset % 512 == 0 && rc->entry(1).dataOffset % 512 == 0);
    CHECK(rc->entry(1).dataOffset - rc->entry(0).dataOffset == 1024u);

    PakWriteOptions bad;
    bad.dataAlignment = 3000;
    PakWriter d(bad);
    ByteBuffer ignored;
    CHECK_EQ(d.writeToMemory(ignored).code(), ErrorCode::InvalidArgument);
    CHECK_EQ(a.addFile("../evil", ByteBuffer{1}).code(), ErrorCode::PathTraversal);
    CHECK_EQ(a.addFile("", ByteBuffer{1}).code(), ErrorCode::InvalidPath);
}

void testDeduplication(TestContext& ctx) {
    const ByteBuffer shared = pattern(20000, 42);
    PakWriter w;
    for (int i = 0; i < 50; ++i) {
        CHECK(w.addFile("scenes/scene" + std::to_string(i) + "/shared.bin", shared).ok());
    }
    CHECK(w.addFile("unique.bin", pattern(20000, 43)).ok());
    ByteBuffer bytes;
    auto stats = w.writeToMemory(bytes).value();
    CHECK_EQ(stats.uniqueBlobCount, 2u);
    CHECK_EQ(stats.dedupedEntryCount, 49u);
    CHECK_EQ(stats.bytesSavedByDedup, 49u * 20000u);
    CHECK(bytes.size() < 3u * 24576u + 8192u);

    auto reader = PakReader::openMemory(bytes).value();
    const auto first = reader->entry(*reader->find("scenes/scene0/shared.bin")).dataOffset;
    bool allSame = true;
    for (int i = 0; i < 50; ++i) {
        const auto idx = reader->find("scenes/scene" + std::to_string(i) + "/shared.bin");
        allSame = allSame && idx && reader->entry(*idx).dataOffset == first;
    }
    CHECK(allSame);
    CHECK(reader->entry(*reader->find("unique.bin")).dataOffset != first);
    CHECK_EQ(reader->readAll(*reader->find("scenes/scene31/shared.bin")).value(), shared);
    CHECK(reader->verifyAll().ok());

    PakWriteOptions noDedup;
    noDedup.deduplicate = false;
    PakWriter w2(noDedup);
    CHECK(w2.addFile("a.bin", shared).ok());
    CHECK(w2.addFile("b.bin", shared).ok());
    auto r2 = PakReader::openMemory(build(w2)).value();
    CHECK(r2->entry(0).dataOffset != r2->entry(1).dataOffset);

    // Same hash bucket but different codec => not merged; same codec => merged.
    PakWriteOptions opts;
    opts.compressors = makeTestRegistry();
    PakWriter w3(opts);
    CHECK(w3.addFile("raw.bin", runs(9000)).ok());
    CHECK(w3.addFile("rle1.bin", runs(9000), RleTestCompressor::kId).ok());
    CHECK(w3.addFile("rle2.bin", runs(9000), RleTestCompressor::kId).ok());
    ByteBuffer b3;
    auto s3 = w3.writeToMemory(b3).value();
    CHECK_EQ(s3.uniqueBlobCount, 2u);
    PakOpenOptions ro;
    ro.compressors = opts.compressors;
    auto r3 = PakReader::openMemory(b3, ro).value();
    CHECK(r3->entry(*r3->find("rle1.bin")).dataOffset == r3->entry(*r3->find("rle2.bin")).dataOffset);
    CHECK(r3->verifyAll().ok());
}

void testReadRangeAndMmap(TestContext& ctx) {
    const ByteBuffer big = pattern(3 * 4096 * 4 + 123, 7);
    PakWriter w;
    CHECK(w.addFile("textures/terrain.cytex", big).ok());
    CHECK(w.addFile("small.bin", pattern(10, 8)).ok());
    TempDir tmp("pak_range");
    const auto path = tmp.path() / "range.cypak";
    CHECK(w.writeToFile(path).ok());

    for (bool mapped : {true, false}) {
        PakOpenOptions o;
        o.memoryMap = mapped;
        auto r = PakReader::open(path, o).value();
        CHECK_EQ(r->isMemoryMapped(), mapped);
        const std::size_t idx = *r->find("textures/terrain.cytex");
        // 4 KB-aligned "mip/tile" reads.
        for (std::uint64_t page = 0; page < 12; ++page) {
            ByteBuffer dst(4096);
            CHECK_EQ(r->readRange(idx, page * 4096, dst).value(), 4096u);
            CHECK(std::memcmp(dst.data(), big.data() + page * 4096, 4096) == 0);
        }
        // Unaligned, tail and out-of-range reads.
        ByteBuffer dst(1000);
        CHECK_EQ(r->readRange(idx, 777, dst).value(), 1000u);
        CHECK(std::memcmp(dst.data(), big.data() + 777, 1000) == 0);
        CHECK_EQ(r->readRange(idx, big.size() - 10, dst).value(), 10u);
        CHECK_EQ(r->readRange(idx, big.size(), dst).value(), 0u);
        CHECK_EQ(r->readRange(idx, big.size() + 1, dst).code(), ErrorCode::InvalidArgument);
        CHECK_EQ(r->readRange(999, 0, dst).code(), ErrorCode::InvalidArgument);
        auto view = r->mappedView(idx);
        if (mapped) {
            CHECK(view.ok() && view->size() == big.size() && std::memcmp(view->data(), big.data(), big.size()) == 0);
            CHECK(view.ok() && reinterpret_cast<std::uintptr_t>(view->data()) % 4096 == 0);
        } else {
            CHECK_EQ(view.code(), ErrorCode::Unsupported);
        }
        CHECK_EQ(r->readAll(idx, 100).code(), ErrorCode::LimitExceeded);
    }

    // Through the VFS.
    Vfs vfs;
    CHECK(vfs.mount("/game", PakArchiveMount::open(path).value(), MountPriorities::Base, "base").ok());
    auto range = vfs.readRange("/game/textures/terrain.cytex", ByteRange{8192, 4096}).value();
    CHECK(std::memcmp(range.data(), big.data() + 8192, 4096) == 0);
    CHECK_EQ(vfs.stat("/game/textures/terrain.cytex")->size, big.size());
    CHECK(vfs.stat("/game/textures")->isDirectory);
    CHECK_EQ(vfs.readRange("/game/textures/terrain.cytex", ByteRange{big.size() - 1, 2}).code(),
             ErrorCode::InvalidArgument);
}

void testBlockCompression(TestContext& ctx) {
    PakWriteOptions opts;
    opts.compressors = makeTestRegistry();
    opts.defaultCompressorId = RleTestCompressor::kId;
    opts.blockSize = 4096;
    const ByteBuffer compressible = runs(50000);
    const ByteBuffer noisy = pattern(10000, 9); // RLE expands it: stored raw block by block
    ByteBuffer mixed = runs(8192);
    const ByteBuffer noise2 = pattern(4096, 10);
    mixed.insert(mixed.end(), noise2.begin(), noise2.end());
    PakWriter w(opts);
    CHECK(w.addFile("c.bin", compressible).ok());
    CHECK(w.addFile("n.bin", noisy).ok());
    CHECK(w.addFile("m.bin", mixed).ok());
    CHECK(w.addFile("raw.bin", compressible, pak::CompressorIds::StoredRaw).ok());
    ByteBuffer bytes;
    auto stats = w.writeToMemory(bytes).value();
    CHECK(stats.storedBytes < stats.originalBytes);

    PakOpenOptions ro;
    ro.compressors = opts.compressors;
    auto r = PakReader::openMemory(bytes, ro).value();
    const auto& c = r->entry(*r->find("c.bin"));
    CHECK(c.isBlockCompressed());
    CHECK_EQ(c.blockCount, 13u);
    CHECK(c.storedSize < c.originalSize);
    CHECK_EQ(r->entry(*r->find("n.bin")).storedSize, noisy.size()); // all raw blocks
    CHECK(!r->entry(*r->find("raw.bin")).isBlockCompressed());
    CHECK(r->verifyAll().ok());
    CHECK_EQ(r->readAll(*r->find("m.bin")).value(), mixed);

    // Ranges crossing block boundaries only decode the touched blocks.
    const std::size_t idx = *r->find("c.bin");
    for (std::uint64_t off : {0ull, 100ull, 4095ull, 4096ull, 8000ull, 49000ull}) {
        ByteBuffer dst(5000);
        auto got = r->readRange(idx, off, dst).value();
        const std::size_t expect = std::min<std::size_t>(5000, compressible.size() - off);
        CHECK_EQ(got, expect);
        CHECK(std::memcmp(dst.data(), compressible.data() + off, expect) == 0);
    }
    CHECK_EQ(r->mappedView(idx).code(), ErrorCode::Unsupported);

    // Without the codec: archive opens, only compressed entries fail.
    auto plain = PakReader::openMemory(bytes).value();
    CHECK_EQ(plain->readAll(*plain->find("c.bin")).code(), ErrorCode::Unsupported);
    CHECK_EQ(plain->readAll(*plain->find("raw.bin")).value(), compressible);

    PakWriteOptions unknown;
    unknown.defaultCompressorId = 0xBEEF0;
    PakWriter wu(unknown);
    CHECK(wu.addFile("x", ByteBuffer{1, 2, 3}).ok());
    ByteBuffer ignored;
    CHECK_EQ(wu.writeToMemory(ignored).code(), ErrorCode::Unsupported);
}

void testPatchPaksAndOverlay(TestContext& ctx) {
    TempDir tmp("pak_patch");
    // Base game.
    PakWriter base;
    CHECK(base.addFile("meshes/ship.bin", toBytes("ship-v1")).ok());
    CHECK(base.addFile("meshes/rock.bin", toBytes("rock-v1")).ok());
    CHECK(base.addFile("meshes/legacy.bin", toBytes("legacy")).ok());
    CHECK(base.addFile("textures/sky.tex", toBytes("sky-v1")).ok());
    CHECK(base.writeToFile(tmp.path() / "base.cypak").ok());
    auto baseReader = PakReader::open(tmp.path() / "base.cypak").value();

    // New full content set for 1.2: ship modified, legacy removed, new comet, rock+sky unchanged.
    PakWriter patch;
    CHECK(patch.addFile("meshes/ship.bin", toBytes("ship-v2")).ok());
    CHECK(patch.addFile("meshes/rock.bin", toBytes("rock-v1")).ok());
    CHECK(patch.addFile("meshes/comet.bin", toBytes("comet")).ok());
    CHECK(patch.addFile("textures/sky.tex", toBytes("sky-v1")).ok());
    auto summary = patch.makePatchAgainst(*baseReader).value();
    CHECK(summary.added.size() == 1u && summary.added[0] == "meshes/comet.bin");
    CHECK(summary.modified.size() == 1u && summary.modified[0] == "meshes/ship.bin");
    CHECK(summary.removed.size() == 1u && summary.removed[0] == "meshes/legacy.bin");
    CHECK_EQ(summary.unchanged, 2u);
    CHECK(patch.isPatch());
    auto pstats = patch.writeToFile(tmp.path() / "patch_1_2.cypak").value();
    CHECK_EQ(pstats.fileCount, 2u);
    CHECK_EQ(pstats.tombstoneCount, 1u);
    auto patchReader = PakReader::open(tmp.path() / "patch_1_2.cypak").value();
    CHECK(patchReader->isPatch());
    CHECK_EQ(patchReader->baseIndexChecksum(), baseReader->indexChecksum());
    CHECK(patchReader->entry(*patchReader->find("meshes/legacy.bin")).isTombstone());
    CHECK_EQ(patchReader->readAll(*patchReader->find("meshes/legacy.bin")).code(), ErrorCode::NotFound);

    Vfs vfs;
    CHECK(vfs.mount("/game", std::make_shared<PakArchiveMount>(baseReader), MountPriorities::Base, "base").ok());
    CHECK(vfs.mount("/game", std::make_shared<PakArchiveMount>(patchReader), MountPriorities::Patch, "patch").ok());
    CHECK_EQ(toString(vfs.readAll("/game/meshes/ship.bin").value()), std::string("ship-v2"));
    CHECK_EQ(toString(vfs.readAll("/game/meshes/rock.bin").value()), std::string("rock-v1"));
    CHECK_EQ(toString(vfs.readAll("/game/meshes/comet.bin").value()), std::string("comet"));
    CHECK_EQ(vfs.readAll("/game/meshes/legacy.bin").code(), ErrorCode::NotFound);
    CHECK(!vfs.exists("/game/meshes/legacy.bin"));
    auto listing = vfs.list("/game/meshes").value();
    CHECK(listing.size() == 3u && listing[0].name == "comet.bin" && listing[1].name == "rock.bin" &&
          listing[2].name == "ship.bin");
    CHECK_EQ(vfs.providers(VirtualPath::parse("/game/meshes/legacy.bin").value()).size(), 1u);

    // A mod (priority 200) may bring the deleted file back, dev-local (1000) wins over everything.
    auto mod = std::make_shared<MemoryMount>(false);
    CHECK(mod->addFile("meshes/legacy.bin", "modded-legacy").ok());
    CHECK(vfs.mount("/game", mod, MountPriorities::Mod, "mod").ok());
    CHECK_EQ(toString(vfs.readAll("/game/meshes/legacy.bin").value()), std::string("modded-legacy"));
    tmp.writeFile("dev/meshes/ship.bin", "ship-dev");
    CHECK(vfs.mount("/game", LocalDirMount::create(tmp.path() / "dev").value(), MountPriorities::DevLocal, "dev").ok());
    CHECK_EQ(toString(vfs.readAll("/game/meshes/ship.bin").value()), std::string("ship-dev"));
    CHECK_EQ(vfs.list("/game/meshes")->size(), 4u);

    // Chained patch (1.3) against {base, patch 1.2}: comet removed, rock modified.
    PakWriter patch2;
    CHECK(patch2.addFile("meshes/ship.bin", toBytes("ship-v2")).ok());
    CHECK(patch2.addFile("meshes/rock.bin", toBytes("rock-v3")).ok());
    CHECK(patch2.addFile("textures/sky.tex", toBytes("sky-v1")).ok());
    auto s2 = patch2.makePatchAgainst({baseReader, patchReader}).value();
    CHECK(s2.modified.size() == 1u && s2.modified[0] == "meshes/rock.bin");
    CHECK(s2.removed.size() == 1u && s2.removed[0] == "meshes/comet.bin");
    CHECK_EQ(s2.unchanged, 2u);
    ByteBuffer p2;
    CHECK(patch2.writeToMemory(p2).ok());
    auto patch2Reader = PakReader::openMemory(p2).value();
    CHECK_EQ(patch2Reader->baseIndexChecksum(), patchReader->indexChecksum());
    Vfs chain;
    CHECK(chain.mount("/", std::make_shared<PakArchiveMount>(baseReader), 0).ok());
    CHECK(chain.mount("/", std::make_shared<PakArchiveMount>(patchReader), 100).ok());
    CHECK(chain.mount("/", std::make_shared<PakArchiveMount>(patch2Reader), 101).ok());
    CHECK_EQ(toString(chain.readAll("/meshes/rock.bin").value()), std::string("rock-v3"));
    CHECK_EQ(toString(chain.readAll("/meshes/ship.bin").value()), std::string("ship-v2"));
    CHECK_EQ(chain.readAll("/meshes/comet.bin").code(), ErrorCode::NotFound);
    CHECK_EQ(chain.readAll("/meshes/legacy.bin").code(), ErrorCode::NotFound);
    CHECK_EQ(chain.list("/meshes")->size(), 2u);

    // diffPaks.
    PakWriter full;
    CHECK(full.addFile("meshes/ship.bin", toBytes("ship-v2")).ok());
    CHECK(full.addFile("meshes/new.bin", toBytes("n")).ok());
    CHECK(full.addFile("textures/sky.tex", toBytes("sky-v1")).ok());
    auto fullReader = PakReader::openMemory(build(full)).value();
    const PakDiff diff = diffPaks(*baseReader, *fullReader);
    CHECK(diff.added.size() == 1u && diff.added[0] == "meshes/new.bin");
    CHECK_EQ(diff.removed.size(), 2u);
    CHECK(diff.modified.size() == 1u && diff.modified[0] == "meshes/ship.bin");
    CHECK_EQ(diff.unchanged, 1u);
}

void testPackDirectoryFromDisk(TestContext& ctx) {
    TempDir tmp("pak_dir");
    tmp.writeFile("src/shaders/agx.spv", "spirv");
    tmp.writeFile("src/shaders/copy.spv", "spirv");
    tmp.writeFile("src/données/é.txt", "utf8");
    PakWriter w;
    CHECK(w.addDirectory(tmp.path() / "src", "engine").ok());
    CHECK_EQ(w.size(), 3u);
    CHECK(w.contains("engine/shaders/agx.spv"));
    auto stats = w.writeToFile(tmp.path() / "engine.cypak").value();
    CHECK_EQ(stats.dedupedEntryCount, 1u);
    auto mount = PakArchiveMount::open(tmp.path() / "engine.cypak").value();
    Vfs vfs;
    CHECK(vfs.mount("/", mount, 0).ok());
    CHECK_EQ(toString(vfs.readAll("/engine/données/é.txt").value()), std::string("utf8"));
    CHECK_EQ(toString(vfs.readAll("/engine/shaders/copy.spv").value()), std::string("spirv"));
    CHECK(w.remove("engine/shaders/copy.spv"));
    CHECK(!w.contains("engine/shaders/copy.spv"));
    CHECK_EQ(w.addDirectory(tmp.path() / "missing").code(), ErrorCode::NotFound);
    CHECK_EQ(PakReader::open(tmp.path() / "missing.cypak").code(), ErrorCode::NotFound);
}

} // namespace

int main() {
    TestContext ctx;
    testDeterminismAndHeader(ctx);
    testDeduplication(ctx);
    testReadRangeAndMmap(ctx);
    testBlockCompression(ctx);
    testPatchPaksAndOverlay(ctx);
    testPackDirectoryFromDisk(ctx);
    return ctx.summary("VfsAndPakRegression");
}
