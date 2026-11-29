// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Only built when CYPAKYR_ENABLE_CYFOLD and/or CYPAKYR_ENABLE_CYKIVE are ON.
#include "TestHarness.h"

#if defined(CYPAKYR_HAS_CYFOLD)
#include "cypakyr/bridges/CyFoldBridge.h"
#endif
#if defined(CYPAKYR_HAS_CYKIVE)
#include "cypakyr/bridges/CyKiveBridge.h"
#endif

using namespace cypakyr;
using namespace cypakyr::test;

int main() {
    TestContext ctx;
#if defined(CYPAKYR_HAS_CYFOLD)
    {
        auto registry = std::make_shared<PakCompressorRegistry>();
        CHECK(registerCyFoldCompressors(*registry).ok());
        CHECK(registry->find(CyFoldCodecIds::Fast) != nullptr);
        ByteBuffer text;
        for (int i = 0; i < 20000; ++i) {
            const std::string line = "vertex " + std::to_string(i % 97) + " normal up\n";
            text.insert(text.end(), line.begin(), line.end());
        }
        for (std::uint32_t codec : {CyFoldCodecIds::Fast, CyFoldCodecIds::Balanced}) {
            PakWriteOptions o;
            o.compressors = registry;
            o.defaultCompressorId = codec;
            PakWriter w(o);
            CHECK(w.addFile("mesh/obj.txt", text).ok());
            ByteBuffer bytes;
            auto stats = w.writeToMemory(bytes).value();
            CHECK(stats.storedBytes < stats.originalBytes / 2);
            PakOpenOptions ro;
            ro.compressors = registry;
            auto r = PakReader::openMemory(bytes, ro).value();
            CHECK(r->verifyAll().ok());
            ByteBuffer page(5000);
            CHECK_EQ(r->readRange(0, 70000, page).value(), 5000u);
            CHECK(std::equal(page.begin(), page.end(), text.begin() + 70000));
            std::cout << "  " << registry->find(codec)->name() << ": " << stats.originalBytes << " -> "
                      << stats.storedBytes << " bytes\n";
        }
    }
#endif
#if defined(CYPAKYR_HAS_CYKIVE)
    {
        CyKiveMetaCodec codec;
        AssetMeta meta;
        meta.uuid = AssetUuid::generateV4();
        meta.type = "texture";
        meta.category = "textures";
        meta.dependencies = {AssetUuid::generateV4(), AssetUuid::generateV4()};
        meta.properties = {{"srgb", "true"}, {"mips", "full"}};
        auto bytes = codec.encode(meta).value();
        CHECK(codec.decode(bytes).value() == meta);
        CHECK(bytes.size() < TextMetaCodec().encode(meta)->size());
        std::mt19937 rng(5);
        for (int i = 0; i < 5000; ++i) {
            ByteBuffer m = bytes;
            m[rng() % m.size()] = static_cast<Byte>(rng());
            if (i % 3 == 0) {
                m.resize(rng() % m.size());
            }
            (void)codec.decode(m);
        }
        CHECK(!codec.decode(ByteBuffer{1, 2, 3}).ok());
    }
#endif
    return ctx.summary("BridgesRegression");
}
