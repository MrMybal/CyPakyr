// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Jalon 3: .meta codec, registry graph (cycles), async multi-level loading, LRU budgets (only refCount == 0),
// atomic hot-reload driven by MockFileWatcher, handle generations.
#include "TestHarness.h"

#include <atomic>
#include <mutex>
#include <thread>

using namespace cypakyr;
using namespace cypakyr::test;
using namespace std::chrono_literals;

namespace {

struct TextAsset {
    std::string text;
    std::vector<std::string> dependencyTexts;
    bool finalized = false;
};

struct MeshAsset {
    std::string data;
};

class TextLoader final : public IAssetLoader<TextAsset> {
public:
    explicit TextLoader(std::thread::id mainThread) : main_(mainThread) {}

    std::string_view typeName() const noexcept override { return "text"; }

    Result<std::shared_ptr<TextAsset>> decodeOnWorker(const AssetLoadContext& ctx) override {
        decodes.fetch_add(1);
        if (std::this_thread::get_id() == main_) {
            decodeOnMain.fetch_add(1);
        }
        auto asset = std::make_shared<TextAsset>();
        asset->text.assign(reinterpret_cast<const char*>(ctx.bytes.data()), ctx.bytes.size());
        if (asset->text.rfind("FAIL", 0) == 0) {
            return Status(ErrorCode::Corrupt, "loader rejected content");
        }
        return asset;
    }

    Status finalizeOnMain(TextAsset& asset, const AssetLoadContext& ctx) override {
        if (std::this_thread::get_id() != main_) {
            finalizeOffMain.fetch_add(1);
        }
        for (const auto& dep : ctx.record.dependencies) {
            auto d = ctx.dependency<TextAsset>(dep);
            if (!d || !d->finalized) {
                return Status(ErrorCode::Internal, "dependency not ready at finalize");
            }
            asset.dependencyTexts.push_back(d->text);
        }
        asset.finalized = true;
        std::lock_guard lock(mutex);
        finalizeOrder.push_back(ctx.record.path.str());
        return Status::success();
    }

    void onUnload(const AssetUuid&, TextAsset&) override { unloads.fetch_add(1); }

    std::size_t memoryCost(const TextAsset& asset, std::size_t) const override { return asset.text.size(); }

    std::atomic<int> decodes{0};
    std::atomic<int> decodeOnMain{0};
    std::atomic<int> finalizeOffMain{0};
    std::atomic<int> unloads{0};
    std::mutex mutex;
    std::vector<std::string> finalizeOrder;

private:
    std::thread::id main_;
};

class MeshLoader final : public IAssetLoader<MeshAsset> {
public:
    std::string_view typeName() const noexcept override { return "mesh"; }
    Result<std::shared_ptr<MeshAsset>> decodeOnWorker(const AssetLoadContext& ctx) override {
        auto m = std::make_shared<MeshAsset>();
        m->data.assign(reinterpret_cast<const char*>(ctx.bytes.data()), ctx.bytes.size());
        return m;
    }
};

AssetUuid idOf(std::string_view path) { return AssetUuid::fromNameV5(AssetUuid::assetNamespace(), path); }

struct Fixture {
    std::shared_ptr<Vfs> vfs = std::make_shared<Vfs>();
    std::shared_ptr<MemoryMount> mem = std::make_shared<MemoryMount>(true);
    std::shared_ptr<AsyncIoQueue> io;
    std::shared_ptr<AssetRegistry> registry = std::make_shared<AssetRegistry>();
    std::shared_ptr<TextLoader> loader = std::make_shared<TextLoader>(std::this_thread::get_id());
    std::unique_ptr<AssetManager> manager;

    explicit Fixture(AssetManagerConfig config = {}, std::size_t workers = 4) {
        (void)vfs->mount("/game", mem, MountPriorities::Base, "mem");
        AsyncIoQueueConfig cfg;
        cfg.workerCount = workers;
        io = std::make_shared<AsyncIoQueue>(vfs, cypakyr::test::executor(), cfg);
        manager = std::make_unique<AssetManager>(vfs, io, registry, config);
        (void)manager->registerLoader<TextAsset>(loader);
        (void)manager->registerLoader<MeshAsset>(std::make_shared<MeshLoader>());
    }

    AssetUuid add(const std::string& rel, const std::string& content, std::vector<AssetUuid> deps = {},
                  const std::string& type = "text", const std::string& category = "default") {
        (void)mem->addFile(rel, content);
        AssetRecord r;
        r.path = VirtualPath::parse("/game/" + rel).value();
        r.uuid = idOf(r.path.str());
        r.type = type;
        r.category = category;
        r.dependencies = std::move(deps);
        (void)registry->addOrReplace(r);
        return r.uuid;
    }

    void pumpUntilIdle() {
        manager->pollCompleted(1ms); // also turns pending watcher events into reload requests
        for (int i = 0; i < 5000 && !manager->isIdle(); ++i) {
            if (manager->pollCompleted(1ms) == 0) {
                std::this_thread::sleep_for(200us);
            }
        }
        manager->pollCompleted(1ms);
    }
};

void testMetaCodec(TestContext& ctx) {
    TextMetaCodec codec;
    AssetMeta meta;
    meta.uuid = idOf("/game/ship.cyprisme");
    meta.type = "mesh";
    meta.category = "meshes";
    meta.dependencies = {idOf("/game/hull.cytex"), idOf("/game/glass.cytex")};
    meta.properties = {{"lod.count", "4"}, {"import.scale", "0.01"}};
    const ByteBuffer encoded = codec.encode(meta).value();
    CHECK(codec.encode(meta).value() == encoded); // deterministic
    const std::string text = toString(encoded);
    CHECK(text.rfind("# cypakyr-meta 1\nuuid = ", 0) == 0);
    CHECK(text.find("prop.import.scale = 0.01\nprop.lod.count = 4\n") != std::string::npos);
    CHECK(codec.decode(encoded).value() == meta);
    CHECK_EQ(codec.name(), std::string_view("text-v1"));

    // CRLF, comments and blank lines are tolerated.
    const std::string crlf = "# cypakyr-meta 1\r\n# comment\r\n\r\nuuid = " + meta.uuid.toString() + "\r\ntype = mesh\r\n";
    auto decoded = codec.decode(toBytes(crlf));
    CHECK(decoded.ok() && decoded->uuid == meta.uuid && decoded->category == "default");

    auto rejects = [&](const std::string& body) {
        auto r = codec.decode(toBytes(body));
        ctx.check(!r.ok(), body.substr(0, 40).c_str(), __FILE__, __LINE__);
    };
    const std::string u = "uuid = " + meta.uuid.toString() + "\n";
    rejects("");
    rejects("uuid = x\n");                                     // missing header
    rejects("# cypakyr-meta 2\n" + u + "type = mesh\n");       // unknown version
    rejects("# cypakyr-meta 1\n" + u);                          // missing type
    rejects("# cypakyr-meta 1\ntype = mesh\n");                 // missing uuid
    rejects("# cypakyr-meta 1\nuuid = 00000000-0000-0000-0000-000000000000\ntype = mesh\n");
    rejects("# cypakyr-meta 1\n" + u + u + "type = mesh\n");   // duplicate uuid
    rejects("# cypakyr-meta 1\n" + u + "type = Mesh!\n");      // invalid identifier
    rejects("# cypakyr-meta 1\n" + u + "type = mesh\nunknown = 1\n");
    rejects("# cypakyr-meta 1\n" + u + "type = mesh\nnovalue\n");
    rejects("# cypakyr-meta 1\n" + u + "type = mesh\ndependency = nope\n");
    rejects("# cypakyr-meta 1\n" + u + "type = mesh\nprop.a = 1\nprop.a = 2\n");
    rejects("# cypakyr-meta 1\n" + u + "type = mesh\nprop.bad key = 1\n");
    rejects("# cypakyr-meta 1\n" + u + "type = mesh\nprop.a = x\x01y\n");
    rejects(std::string(TextMetaCodec::kMaxSize + 1, '#'));
    {
        std::string many = "# cypakyr-meta 1\n" + u + "type = mesh\n";
        for (std::size_t i = 0; i <= TextMetaCodec::kMaxDependencies; ++i) {
            many += "dependency = " + meta.uuid.toString() + "\n";
        }
        CHECK_EQ(codec.decode(toBytes(many)).code(), ErrorCode::LimitExceeded);
    }
    AssetMeta bad = meta;
    bad.uuid = AssetUuid();
    CHECK(!codec.encode(bad).ok());
    bad = meta;
    bad.properties["x"] = "multi\nline";
    CHECK(!codec.encode(bad).ok());
}

void testRegistryGraph(TestContext& ctx) {
    AssetRegistry reg;
    auto rec = [](const char* path, std::vector<AssetUuid> deps = {}) {
        AssetRecord r;
        r.path = VirtualPath::parse(path).value();
        r.uuid = idOf(path);
        r.type = "text";
        r.dependencies = std::move(deps);
        return r;
    };
    const auto img = idOf("/img");
    const auto texA = idOf("/texA");
    const auto texB = idOf("/texB");
    const auto mat = idOf("/mat");
    CHECK(reg.add(rec("/img")).ok());
    CHECK(reg.add(rec("/texA", {img})).ok());
    CHECK(reg.add(rec("/texB", {img})).ok());
    CHECK(reg.add(rec("/mat", {texA, texB})).ok());
    CHECK_EQ(reg.add(rec("/mat")).code(), ErrorCode::AlreadyExists);
    AssetRecord clash = rec("/other");
    clash.path = VirtualPath::parse("/mat").value();
    CHECK_EQ(reg.add(clash).code(), ErrorCode::AlreadyExists);
    AssetRecord badType = rec("/bad");
    badType.type = "Bad Type";
    CHECK_EQ(reg.add(badType).code(), ErrorCode::InvalidArgument);
    CHECK_EQ(reg.size(), 4u);

    auto order = reg.dependencyOrder(mat).value();
    CHECK_EQ(order.size(), 4u);
    CHECK(order.size() == 4u && order.front() == img && order.back() == mat);
    CHECK(reg.findCycles().empty());
    CHECK_EQ(reg.dependentsOf(img).size(), 2u);

    // Rename: UUID stable, path index updated.
    CHECK(reg.rename(texA, VirtualPath::parse("/moved/texA").value()).ok());
    CHECK(reg.findByPath(VirtualPath::parse("/moved/texA").value()) == texA);
    CHECK(!reg.findByPath(VirtualPath::parse("/texA").value()).has_value());
    CHECK_EQ(reg.find(texA)->path.str(), std::string("/moved/texA"));

    // Cycles.
    const auto c1 = idOf("/c1");
    const auto c2 = idOf("/c2");
    const auto c3 = idOf("/c3");
    const auto self = idOf("/self");
    CHECK(reg.add(rec("/c1", {c2})).ok());
    CHECK(reg.add(rec("/c2", {c3})).ok());
    CHECK(reg.add(rec("/c3", {c1})).ok());
    CHECK(reg.add(rec("/self", {self})).ok());
    CHECK(reg.add(rec("/usesCycle", {c1})).ok());
    auto cyc = reg.dependencyOrder(idOf("/usesCycle"));
    CHECK_EQ(cyc.code(), ErrorCode::DependencyCycle);
    CHECK(cyc.status().message().find("/c1") != std::string::npos);
    CHECK_EQ(reg.dependencyOrder(self).code(), ErrorCode::DependencyCycle);
    const auto cycles = reg.findCycles();
    CHECK_EQ(cycles.size(), 2u);
    CHECK(cycles.size() == 2u && (cycles[0].size() == 3u || cycles[1].size() == 3u));
    CHECK(reg.add(rec("/dangling", {idOf("/nowhere")})).ok());
    CHECK_EQ(reg.dependencyOrder(idOf("/dangling")).code(), ErrorCode::NotFound);
    CHECK_EQ(reg.dependencyOrder(idOf("/unknown")).code(), ErrorCode::NotFound);
    CHECK(reg.remove(self));
    CHECK(!reg.remove(self));
    CHECK_EQ(reg.findCycles().size(), 1u);

    // scanMeta over the VFS.
    Vfs vfs;
    auto mem = std::make_shared<MemoryMount>();
    TextMetaCodec codec;
    AssetMeta m;
    m.uuid = AssetUuid::generateV4();
    m.type = "texture";
    CHECK(mem->addFile("tex/hull.cytex", "pixels").ok());
    CHECK(mem->addFile("tex/hull.cytex.meta", toString(codec.encode(m).value())).ok());
    CHECK(mem->addFile("tex/orphan.cytex.meta", toString(codec.encode(AssetMeta{AssetUuid::generateV4(), "texture", "default", {}, {}}).value())).ok());
    CHECK(mem->addFile("tex/broken.cytex", "x").ok());
    CHECK(mem->addFile("tex/broken.cytex.meta", "garbage").ok());
    CHECK(vfs.mount("/game", mem, 0).ok());
    AssetRegistry scanned;
    const auto report = scanned.scanMeta(vfs, VirtualPath::parse("/game").value(), codec);
    CHECK_EQ(report.registered, 1u);
    CHECK_EQ(report.errors.size(), 2u);
    CHECK(scanned.find(m.uuid).has_value() && scanned.find(m.uuid)->path.str() == "/game/tex/hull.cytex");
}

void testDependencyGraphLoading(TestContext& ctx) {
    Fixture f;
    const auto img = f.add("img.txt", "IMG");
    const auto texA = f.add("texA.txt", "TEXA", {img});
    const auto texB = f.add("texB.txt", "TEXB", {img});
    const auto mat = f.add("mat.txt", "MAT", {texA, texB});

    auto h = f.manager->loadAsync<TextAsset>(mat);
    CHECK(h.isValid());
    CHECK_EQ(h.state(), AssetState::Loading);
    CHECK(h.get() == nullptr);
    auto again = f.manager->loadAsync<TextAsset>(mat);
    CHECK(again == h); // deduplicated
    CHECK_EQ(h.refCount(), 2u);
    f.pumpUntilIdle();
    CHECK(h.isReady());
    auto data = h.get();
    CHECK(data && data->text == "MAT" && data->finalized);
    CHECK(data && data->dependencyTexts.size() == 2u && data->dependencyTexts[0] == "TEXA");
    CHECK_EQ(f.manager->state(img), AssetState::Ready);
    CHECK_EQ(f.manager->state(texB), AssetState::Ready);
    // Dependencies always finalize before their dependents.
    const auto& order = f.loader->finalizeOrder;
    CHECK_EQ(order.size(), 4u);
    CHECK(order.size() == 4u && order.front() == "/game/img.txt" && order.back() == "/game/mat.txt");
    CHECK_EQ(f.loader->decodes.load(), 4); // img decoded once although shared
    CHECK_EQ(f.loader->decodeOnMain.load(), 0);
    CHECK_EQ(f.loader->finalizeOffMain.load(), 0);
    CHECK_EQ(f.manager->stats().resident, 4u);
    CHECK_EQ(f.manager->stats().bytesUsed, 3u + 4u + 4u + 3u);

    auto found = f.manager->find<TextAsset>(img);
    CHECK(found.isReady() && found.get()->text == "IMG");
    CHECK(!f.manager->find<TextAsset>(idOf("/nothing")).isValid());

    auto blocking = f.manager->loadBlocking<TextAsset>(texA);
    CHECK(blocking.ok() && blocking->get()->text == "TEXA");
}

void testFailures(TestContext& ctx) {
    Fixture f;
    const auto c1 = idOf("/game/c1.txt");
    const auto c2 = idOf("/game/c2.txt");
    f.add("c1.txt", "C1", {c2});
    f.add("c2.txt", "C2", {c1});
    auto cyc = f.manager->loadAsync<TextAsset>(c1);
    CHECK(cyc.isFailed());
    CHECK_EQ(cyc.error().code(), ErrorCode::DependencyCycle);

    auto unknown = f.manager->loadAsync<TextAsset>(AssetUuid::generateV4());
    CHECK(unknown.isValid() && unknown.isFailed());
    CHECK_EQ(unknown.error().code(), ErrorCode::NotFound);

    const auto sound = f.add("s.ogg", "OGG", {}, "sound");
    CHECK_EQ(f.manager->loadAsync<TextAsset>(sound).error().code(), ErrorCode::Unsupported);
    const auto mesh = f.add("m.mesh", "MESH", {}, "mesh");
    CHECK_EQ(f.manager->loadAsync<TextAsset>(mesh).error().code(), ErrorCode::TypeMismatch);
    auto meshHandle = f.manager->loadAsync<MeshAsset>(mesh);
    f.pumpUntilIdle();
    CHECK(meshHandle.isReady() && meshHandle.get()->data == "MESH");
    CHECK_EQ(f.manager->loadAsync<TextAsset>(mesh).error().code(), ErrorCode::TypeMismatch);

    // Missing file, decoder failure, and failure propagation to dependents.
    AssetRecord ghost;
    ghost.path = VirtualPath::parse("/game/ghost.txt").value();
    ghost.uuid = idOf(ghost.path.str());
    ghost.type = "text";
    CHECK(f.registry->add(ghost).ok());
    const auto bad = f.add("bad.txt", "FAIL: broken");
    const auto user = f.add("user.txt", "USER", {bad});
    auto ghostH = f.manager->loadAsync<TextAsset>(ghost.uuid);
    auto userH = f.manager->loadAsync<TextAsset>(user);
    f.pumpUntilIdle();
    CHECK_EQ(ghostH.error().code(), ErrorCode::NotFound);
    CHECK_EQ(userH.error().code(), ErrorCode::DependencyFailed);
    CHECK_EQ(f.manager->state(bad), AssetState::Failed);
    CHECK(f.manager->stats().failed >= 3u);

    // Fixing the content recovers on the next load.
    CHECK(f.mem->addFile("bad.txt", "GOOD").ok());
    auto retry = f.manager->loadAsync<TextAsset>(user);
    f.pumpUntilIdle();
    CHECK(retry.isReady() && retry.get()->dependencyTexts.size() == 1u && retry.get()->dependencyTexts[0] == "GOOD");
}

void testBudgetsAndLru(TestContext& ctx) {
    Fixture f;
    f.manager->setBudget("tex", 100);
    std::vector<AssetUuid> ids;
    for (int i = 0; i < 6; ++i) {
        ids.push_back(f.add("t" + std::to_string(i) + ".tex", std::string(30, static_cast<char>('a' + i)), {}, "text", "tex"));
    }
    auto load = [&](int i) {
        auto h = f.manager->loadAsync<TextAsset>(ids[static_cast<std::size_t>(i)]);
        f.pumpUntilIdle();
        return h;
    };
    auto h0 = load(0);
    auto h1 = load(1);
    auto h2 = load(2);
    CHECK_EQ(f.manager->stats().bytesUsed, 90u);
    const std::uint64_t oldId2 = h2.id();
    h2.reset(); // t2 is now unreferenced (evictable)
    auto h3 = load(3);
    CHECK_EQ(f.manager->state(ids[2]), AssetState::Unloaded); // evicted to make room
    CHECK_EQ(f.manager->stats().bytesUsed, 90u);
    CHECK_EQ(f.loader->unloads.load(), 1);
    auto h4 = load(4); // nothing evictable: everything held => soft budget overflow, nothing referenced is evicted
    CHECK(h0.isReady() && h1.isReady() && h3.isReady() && h4.isReady());
    CHECK_EQ(f.manager->stats().bytesUsed, 120u);

    // LRU order among unreferenced assets: release h1 first, then h3 => h1 is evicted first.
    h1.reset();
    std::this_thread::sleep_for(1ms);
    h3.reset();
    f.manager->setBudget("tex", 95);
    CHECK_EQ(f.manager->state(ids[1]), AssetState::Unloaded);
    CHECK_EQ(f.manager->state(ids[3]), AssetState::Ready);
    CHECK_EQ(f.manager->stats().bytesUsed, 90u);
    f.manager->setBudget("tex", 1);
    CHECK_EQ(f.manager->state(ids[3]), AssetState::Unloaded);
    CHECK(h0.isReady() && h4.isReady()); // referenced: never evicted
    const auto stats = f.manager->budgetStats();
    bool found = false;
    for (const auto& s : stats) {
        if (s.name == "tex") {
            found = true;
            CHECK_EQ(s.evictions, 3u);
            CHECK_EQ(s.used, 60u);
            CHECK_EQ(s.peak, 120u);
        }
    }
    CHECK(found);

    // Reloading an evicted asset uses a recycled slot with a new generation.
    f.manager->setBudget("tex", 0);
    auto h2b = load(2);
    CHECK(h2b.isReady() && h2b.get()->text == std::string(30, 'c'));
    CHECK(h2b.id() != oldId2);

    // Dependencies held by a live dependent are never evicted.
    const auto base = f.add("dep.tex", std::string(50, 'd'), {}, "text", "deps");
    const auto top = f.add("top.mat", "TOP", {base});
    auto topH = f.manager->loadAsync<TextAsset>(top);
    f.pumpUntilIdle();
    f.manager->setBudget("deps", 1);
    CHECK_EQ(f.manager->state(base), AssetState::Ready);
    topH.reset();
    CHECK(f.manager->collectGarbage() >= 2u); // top, then its dependency
    CHECK_EQ(f.manager->state(base), AssetState::Unloaded);
    h0.reset();
    h4.reset();
    h2b.reset();
    f.manager->collectGarbage();
    CHECK_EQ(f.manager->stats().resident, 0u);
    CHECK_EQ(f.manager->stats().bytesUsed, 0u);
}

void testHardBudget(TestContext& ctx) {
    AssetManagerConfig cfg;
    cfg.hardBudgets = true;
    Fixture f(cfg);
    f.manager->setBudget("vram", 50);
    const auto a = f.add("a.tex", std::string(40, 'a'), {}, "text", "vram");
    const auto b = f.add("b.tex", std::string(30, 'b'), {}, "text", "vram");
    auto ha = f.manager->loadAsync<TextAsset>(a);
    f.pumpUntilIdle();
    auto hb = f.manager->loadAsync<TextAsset>(b);
    f.pumpUntilIdle();
    CHECK(ha.isReady());
    CHECK_EQ(hb.error().code(), ErrorCode::OutOfBudget);
    ha.reset();
    auto hb2 = f.manager->loadAsync<TextAsset>(b); // failed asset retried; a is evictable now
    f.pumpUntilIdle();
    CHECK(hb2.isReady());
    CHECK_EQ(f.manager->state(a), AssetState::Unloaded);
}

void testHotReload(TestContext& ctx) {
    TempDir tmp("hot_reload");
    tmp.writeFile("dev/hero.txt", "hero-v1");
    tmp.writeFile("dev/sword.txt", "sword-v1");
    Fixture f;
    CHECK(f.vfs->mount("/game", LocalDirMount::create(tmp.path() / "dev").value(), MountPriorities::DevLocal, "dev").ok());
    auto watcher = std::make_shared<MockFileWatcher>(100ms);
    CHECK(watcher->watch(tmp.path() / "dev").ok());
    f.manager->enableHotReload(watcher);

    AssetRecord hero;
    hero.path = VirtualPath::parse("/game/hero.txt").value();
    hero.uuid = idOf(hero.path.str());
    hero.type = "text";
    CHECK(f.registry->add(hero).ok());
    const auto sword = f.add("sword.txt", "unused-memory-copy"); // dev-local file wins over the memory mount
    std::vector<std::pair<AssetUuid, ErrorCode>> notifications;
    const auto sub = f.manager->onAssetReloaded([&](const AssetUuid& id, const Status& st) {
        notifications.emplace_back(id, st.code());
    });

    auto h = f.manager->loadBlocking<TextAsset>(hero.uuid).value();
    auto swordH = f.manager->loadBlocking<TextAsset>(sword).value();
    CHECK_EQ(swordH.get()->text, std::string("sword-v1"));
    const auto v1 = h.get();
    CHECK_EQ(v1->text, std::string("hero-v1"));
    CHECK_EQ(h.version(), 0u);
    const auto idBefore = h.id();

    // Concurrent readers must only ever observe complete versions during the swap.
    std::atomic<bool> stop{false};
    std::atomic<int> torn{0};
    std::thread reader([&] {
        while (!stop.load()) {
            auto snap = h.get();
            if (!snap || (snap->text != "hero-v1" && snap->text != "hero-v2" && snap->text != "hero-v3")) {
                torn.fetch_add(1);
            }
        }
    });

    // Save on disk -> watcher event -> debounce -> background decode -> atomic swap in pollCompleted.
    tmp.writeFile("dev/hero.txt", "hero-v2");
    watcher->inject(tmp.path() / "dev" / "hero.txt", FileChangeKind::Modified);
    watcher->inject(tmp.path() / "dev" / "hero.txt", FileChangeKind::Modified); // burst: one reload
    f.manager->pollCompleted(1ms);
    CHECK_EQ(h.get()->text, std::string("hero-v1")); // not yet: debounce window
    watcher->advance(100ms);
    f.pumpUntilIdle();
    CHECK_EQ(h.get()->text, std::string("hero-v2"));
    CHECK_EQ(h.version(), 1u);
    CHECK_EQ(h.id(), idBefore); // same handle, same slot
    CHECK_EQ(v1->text, std::string("hero-v1")); // old snapshot still alive
    CHECK_EQ(f.loader->unloads.load(), 1);    // manager released the old version
    CHECK(notifications.size() == 1u && notifications[0].first == hero.uuid && notifications[0].second == ErrorCode::Ok);

    // A broken save is rejected: previous version stays live, subscribers get the error.
    tmp.writeFile("dev/hero.txt", "FAIL half-written");
    watcher->inject(tmp.path() / "dev" / "hero.txt", FileChangeKind::Modified);
    watcher->advance(100ms);
    f.pumpUntilIdle();
    CHECK_EQ(h.get()->text, std::string("hero-v2"));
    CHECK(h.isReady());
    CHECK(notifications.size() == 2u && notifications[1].second == ErrorCode::Corrupt);
    CHECK_EQ(f.manager->stats().reloadFailures, 1u);

    // Manual reload; deletion events never drop the live version.
    tmp.writeFile("dev/hero.txt", "hero-v3");
    CHECK(f.manager->requestReload(hero.uuid).ok());
    f.pumpUntilIdle();
    CHECK_EQ(h.get()->text, std::string("hero-v3"));
    CHECK_EQ(h.version(), 2u);
    watcher->inject(tmp.path() / "dev" / "hero.txt", FileChangeKind::Removed);
    watcher->advance(100ms);
    f.pumpUntilIdle();
    CHECK_EQ(h.get()->text, std::string("hero-v3"));
    CHECK_EQ(f.manager->requestReload(AssetUuid::generateV4()).code(), ErrorCode::NotFound);

    // Unrelated / unknown files are ignored.
    watcher->inject(tmp.path() / "dev" / "unknown.txt", FileChangeKind::Modified);
    watcher->advance(100ms);
    f.pumpUntilIdle();
    CHECK_EQ(notifications.size(), 3u);
    stop = true;
    reader.join();
    CHECK_EQ(torn.load(), 0);
    CHECK_EQ(f.manager->stats().reloads, 2u);

    f.manager->unsubscribe(sub);
    f.manager->disableHotReload();
}

void testReloadCascadeAndRescan(TestContext& ctx) {
    Fixture f;
    auto watcher = std::make_shared<MockFileWatcher>(100ms);
    f.manager->enableHotReload(watcher);
    const auto albedo = f.add("albedo.tex", "albedo-v1");
    const auto normal = f.add("normal.tex", "normal-v1");
    const auto mat = f.add("hull.mat", "MAT", {albedo, normal});
    const auto prefab = f.add("ship.prefab", "PREFAB", {mat});
    std::vector<AssetUuid> reloaded;
    f.manager->onAssetReloaded([&](const AssetUuid& id, const Status& st) {
        if (st.ok()) {
            reloaded.push_back(id);
        }
    });
    auto prefabH = f.manager->loadBlocking<TextAsset>(prefab).value();
    auto matH = f.manager->find<TextAsset>(mat);
    auto albedoH = f.manager->find<TextAsset>(albedo);
    CHECK(matH.get()->dependencyTexts.size() == 2u && matH.get()->dependencyTexts[0] == "albedo-v1");

    // Reloading a texture rebuilds the material, then the prefab (transitive cascade).
    CHECK(f.mem->addFile("albedo.tex", "albedo-v2").ok());
    CHECK(f.manager->requestReload(albedo).ok());
    f.pumpUntilIdle();
    CHECK_EQ(albedoH.version(), 1u);
    CHECK_EQ(matH.version(), 1u);
    CHECK_EQ(prefabH.version(), 1u);
    CHECK(matH.get()->dependencyTexts[0] == "albedo-v2");
    CHECK(reloaded.size() == 3u && reloaded[0] == albedo && reloaded[1] == mat && reloaded[2] == prefab);
    CHECK_EQ(f.manager->find<TextAsset>(normal).version(), 0u); // siblings untouched

    // Watcher overflow: nothing tells which file changed, the rescan compares source stamps.
    reloaded.clear();
    CHECK(f.mem->addFile("normal.tex", "normal-v2").ok());
    watcher->inject("/anything", FileChangeKind::Overflow);
    watcher->advance(100ms);
    f.pumpUntilIdle();
    CHECK_EQ(f.manager->stats().rescans, 1u);
    CHECK_EQ(f.manager->find<TextAsset>(normal).version(), 1u);
    CHECK_EQ(albedoH.version(), 1u); // unchanged source => not reloaded by the rescan
    CHECK(matH.get()->dependencyTexts[1] == "normal-v2");
    CHECK_EQ(prefabH.version(), 2u);

    // Cascade can be disabled.
    AssetManagerConfig cfg;
    cfg.reloadDependents = false;
    Fixture g(cfg);
    const auto t1 = g.add("t.tex", "T1");
    const auto m1 = g.add("m.mat", "M", {t1});
    auto m1H = g.manager->loadBlocking<TextAsset>(m1).value();
    CHECK(g.mem->addFile("t.tex", "T2").ok());
    CHECK(g.manager->requestReload(t1).ok());
    g.pumpUntilIdle();
    CHECK_EQ(g.manager->find<TextAsset>(t1).version(), 1u);
    CHECK_EQ(m1H.version(), 0u);
}

void testMetaHotReload(TestContext& ctx) {
    TempDir tmp("meta_reload");
    TextMetaCodec codec;
    auto writeMeta = [&](const std::string& rel, const AssetMeta& m) {
        tmp.writeFile(rel, toString(codec.encode(m).value()));
    };
    const AssetUuid texA = AssetUuid::generateV4();
    const AssetUuid texB = AssetUuid::generateV4();
    const AssetUuid mat = AssetUuid::generateV4();
    tmp.writeFile("a.tex", "A");
    tmp.writeFile("b.tex", "B");
    tmp.writeFile("hull.mat", "HULL");
    writeMeta("a.tex.meta", AssetMeta{texA, "text", "textures", {}, {}});
    writeMeta("b.tex.meta", AssetMeta{texB, "text", "textures", {}, {}});
    writeMeta("hull.mat.meta", AssetMeta{mat, "text", "materials", {texA}, {{"shader", "pbr"}}});

    Fixture f;
    CHECK(f.vfs->mount("/game", LocalDirMount::create(tmp.path()).value(), MountPriorities::DevLocal, "dev").ok());
    const auto report = f.registry->scanMeta(*f.vfs, VirtualPath::parse("/game").value(), codec);
    CHECK_EQ(report.registered, 3u);
    auto watcher = std::make_shared<MockFileWatcher>(100ms);
    f.manager->enableHotReload(watcher);
    std::vector<std::pair<AssetUuid, ErrorCode>> notes;
    f.manager->onAssetReloaded([&](const AssetUuid& id, const Status& st) { notes.emplace_back(id, st.code()); });

    auto matH = f.manager->loadBlocking<TextAsset>(mat).value();
    CHECK(matH.get()->dependencyTexts.size() == 1u && matH.get()->dependencyTexts[0] == "A");

    // The artist swaps the texture and moves the material to another budget category in the .meta.
    writeMeta("hull.mat.meta", AssetMeta{mat, "text", "hero", {texB}, {{"shader", "toon"}}});
    watcher->inject(tmp.path() / "hull.mat.meta", FileChangeKind::Modified);
    watcher->advance(100ms);
    f.pumpUntilIdle();
    CHECK_EQ(f.manager->stats().metaReloads, 1u);
    CHECK_EQ(f.registry->find(mat)->properties.at("shader"), std::string("toon"));
    CHECK_EQ(matH.version(), 1u);
    CHECK(matH.get()->dependencyTexts.size() == 1u && matH.get()->dependencyTexts[0] == "B");
    CHECK_EQ(f.manager->state(texB), AssetState::Ready);
    bool hero = false;
    for (const auto& s : f.manager->budgetStats()) {
        hero = hero || (s.name == "hero" && s.used == 4u);
    }
    CHECK(hero);
    // The old dependency is no longer held by the material: collectable.
    CHECK(f.manager->collectGarbage() >= 1u);
    CHECK_EQ(f.manager->state(texA), AssetState::Unloaded);

    // A .meta introducing a cycle is rejected: registry restored, live version kept, subscribers told.
    writeMeta("b.tex.meta", AssetMeta{texB, "text", "textures", {mat}, {}});
    watcher->inject(tmp.path() / "b.tex.meta", FileChangeKind::Modified);
    watcher->advance(100ms);
    f.pumpUntilIdle();
    CHECK(f.registry->find(texB)->dependencies.empty());
    CHECK(!notes.empty() && notes.back().first == texB && notes.back().second == ErrorCode::DependencyCycle);
    CHECK(matH.isReady() && matH.get()->dependencyTexts[0] == "B");

    // A half-written .meta is ignored until a valid save arrives; changing the type is refused.
    tmp.writeFile("hull.mat.meta", "# cypakyr-meta 1\nuuid = ");
    watcher->inject(tmp.path() / "hull.mat.meta", FileChangeKind::Modified);
    watcher->advance(100ms);
    f.pumpUntilIdle();
    CHECK_EQ(f.registry->find(mat)->type, std::string("text"));
    writeMeta("hull.mat.meta", AssetMeta{mat, "mesh", "hero", {}, {}});
    watcher->inject(tmp.path() / "hull.mat.meta", FileChangeKind::Modified);
    watcher->advance(100ms);
    f.pumpUntilIdle();
    CHECK(!notes.empty() && notes.back().first == mat && notes.back().second == ErrorCode::TypeMismatch);
    CHECK(matH.isReady() && matH.get()->text == "HULL");

    // A brand new .meta registers a new asset that can be loaded right away.
    const AssetUuid fresh = AssetUuid::generateV4();
    tmp.writeFile("new.tex", "NEW");
    writeMeta("new.tex.meta", AssetMeta{fresh, "text", "textures", {}, {}});
    watcher->inject(tmp.path() / "new.tex.meta", FileChangeKind::Added);
    watcher->advance(100ms);
    f.pumpUntilIdle();
    CHECK(f.registry->find(fresh).has_value());
    CHECK(f.manager->loadBlocking<TextAsset>(fresh).ok());
}

void testHandlesAndShutdown(TestContext& ctx) {
    std::shared_ptr<const TextAsset> survivor;
    AssetHandle<TextAsset> outlives;
    {
        Fixture f;
        const auto a = f.add("a.txt", "AAA");
        auto h = f.manager->loadBlocking<TextAsset>(a).value();
        CHECK_EQ(h.refCount(), 1u);
        {
            AssetHandle<TextAsset> copy = h;
            CHECK_EQ(h.refCount(), 2u);
            AssetHandle<TextAsset> moved = std::move(copy);
            CHECK_EQ(h.refCount(), 2u);
            CHECK(moved == h);
            CHECK(!copy.isValid());
        }
        CHECK_EQ(h.refCount(), 1u);
        CHECK(h.uuid() == a);
        CHECK(h.id() != 0u);
        AssetHandle<TextAsset> empty;
        CHECK(!empty.isValid() && !empty && empty.get() == nullptr && empty.id() == 0u);
        CHECK_EQ(empty.error().code(), ErrorCode::NotFound);
        survivor = h.get();
        outlives = h;

        // Many concurrent loads, finalize strictly on the main thread under a tiny time budget.
        std::vector<AssetHandle<TextAsset>> handles;
        for (int i = 0; i < 200; ++i) {
            handles.push_back(f.manager->loadAsync<TextAsset>(f.add("many/" + std::to_string(i), "M" + std::to_string(i))));
        }
        f.pumpUntilIdle();
        bool allReady = true;
        for (int i = 0; i < 200; ++i) {
            allReady = allReady && handles[static_cast<std::size_t>(i)].isReady() &&
                       handles[static_cast<std::size_t>(i)].get()->text == "M" + std::to_string(i);
        }
        CHECK(allReady);
        CHECK_EQ(f.loader->finalizeOffMain.load(), 0);
        // Destroying the manager with loads in flight must neither crash nor leak.
        for (int i = 0; i < 50; ++i) {
            (void)f.manager->loadAsync<TextAsset>(f.add("late/" + std::to_string(i), "L"));
        }
    }
    CHECK(!outlives.isValid());
    CHECK(outlives.get() == nullptr);
    CHECK_EQ(outlives.state(), AssetState::Unloaded);
    CHECK(survivor && survivor->text == "AAA"); // snapshots outlive everything
    outlives.reset();
    CHECK_EQ(std::string(toString(AssetState::Ready)), std::string("Ready"));
}

} // namespace

int main() {
    TestContext ctx;
    TestIo testIo; // the suites' queues run on its threads
    testMetaCodec(ctx);
    testRegistryGraph(ctx);
    testDependencyGraphLoading(ctx);
    testFailures(ctx);
    testBudgetsAndLru(ctx);
    testHardBudget(ctx);
    testHotReload(ctx);
    testReloadCascadeAndRescan(ctx);
    testMetaHotReload(ctx);
    testHandlesAndShutdown(ctx);
    return ctx.summary("AssetManagerRegression");
}
