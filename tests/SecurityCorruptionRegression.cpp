// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Jalon 4: hostile inputs. Truncated / bit-flipped / forged .cypak archives, index and compression bombs, path
// traversal (VFS, archives, writes), .meta fuzzing. Contract: errors, never crashes, leaks or silent corruption.
// Run under ASan/UBSan (unix-asan / windows-msvc-asan presets).
#include "TestCodecs.h"
#include "TestHarness.h"

#include <cstring>
#include <functional>

using namespace cypakyr;
using namespace cypakyr::test;
using namespace cypakyr::pak;

namespace {

struct Sample {
    std::string path;
    ByteBuffer data;
    std::optional<std::uint32_t> codec;
};

std::vector<Sample> samples() {
    ByteBuffer runs(9000);
    for (std::size_t i = 0; i < runs.size(); ++i) {
        runs[i] = static_cast<Byte>((i / 97) % 5);
    }
    ByteBuffer text(300);
    for (std::size_t i = 0; i < text.size(); ++i) {
        text[i] = static_cast<Byte>('a' + (i * 7) % 26);
    }
    return {
        {"aaaa/x.bin", text, std::nullopt},
        {"aaaa/y.bin", text, std::nullopt}, // deduplicated
        {"bbbb/rle.bin", runs, RleTestCompressor::kId},
        {"cccc/empty.bin", {}, std::nullopt},
        {"dddd/small.txt", toBytes("hello world"), std::nullopt},
    };
}

PakOpenOptions openOptions() {
    PakOpenOptions o;
    o.compressors = makeTestRegistry();
    return o;
}

ByteBuffer buildSample(std::uint32_t alignment = 16) {
    PakWriteOptions o;
    o.dataAlignment = alignment;
    o.blockSize = 4096;
    o.compressors = makeTestRegistry();
    PakWriter w(o);
    for (const auto& s : samples()) {
        (void)w.addFile(s.path, s.data, s.codec);
    }
    ByteBuffer out;
    (void)w.writeToMemory(out);
    return out;
}

/// Re-seals a mutated archive: recomputes the index XXH64 and the header checksum so that the structural
/// validation (not just the checksums) is what has to reject the forgery.
void reseal(ByteBuffer& pak) {
    PakHeader h;
    if (pak.size() < kHeaderSize || !decodeHeader(pak.data(), h)) {
        return;
    }
    if (h.indexOffset <= pak.size() && h.indexSize <= pak.size() - h.indexOffset) {
        storeU64(pak.data() + 40, xxh64(pak.data() + h.indexOffset, static_cast<std::size_t>(h.indexSize)));
    }
    storeU32(pak.data() + 36, computeHeaderChecksum(pak.data()));
}

std::size_t entryAt(const ByteBuffer& pak, std::size_t i) {
    return static_cast<std::size_t>(loadU64(pak.data() + 16)) + kIndexPreambleSize + i * kEntryRecordSize;
}

/// Forges a field and checks the archive is rejected with `expected` (or any error when expected == Ok).
void expectRejected(TestContext& ctx, const char* what, const std::function<void(ByteBuffer&)>& mutate,
                    ErrorCode expected, bool doReseal = true) {
    ByteBuffer pak = buildSample();
    mutate(pak);
    if (doReseal) {
        reseal(pak);
    }
    auto r = PakReader::openMemory(pak, openOptions());
    const bool ok = !r.ok() && (expected == ErrorCode::Ok || r.code() == expected);
    if (!ok) {
        std::cerr << "  " << what << " -> " << (r.ok() ? std::string("opened") : r.status().toString()) << "\n";
    }
    ctx.check(ok, what, __FILE__, __LINE__);
}

/// Reads everything a reader exposes; returns false on silent corruption (bytes that do not match the hash).
bool exerciseReader(const PakReader& reader) {
    bool consistent = true;
    for (std::size_t i = 0; i < reader.entryCount(); ++i) {
        const auto& e = reader.entry(i);
        auto all = reader.readAll(i, 1u << 26);
        if (all) {
            consistent = consistent && all->size() == e.originalSize && xxh64(*all) == e.contentHash;
        }
        ByteBuffer small(777);
        (void)reader.readRange(i, e.originalSize / 3, small);
        (void)reader.mappedView(i);
    }
    std::vector<DirEntry> listing;
    (void)reader.listDirectory("", listing);
    (void)reader.listDirectory("aaaa", listing);
    (void)reader.verifyAll();
    return consistent;
}

void testValidBaseline(TestContext& ctx) {
    const ByteBuffer pak = buildSample();
    auto reader = PakReader::openMemory(pak, openOptions());
    CHECK(reader.ok());
    CHECK(reader.ok() && (*reader)->verifyAll().ok());
    CHECK(reader.ok() && exerciseReader(**reader));
    for (const auto& s : samples()) {
        auto idx = (*reader)->find(s.path);
        CHECK(idx && (*reader)->readAll(*idx).value() == s.data);
    }
}

void testTruncation(TestContext& ctx) {
    const ByteBuffer pak = buildSample();
    int opened = 0;
    for (std::size_t len = 0; len < pak.size(); ++len) {
        ByteBuffer cut(pak.begin(), pak.begin() + static_cast<std::ptrdiff_t>(len));
        auto r = PakReader::openMemory(cut, openOptions());
        if (r.ok()) {
            ++opened;
        }
    }
    CHECK_EQ(opened, 0); // every truncation is detected at open time
    CHECK_EQ(PakReader::openMemory(ByteBuffer{}, openOptions()).code(), ErrorCode::Truncated);
    CHECK_EQ(PakReader::openMemory(ByteBuffer(47, 0), openOptions()).code(), ErrorCode::Truncated);

    // Truncated files on disk, through the VFS mount helper and the memory-mapped path.
    TempDir tmp("sec_trunc");
    for (std::size_t len : {std::size_t{0}, std::size_t{10}, std::size_t{48}, pak.size() / 2, pak.size() - 1}) {
        const auto path = tmp.path() / ("t" + std::to_string(len) + ".cypak");
        tmp.writeFile("t" + std::to_string(len) + ".cypak", std::string(pak.begin(), pak.begin() + static_cast<std::ptrdiff_t>(len)));
        CHECK(!PakArchiveMount::open(path).ok());
    }
    // Trailing garbage is refused too (the index must end the file).
    ByteBuffer longer = pak;
    longer.push_back(0);
    CHECK_EQ(PakReader::openMemory(longer, openOptions()).code(), ErrorCode::Corrupt);
}

void testBitFlips(TestContext& ctx) {
    const ByteBuffer pak = buildSample();
    PakHeader header;
    CHECK(decodeHeader(pak.data(), header));
    std::size_t rejectedAtOpen = 0;
    std::size_t detectedAtRead = 0;
    std::size_t harmless = 0;
    std::size_t silent = 0;
    for (std::size_t pos = 0; pos < pak.size(); ++pos) {
        for (int bit = 0; bit < 8; ++bit) {
            ByteBuffer flipped = pak;
            flipped[pos] = static_cast<Byte>(flipped[pos] ^ (1u << bit));
            auto r = PakReader::openMemory(flipped, openOptions());
            if (!r.ok()) {
                ++rejectedAtOpen;
                continue;
            }
            if (!exerciseReader(**r)) {
                ++silent;
            }
            if ((*r)->verifyAll().ok()) {
                ++harmless; // padding byte
            } else {
                ++detectedAtRead;
            }
        }
    }
    CHECK_EQ(silent, 0u);
    // Header and index flips are always rejected at open (checksums); data flips are caught by content hashes.
    CHECK(rejectedAtOpen >= (kHeaderSize + header.indexSize) * 8u);
    CHECK(detectedAtRead > 0u);
    std::cout << "  bit flips: rejectedAtOpen=" << rejectedAtOpen << " detectedAtRead=" << detectedAtRead
              << " harmless(padding)=" << harmless << "\n";
}

void testForgedHeaders(TestContext& ctx) {
    expectRejected(ctx, "bad magic", [](ByteBuffer& p) { p[7] = 0x02; }, ErrorCode::Corrupt);
    expectRejected(ctx, "header checksum", [](ByteBuffer& p) { p[12] ^= 1; }, ErrorCode::ChecksumMismatch, false);
    expectRejected(ctx, "index checksum", [](ByteBuffer& p) { p[p.size() - 1] ^= 1; }, ErrorCode::ChecksumMismatch, false);
    expectRejected(ctx, "entry-count bomb", [](ByteBuffer& p) { storeU32(p.data() + 8, 0xFFFFFFFFu); },
                   ErrorCode::LimitExceeded);
    expectRejected(ctx, "entry count larger than index", [](ByteBuffer& p) { storeU32(p.data() + 8, 100000u); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "index-size bomb", [](ByteBuffer& p) { storeU64(p.data() + 24, 1ull << 62); },
                   ErrorCode::Truncated);
    expectRejected(ctx, "index offset past EOF", [](ByteBuffer& p) { storeU64(p.data() + 16, ~0ull); },
                   ErrorCode::Truncated);
    expectRejected(ctx, "index offset inside header", [](ByteBuffer& p) { storeU64(p.data() + 16, 8); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "alignment not power of two", [](ByteBuffer& p) { storeU32(p.data() + 12, 3); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "alignment too large", [](ByteBuffer& p) { storeU32(p.data() + 12, 1u << 30); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "unknown header flag", [](ByteBuffer& p) { storeU32(p.data() + 32, 0x80); },
                   ErrorCode::Unsupported);

    // Configured limits apply before allocating the index.
    const ByteBuffer pak = buildSample();
    PakOpenOptions tight = openOptions();
    tight.maxIndexSize = 64;
    CHECK_EQ(PakReader::openMemory(pak, tight).code(), ErrorCode::LimitExceeded);
    tight = openOptions();
    tight.maxEntryCount = 2;
    CHECK_EQ(PakReader::openMemory(pak, tight).code(), ErrorCode::LimitExceeded);
    tight = openOptions();
    tight.maxEntrySize = 100;
    CHECK_EQ(PakReader::openMemory(pak, tight).code(), ErrorCode::LimitExceeded);
}

void testForgedIndex(TestContext& ctx) {
    auto pre = [](ByteBuffer& p) { return static_cast<std::size_t>(loadU64(p.data() + 16)); };
    expectRejected(ctx, "record size", [&](ByteBuffer& p) { storeU32(p.data() + pre(p), 48); }, ErrorCode::Unsupported);
    expectRejected(ctx, "page size not a power of two", [&](ByteBuffer& p) { storeU32(p.data() + pre(p) + 24, 1000); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "page size too small", [&](ByteBuffer& p) { storeU32(p.data() + pre(p) + 24, 256); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "page hash count bomb", [&](ByteBuffer& p) { storeU32(p.data() + pre(p) + 28, 0xFFFFFFFFu); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "page hash count off by one", [&](ByteBuffer& p) {
        storeU32(p.data() + pre(p) + 28, loadU32(p.data() + pre(p) + 28) + 1);
    }, ErrorCode::Corrupt);
    expectRejected(ctx, "page fields without flag", [&](ByteBuffer& p) {
        storeU32(p.data() + 32, loadU32(p.data() + 32) & ~kHeaderFlagPageHashes);
    }, ErrorCode::Corrupt);
    expectRejected(ctx, "block-count bomb", [&](ByteBuffer& p) { storeU32(p.data() + pre(p) + 8, 0xFFFFFFFFu); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "string-table bomb", [&](ByteBuffer& p) { storeU32(p.data() + pre(p) + 12, 0xFFFFFFF0u); },
                   ErrorCode::Corrupt);

    // Entry 0 = "aaaa/x.bin" (StoredRaw), 2 = "bbbb/rle.bin" (RLE blocks), 3 = "cccc/empty.bin".
    expectRejected(ctx, "path outside string table", [&](ByteBuffer& p) { storeU32(p.data() + entryAt(p, 0) + 8, 0xFFFFFF00u); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "empty path", [&](ByteBuffer& p) { storeU32(p.data() + entryAt(p, 0) + 12, 0); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "path hash mismatch", [&](ByteBuffer& p) { p[entryAt(p, 0)] ^= 0xFF; }, ErrorCode::Corrupt);

    // Traversal / absolute / non-canonical names smuggled into the string table (hash fixed up => only the path
    // validation can catch them).
    for (const char* evil : {"../evil/xx", "/etc/passw", "C:/Win/abc", "aaaa\\x.bin", "aaaa//xbin", "aaaa/./bin",
                             "a/\xC0\xAE\xC0\xAE/b.", "aaaa/x.bi\0"}) {
        expectRejected(ctx, evil, [&](ByteBuffer& p) {
            const std::size_t e = entryAt(p, 0);
            const std::size_t strings = static_cast<std::size_t>(loadU64(p.data() + 16)) + kIndexPreambleSize +
                                        loadU32(p.data() + 8) * kEntryRecordSize +
                                        loadU32(p.data() + loadU64(p.data() + 16) + 8) * kBlockRecordSize;
            const std::size_t at = strings + loadU32(p.data() + e + 8);
            std::memcpy(p.data() + at, evil, 10);
            storeU64(p.data() + e, pathHash64(std::string_view(evil, 10)));
        }, ErrorCode::Corrupt);
    }
    expectRejected(ctx, "unsorted / duplicate paths", [&](ByteBuffer& p) {
        // Point entry 1 at entry 0's path: duplicate.
        std::memcpy(p.data() + entryAt(p, 1), p.data() + entryAt(p, 0), 16);
    }, ErrorCode::Corrupt);
    expectRejected(ctx, "data past the data region", [&](ByteBuffer& p) { storeU64(p.data() + entryAt(p, 0) + 16, 1ull << 40); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "misaligned data", [&](ByteBuffer& p) {
        storeU64(p.data() + entryAt(p, 0) + 16, loadU64(p.data() + entryAt(p, 0) + 16) + 1);
    }, ErrorCode::Corrupt);
    expectRejected(ctx, "stored size overflow", [&](ByteBuffer& p) {
        storeU64(p.data() + entryAt(p, 0) + 24, ~0ull - 8);
        storeU64(p.data() + entryAt(p, 0) + 32, ~0ull - 8);
    }, ErrorCode::Ok);
    expectRejected(ctx, "raw size mismatch", [&](ByteBuffer& p) { storeU64(p.data() + entryAt(p, 0) + 32, 5); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "decompression bomb (original size)", [&](ByteBuffer& p) {
        storeU64(p.data() + entryAt(p, 2) + 32, 1ull << 40);
    }, ErrorCode::LimitExceeded);
    expectRejected(ctx, "block table mismatch", [&](ByteBuffer& p) {
        storeU64(p.data() + entryAt(p, 2) + 32, 100000);
    }, ErrorCode::Corrupt);
    expectRejected(ctx, "invalid block size", [&](ByteBuffer& p) { storeU32(p.data() + entryAt(p, 2) + 56, 100); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "first block out of range", [&](ByteBuffer& p) { storeU32(p.data() + entryAt(p, 2) + 60, 0x7FFFFFFFu); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "tombstone in non-patch", [&](ByteBuffer& p) { storeU32(p.data() + entryAt(p, 3) + 52, kEntryFlagTombstone); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "unknown entry flag", [&](ByteBuffer& p) { storeU32(p.data() + entryAt(p, 3) + 52, 0x100); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "empty entry with data offset", [&](ByteBuffer& p) { storeU64(p.data() + entryAt(p, 3) + 16, 4096); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "tombstone carrying data", [&](ByteBuffer& p) {
        storeU32(p.data() + 32, kHeaderFlagPatch);
        storeU32(p.data() + entryAt(p, 0) + 52, kEntryFlagTombstone);
    }, ErrorCode::Corrupt);

    // Block records: the block table sits between entries and strings.
    auto blockAt = [](const ByteBuffer& p, std::size_t i) {
        return static_cast<std::size_t>(loadU64(p.data() + 16)) + kIndexPreambleSize +
               loadU32(p.data() + 8) * kEntryRecordSize + i * kBlockRecordSize;
    };
    expectRejected(ctx, "block outside entry", [&](ByteBuffer& p) { storeU64(p.data() + blockAt(p, 0), 1ull << 32); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "zero-size block", [&](ByteBuffer& p) { storeU32(p.data() + blockAt(p, 0) + 8, 0); },
                   ErrorCode::Corrupt);
    expectRejected(ctx, "raw block size lie", [&](ByteBuffer& p) {
        storeU32(p.data() + blockAt(p, 0) + 12, kBlockFlagRaw);
    }, ErrorCode::Corrupt);
    expectRejected(ctx, "unknown block flag", [&](ByteBuffer& p) { storeU32(p.data() + blockAt(p, 0) + 12, 0x40); },
                   ErrorCode::Corrupt);

    // A forged RLE stream that tries to expand past its block is stopped by the codec at read time.
    {
        ByteBuffer p = buildSample();
        const std::size_t e = entryAt(p, 2);
        const std::size_t dataOffset = static_cast<std::size_t>(loadU64(p.data() + e + 16));
        p[dataOffset] = 255; // first run length grows beyond what the block can hold eventually
        p[dataOffset + 2] = 255;
        auto r = PakReader::openMemory(p, openOptions());
        CHECK(r.ok());
        if (r.ok()) {
            const auto idx = (*r)->find("bbbb/rle.bin");
            auto all = (*r)->readAll(*idx);
            CHECK(!all.ok());
            CHECK(exerciseReader(**r));
        }
    }
}

void testRandomMutationFuzz(TestContext& ctx) {
    const ByteBuffer pak = buildSample();
    std::mt19937_64 rng(0xC1FA5EEDull);
    std::size_t opened = 0;
    std::size_t silent = 0;
    for (int iter = 0; iter < 4000; ++iter) {
        ByteBuffer m = pak;
        const int edits = 1 + static_cast<int>(rng() % 8);
        for (int k = 0; k < edits; ++k) {
            const std::size_t pos = rng() % m.size();
            switch (rng() % 4) {
            case 0: m[pos] = static_cast<Byte>(rng()); break;
            case 1: m[pos] = 0; break;
            case 2: m[pos] = 0xFF; break;
            default: storeU32(m.data() + std::min(pos, m.size() - 4), static_cast<std::uint32_t>(rng())); break;
            }
        }
        if (rng() % 2 == 0) {
            reseal(m); // forged: checksums are valid, only structure validation stands in the way
        }
        if (rng() % 8 == 0) {
            m.resize(rng() % m.size());
        }
        auto r = PakReader::openMemory(m, openOptions());
        if (r.ok()) {
            ++opened;
            if (!exerciseReader(**r)) {
                ++silent;
            }
            // Through the VFS as well.
            Vfs vfs;
            (void)vfs.mount("/", std::make_shared<PakArchiveMount>(*r), 0);
            (void)vfs.list("/");
            (void)vfs.readAll("/aaaa/x.bin");
            (void)vfs.readRange("/bbbb/rle.bin", ByteRange{100, 5000});
        }
    }
    CHECK_EQ(silent, 0u);
    std::cout << "  random fuzz: 4000 mutants, " << opened << " opened (all consistent)\n";
}

void testTraversalEverywhere(TestContext& ctx) {
    TempDir tmp("sec_traversal");
    tmp.writeFile("secret.txt", "TOP SECRET");
    tmp.writeFile("root/public.txt", "public");
    auto mount = LocalDirMount::create(tmp.path() / "root", LocalDirMount::Options{true, false}).value();
    Vfs vfs;
    CHECK(vfs.mount("/", mount, MountPriorities::DevLocal).ok());

    const char* nasty[] = {"../secret.txt", "..\\secret.txt", "/../secret.txt", "/a/../../secret.txt",
                           "....//secret.txt", "..%2fsecret.txt", "%2e%2e/secret.txt", "\xC0\xAE\xC0\xAE/secret.txt",
                           "C:\\..\\secret.txt", "\\\\?\\C:\\secret.txt", "//?/C:/secret.txt", "./../secret.txt",
                           ".../secret.txt", "..;/secret.txt", "public.txt/../../secret.txt", "~/../secret.txt"};
    bool leaked = false;
    for (const char* p : nasty) {
        auto r = vfs.readAll(p);
        leaked = leaked || (r.ok() && toString(*r) == "TOP SECRET");
        auto m = mount->readAll(p, 1u << 20);
        leaked = leaked || (m.ok() && toString(*m) == "TOP SECRET");
        auto vp = VirtualPath::parse(p);
        if (vp) {
            (void)vfs.write(*vp, toBytes("pwned"));
        }
        (void)mount->write(p, toBytes("pwned"));
    }
    // Random path fuzz over a hostile alphabet.
    const char alphabet[] = {'.', '/', '\\', 'a', ':', '%', '2', 'e', ' ', '~', '\0', static_cast<char>(0xC0),
                             static_cast<char>(0xAE), 's', 'e', 'c', 'r', 't', 'x', '?', '*'};
    std::mt19937 rng(42);
    for (int i = 0; i < 20000; ++i) {
        std::string p;
        const int len = 1 + static_cast<int>(rng() % 24);
        for (int k = 0; k < len; ++k) {
            p.push_back(alphabet[rng() % sizeof(alphabet)]);
        }
        if (rng() % 3 == 0) {
            p += "../secret.txt";
        }
        auto r = vfs.readAll(p);
        leaked = leaked || (r.ok() && toString(*r) == "TOP SECRET");
        auto m = mount->stat(p);
        (void)m;
    }
    CHECK(!leaked);
    CHECK_EQ(toString(vfs.readAll("/public.txt").value()), std::string("public"));
    // Nothing was written outside the mount root.
    std::size_t outside = 0;
    for (const auto& e : std::filesystem::directory_iterator(tmp.path())) {
        (void)e;
        ++outside;
    }
    CHECK_EQ(outside, 2u); // secret.txt + root/
    std::error_code ec;
    CHECK(!std::filesystem::exists(tmp.path() / "pwned", ec));

    // Archive writer refuses hostile names; reader validation was covered by the forged-index tests.
    PakWriter w;
    for (const char* p : nasty) {
        Status st = w.addFile(p, toBytes("x"));
        CHECK(!st.ok() || (w.contains(p) && VirtualPath::validateRelative(*VirtualPath::normalizeRelative(p)).ok()));
    }
    ByteBuffer out;
    CHECK(w.writeToMemory(out).ok());
    auto reader = PakReader::openMemory(out).value();
    for (const auto& e : reader->entries()) {
        CHECK(VirtualPath::validateRelative(e.path).ok());
        CHECK(e.path.find("..") == std::string_view::npos || e.path.find("../") == std::string_view::npos);
    }
}

void testMetaFuzz(TestContext& ctx) {
    TextMetaCodec codec;
    AssetMeta meta;
    meta.uuid = AssetUuid::generateV4();
    meta.type = "texture";
    meta.dependencies = {AssetUuid::generateV4()};
    meta.properties = {{"srgb", "true"}};
    const ByteBuffer valid = codec.encode(meta).value();
    std::mt19937_64 rng(7);
    std::size_t decoded = 0;
    for (int i = 0; i < 20000; ++i) {
        ByteBuffer m = valid;
        if (i % 2 == 0) {
            const int edits = 1 + static_cast<int>(rng() % 6);
            for (int k = 0; k < edits; ++k) {
                m[rng() % m.size()] = static_cast<Byte>(rng());
            }
        } else {
            m.resize(rng() % 300);
            for (auto& b : m) {
                b = static_cast<Byte>(rng());
            }
        }
        auto r = codec.decode(m);
        if (r) {
            ++decoded;
            CHECK(!r->uuid.isNil() && isValidAssetIdentifier(r->type));
        }
    }
    std::cout << "  meta fuzz: 20000 inputs, " << decoded << " decoded\n";
}

void testCorruptionThroughStreaming(TestContext& ctx) {
    // A data-region flip in a memory-mapped archive is reported by the async queue (whole-file XXH64).
    ByteBuffer pak = buildSample(4096);
    auto clean = PakReader::openMemory(pak, openOptions()).value();
    const auto& e = clean->entry(*clean->find("dddd/small.txt"));
    pak[static_cast<std::size_t>(e.dataOffset)] ^= 0x20;
    TempDir tmp("sec_stream");
    const auto path = tmp.path() / "flipped.cypak";
    tmp.writeFile("flipped.cypak", std::string(pak.begin(), pak.end()));
    auto vfs = std::make_shared<Vfs>();
    CHECK(vfs->mount("/", PakArchiveMount::open(path, openOptions()).value(), 0).ok());
    AsyncIoQueue queue(vfs, cypakyr::test::executor());
    auto whole = queue.readFileAsync(VirtualPath::parse("/dddd/small.txt").value())->take();
    CHECK_EQ(whole.status.code(), ErrorCode::ChecksumMismatch);
    CHECK(whole.data.empty());
    CHECK_EQ(vfs->readAll("/dddd/small.txt").code(), ErrorCode::ChecksumMismatch);
    // Ranges are verified too (page-hash table), and stay within bounds.
    auto range = queue.readRangeAsync(VirtualPath::parse("/dddd/small.txt").value(), ByteRange{0, 5})->take();
    CHECK_EQ(range.status.code(), ErrorCode::ChecksumMismatch);
    CHECK(range.data.empty());
    auto oob = queue.readRangeAsync(VirtualPath::parse("/dddd/small.txt").value(), ByteRange{~0ull - 2, 10})->take();
    CHECK_EQ(oob.status.code(), ErrorCode::InvalidArgument);
}

} // namespace

int main() {
    TestContext ctx;
    TestIo testIo; // the suites' queues run on its threads
    testValidBaseline(ctx);
    testTruncation(ctx);
    testBitFlips(ctx);
    testForgedHeaders(ctx);
    testForgedIndex(ctx);
    testRandomMutationFuzz(ctx);
    testTraversalEverywhere(ctx);
    testMetaFuzz(ctx);
    testCorruptionThroughStreaming(ctx);
    return ctx.summary("SecurityCorruptionRegression");
}
