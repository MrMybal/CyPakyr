// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "TestHarness.h"
#include <CyInsightLib/Trace.hpp>
#include <map>
#include <set>

using namespace cypakyr;
using namespace cypakyr::test;

namespace {
struct Capture : cyi::TraceVisitor {
    std::map<std::uint64_t, std::string> sites;
    std::set<std::string> scopes;
    std::map<std::string, std::int64_t> counters;
    std::size_t logs = 0;
    void Site(const cyi::SiteInfo& site) override { sites[site.id] = site.name; }
    void Event(const cyi::TraceEvent& event) override {
        if (event.kind == cyi::Kind::Scope) scopes.insert(sites[event.site]);
        if (event.kind == cyi::Kind::CounterAdd) counters[sites[event.site]] += event.value.AsSigned();
        if (event.kind == cyi::Kind::Log) ++logs;
    }
};

struct Text { std::string value; };
struct TextLoader final : IAssetLoader<Text> {
    std::string_view typeName() const noexcept override { return "text"; }
    Result<std::shared_ptr<Text>> decodeOnWorker(const AssetLoadContext& context) override {
        return std::make_shared<Text>(Text{std::string(context.bytes.begin(), context.bytes.end())});
    }
};
} // namespace

int main(int argc, char** argv) {
    TestContext ctx;
    if (argc == 4 && std::string_view(argv[1]) == "--inspect") {
        Capture capture;
        cyi::TraceSummary summary;
        std::string error;
        CHECK(cyi::ReadTrace(argv[2], capture, summary, error, false));
        CHECK(summary.complete && summary.dropped == 0);
        CHECK(capture.scopes.contains(argv[3]));
        return ctx.summary("TraceInspect");
    }

    TempDir tmp("trace");
    const auto file = tmp.path() / "library.cytrace";
    auto memory = std::make_shared<MemoryMount>();
    auto vfs = std::make_shared<Vfs>();
    CHECK(memory->addFile("data.txt", "abcdef").ok());
    CHECK(vfs->mount("/game", memory, MountPriorities::Base).ok());
    CHECK(vfs->readAll("/game/data.txt").ok()); // No session owned by the library.
    CHECK(std::filesystem::is_empty(tmp.path()));

    cyi::Session session;
    cyi::Config config;
    const auto utf8 = file.u8string();
    config.file.assign(utf8.begin(), utf8.end());
    config.background_thread = false;
    config.events_per_thread = 8192;
    std::string error;
    CHECK(session.Start(config, error));
    CYI_THREAD_NAME("CyPakyr.Tests");
    {
        CYI_SCOPE("CyPakyr.Tests.Host");
        CHECK(vfs->readAll("/game/data.txt").ok());
        PakWriter writer;
        CHECK(writer.addFile("entry.bin", toBytes("packed")).ok());
        ByteBuffer bytes;
        CHECK(writer.writeToMemory(bytes).ok());
        auto reader = PakReader::openMemory(std::move(bytes));
        CHECK(reader.ok());
        if (reader) CHECK(reader.value()->verifyAll().ok());

        auto io = std::make_shared<AsyncIoQueue>(vfs);
        const auto path = VirtualPath::parse("/game/data.txt").value();
        CHECK(io->readRangeAsync(path, {1, 3})->take().status.ok());
        CHECK(io->writeFileAsync(path, toBytes("hi"))->take().status.ok());
        CHECK_EQ(io->readFileAsync(VirtualPath::parse("/game/missing").value())->take().status.code(), ErrorCode::NotFound);
        auto cancelled = CancelToken::create();
        cancelled.cancel();
        CHECK_EQ(io->readFileAsync(path, IoPriority::Normal, cancelled)->take().status.code(), ErrorCode::Cancelled);
        io->waitIdle();

        auto registry = std::make_shared<AssetRegistry>();
        AssetMeta meta;
        meta.uuid = AssetUuid::generateV4();
        meta.type = "text";
        meta.category = "text";
        CHECK(registry->add(AssetRecord::fromMeta(meta, path)).ok());
        {
            AssetManager manager(vfs, io, registry);
            CHECK(manager.registerLoader<Text>(std::make_shared<TextLoader>()).ok());
            auto loaded = manager.loadBlocking<Text>(meta.uuid);
            CHECK(loaded.ok());
            if (loaded) {
                auto handle = std::move(loaded).value();
                CHECK(handle.get() && handle.get()->value == "hi");
                CHECK(manager.requestReload(meta.uuid).ok());
                io->waitIdle();
                manager.pollCompleted(std::chrono::seconds(1));
                CHECK(handle.version() > 0);
            }
            manager.collectGarbage();
        }
        io->shutdown(); // Close every producer before Session::Stop.
    }
    session.Pump();
    const auto live = session.Read();
    CHECK(live.error.empty() && live.dropped == 0);
    CHECK(!live.latest_scopes.empty());
    session.Stop();

    Capture capture;
    cyi::TraceSummary summary;
    CHECK(cyi::ReadTrace(config.file, capture, summary, error, false));
    CHECK(summary.complete && summary.dropped == 0 && summary.oversized == 0);
    for (const char* scope : {"CyPakyr.Tests.Host", "CyPakyr.Vfs.readAll", "CyPakyr.PakWriter.writeToMemory",
             "CyPakyr.PakReader.verifyAll", "CyPakyr.AsyncIoQueue.execute", "CyPakyr.AssetManager.pollCompleted"}) {
        CHECK(capture.scopes.contains(scope));
    }
    CHECK(capture.counters["CyPakyr.IO.Submitted"] >= 6);
    CHECK(capture.counters["CyPakyr.IO.Failed"] == 1);
    CHECK(capture.counters["CyPakyr.IO.Cancelled"] == 1);
    CHECK(capture.counters["CyPakyr.IO.ReadBytes"] >= 3);
    CHECK(capture.counters["CyPakyr.IO.WrittenBytes"] == 2);
    CHECK(capture.logs == 1);
    return ctx.summary("TraceRegression");
}
