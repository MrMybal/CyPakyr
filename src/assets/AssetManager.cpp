// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "Trace.h"
#include "cypakyr/assets/AssetManager.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <limits>
#include <map>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace cypakyr {

const char* toString(AssetState state) noexcept {
    switch (state) {
    case AssetState::Unloaded: return "Unloaded";
    case AssetState::Loading: return "Loading";
    case AssetState::Ready: return "Ready";
    case AssetState::Failed: return "Failed";
    }
    return "Unknown";
}

namespace {

constexpr std::uint32_t kEphemeralIndex = std::numeric_limits<std::uint32_t>::max();

struct SlotInfo {
    std::shared_ptr<IAssetLoaderBase> loader;
    AssetRecord record;
    std::vector<detail::AssetHandleBase> deps;         ///< keeps dependencies resident while this asset is
    std::vector<detail::AssetHandleBase> previousDeps; ///< old dependencies kept alive during a reload
    std::uint64_t charged = 0;
    std::string chargedCategory;
    IoRequestId ioId = 0;
    bool reloadInFlight = false;
    bool reloadAgain = false;
    std::optional<FileStat> sourceStamp; ///< stat of the source taken just before the read of the live version
};

struct Completion {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    bool reload = false;
    Status status;
    std::shared_ptr<void> decoded;
    std::shared_ptr<const ByteBuffer> bytes;
    std::shared_ptr<IAssetLoaderBase> loader;
    std::shared_ptr<const AssetRecord> record;
    std::optional<FileStat> stamp;
};

struct PendingUnload {
    std::shared_ptr<IAssetLoaderBase> loader;
    AssetUuid uuid;
    std::shared_ptr<void> data;
};

enum class Outcome { Finalized, Deferred, Dropped, Failed };

bool sameStamp(const std::optional<FileStat>& a, const Result<FileStat>& b) {
    return a.has_value() && b.ok() && a->size == b->size && a->modifiedTicks == b->modifiedTicks &&
           a->isDirectory == b->isDirectory;
}

} // namespace

struct AssetManager::Impl {
    std::shared_ptr<Vfs> vfs;
    std::shared_ptr<AsyncIoQueue> io;
    std::shared_ptr<AssetRegistry> registry;
    AssetManagerConfig config;

    mutable std::mutex mutex; // slots, infos, map, loaders, subscribers, stats
    std::unordered_map<std::string, std::shared_ptr<IAssetLoaderBase>> loaders;
    std::vector<std::shared_ptr<detail::AssetSlot>> slots;
    std::vector<SlotInfo> infos;
    std::vector<std::uint32_t> freeList;
    std::unordered_map<AssetUuid, std::uint32_t> byUuid;
    std::map<std::string, std::unordered_set<std::uint32_t>, std::less<>> chargedByCategory;
    std::shared_ptr<std::atomic<std::uint64_t>> clock = std::make_shared<std::atomic<std::uint64_t>>(0);
    MemoryBudget budget;
    std::map<AssetSubscriptionId, AssetReloadCallback> subscribers;
    AssetSubscriptionId nextSubscription = 1;
    std::shared_ptr<IFileWatcher> watcher;
    std::size_t evictions = 0;
    std::size_t reloads = 0;
    std::size_t reloadFailures = 0;
    std::size_t metaReloads = 0;
    std::size_t rescans = 0;
    bool shuttingDown = false;
    std::vector<PendingUnload> unloadQueue;                     // flushed outside the lock
    std::vector<std::pair<AssetUuid, Status>> notifyQueue;     // flushed outside the lock

    // Worker -> main thread hand-off.
    mutable std::mutex completionMutex;
    std::condition_variable inflightCv;
    std::deque<Completion> completions;
    std::size_t inflight = 0;

    std::deque<Completion> backlog; // main thread only: deferred (waiting for deps) or out of time budget

    // ---- helpers (mutex held) ------------------------------------------------------------------------------

    detail::AssetHandleBase ephemeralFailed(const AssetUuid& uuid, const void* typeKey, Status st) {
        auto slot = std::make_shared<detail::AssetSlot>();
        slot->uuid = uuid;
        slot->typeKey = typeKey;
        slot->index = kEphemeralIndex;
        slot->clock = clock;
        slot->setError(std::move(st));
        slot->state.store(AssetState::Failed, std::memory_order_release);
        return detail::AssetHandleBase(slot, slot->generation.load());
    }

    std::uint32_t allocSlotLocked(const AssetUuid& uuid, const void* typeKey) {
        std::uint32_t index;
        std::uint32_t generation = 1;
        if (!freeList.empty()) {
            index = freeList.back();
            freeList.pop_back();
            generation = slots[index]->generation.load(std::memory_order_acquire);
        } else {
            index = static_cast<std::uint32_t>(slots.size());
            slots.emplace_back();
            infos.emplace_back();
        }
        // A fresh slot object per residency: stale handles keep the old object (with a bumped generation).
        auto slot = std::make_shared<detail::AssetSlot>();
        slot->uuid = uuid;
        slot->typeKey = typeKey;
        slot->index = index;
        slot->generation.store(generation, std::memory_order_release);
        slot->clock = clock;
        slots[index] = std::move(slot);
        infos[index] = SlotInfo{};
        byUuid[uuid] = index;
        return index;
    }

    void chargeLocked(std::uint32_t index, std::uint64_t cost) {
        releaseChargeLocked(index);
        SlotInfo& info = infos[index];
        info.charged = cost;
        info.chargedCategory = info.record.category;
        budget.charge(info.chargedCategory, cost);
        chargedByCategory[info.chargedCategory].insert(index);
    }

    void releaseChargeLocked(std::uint32_t index) {
        SlotInfo& info = infos[index];
        if (info.charged == 0 && info.chargedCategory.empty()) {
            return;
        }
        budget.release(info.chargedCategory, info.charged);
        if (auto it = chargedByCategory.find(info.chargedCategory); it != chargedByCategory.end()) {
            it->second.erase(index);
        }
        info.charged = 0;
        info.chargedCategory.clear();
    }

    void failLocked(std::uint32_t index, Status st) {
        auto& slot = slots[index];
        slot->setError(std::move(st));
        slot->state.store(AssetState::Failed, std::memory_order_release);
        infos[index].deps.clear();
        infos[index].previousDeps.clear();
        infos[index].ioId = 0;
    }

    void evictLocked(std::uint32_t index) {
        CYPAKYR_TRACE_SCOPE("CyPakyr.AssetManager.evict");
        auto slot = slots[index];
        SlotInfo& info = infos[index];
        if (auto data = slot->exchangeData(nullptr)) {
            unloadQueue.push_back(PendingUnload{info.loader, slot->uuid, std::move(data)});
        }
        const std::string category = info.chargedCategory.empty() ? info.record.category : info.chargedCategory;
        releaseChargeLocked(index);
        budget.recordEviction(category);
        ++evictions;
        if (info.ioId != 0) {
            io->cancel(info.ioId);
        }
        info = SlotInfo{}; // releases dependency handles
        slot->state.store(AssetState::Unloaded, std::memory_order_release);
        slot->generation.fetch_add(1, std::memory_order_acq_rel);
        const auto it = byUuid.find(slot->uuid);
        if (it != byUuid.end() && it->second == index) {
            byUuid.erase(it);
        }
        freeList.push_back(index);
    }

    bool isEvictable(std::uint32_t index) const {
        const auto& slot = slots[index]; // freed slots are Unloaded, hence never evictable
        const AssetState st = slot->state.load(std::memory_order_acquire);
        return slot->refCount.load(std::memory_order_acquire) == 0 &&
               (st == AssetState::Ready || st == AssetState::Failed) && !infos[index].reloadInFlight;
    }

    /// Evicts unreferenced assets of `category`, least recently used first, until it fits its quota.
    /// Only the category's charged slots are examined: O(m log m) for m resident assets of that category.
    void enforceBudgetLocked(const std::string& category) {
        if (budget.quota(category) == 0) {
            return;
        }
        for (;;) {
            if (budget.overflow(category) == 0) {
                return;
            }
            const auto it = chargedByCategory.find(category);
            if (it == chargedByCategory.end()) {
                return;
            }
            std::vector<std::pair<std::uint64_t, std::uint32_t>> candidates;
            candidates.reserve(it->second.size());
            for (const std::uint32_t index : it->second) {
                if (isEvictable(index)) {
                    candidates.emplace_back(slots[index]->lastUse.load(std::memory_order_relaxed), index);
                }
            }
            if (candidates.empty()) {
                return; // everything left is referenced: never evict what someone holds
            }
            std::sort(candidates.begin(), candidates.end());
            for (const auto& [lastUse, index] : candidates) {
                (void)lastUse;
                if (budget.overflow(category) == 0) {
                    return;
                }
                if (isEvictable(index)) {
                    evictLocked(index); // may release dependency handles => another pass can evict them
                }
            }
        }
    }

    void submitReadLocked(std::uint32_t index, IoPriority priority, bool reload) {
        auto& slot = slots[index];
        SlotInfo& info = infos[index];
        const std::uint32_t generation = slot->generation.load(std::memory_order_acquire);
        auto loader = info.loader;
        auto record = std::make_shared<const AssetRecord>(info.record);
        // Stat *before* reading: if the file changes after this point, the stamp is older than the data and a
        // later rescan reloads it (never the opposite).
        std::optional<FileStat> stamp;
        if (auto st = vfs->stat(record->path)) {
            stamp = *st;
        }
        {
            std::lock_guard lock(completionMutex);
            ++inflight;
        }
        auto id = io->readFile(record->path, priority,
                               [this, index, generation, reload, loader, record, stamp](IoResult& r) {
            Completion c;
            c.index = index;
            c.generation = generation;
            c.reload = reload;
            c.loader = loader;
            c.record = record;
            c.stamp = stamp;
            c.status = r.status;
            if (r.status.ok()) {
                c.bytes = std::make_shared<const ByteBuffer>(std::move(r.data));
                AssetLoadContext ctx{*record, *c.bytes, reload, nullptr};
                try {
                    CYPAKYR_TRACE_SCOPE("CyPakyr.AssetManager.decode");
                    auto decoded = loader->decodeErased(ctx);
                    if (decoded) {
                        c.decoded = std::move(decoded).value();
                    } else {
                        c.status = decoded.status();
                    }
                } catch (const std::exception& e) {
                    c.status = Status(ErrorCode::Internal, std::string("loader threw: ") + e.what());
                } catch (...) {
                    c.status = Status(ErrorCode::Internal, "loader threw");
                }
            }
            // Notify under the lock: the destructor may free `this` as soon as it observes inflight == 0.
            std::lock_guard lock(completionMutex);
            completions.push_back(std::move(c));
            --inflight;
            inflightCv.notify_all();
        });
        if (!id) {
            {
                std::lock_guard lock(completionMutex);
                --inflight;
                inflightCv.notify_all();
            }
            if (reload) {
                ++reloadFailures;
                notifyQueue.emplace_back(slots[index]->uuid, id.status());
                finishReloadLocked(index);
            } else {
                failLocked(index, id.status());
            }
            return;
        }
        infos[index].ioId = *id;
    }

    std::vector<detail::AssetHandleBase> acquireDepsLocked(const std::vector<AssetUuid>& deps, IoPriority priority) {
        std::vector<detail::AssetHandleBase> held;
        held.reserve(deps.size());
        for (const auto& dep : deps) {
            held.push_back(acquireLocked(dep, nullptr, priority, true));
        }
        return held;
    }

    void startLoadLocked(std::uint32_t index, IoPriority priority) {
        slots[index]->setError(Status::success());
        slots[index]->state.store(AssetState::Loading, std::memory_order_release);
        infos[index].deps.clear();
        auto order = registry->dependencyOrder(slots[index]->uuid);
        if (!order) {
            failLocked(index, order.status());
            return;
        }
        // Copy: acquireLocked may grow `infos` and invalidate references into it.
        const std::vector<AssetUuid> deps = infos[index].record.dependencies;
        auto held = acquireDepsLocked(deps, priority);
        infos[index].deps = std::move(held);
        submitReadLocked(index, priority, false);
    }

    detail::AssetHandleBase acquireLocked(const AssetUuid& uuid, const void* typeKey, IoPriority priority, bool load) {
        if (const auto it = byUuid.find(uuid); it != byUuid.end()) {
            const std::uint32_t index = it->second;
            auto slot = slots[index];
            if (typeKey != nullptr && slot->typeKey != typeKey) {
                return load ? ephemeralFailed(uuid, typeKey, Status(ErrorCode::TypeMismatch, "asset type mismatch"))
                            : detail::AssetHandleBase();
            }
            detail::AssetHandleBase handle(slot, slot->generation.load(std::memory_order_acquire));
            if (load && slot->state.load(std::memory_order_acquire) == AssetState::Failed && !shuttingDown) {
                restartLocked(index, priority);
            }
            return handle;
        }
        if (!load) {
            return {};
        }
        if (shuttingDown) {
            return ephemeralFailed(uuid, typeKey, Status(ErrorCode::Cancelled, "asset manager is shutting down"));
        }
        auto record = registry->find(uuid);
        if (!record) {
            return ephemeralFailed(uuid, typeKey, Status(ErrorCode::NotFound, "unknown asset " + uuid.toString()));
        }
        const auto loaderIt = loaders.find(record->type);
        if (loaderIt == loaders.end()) {
            return ephemeralFailed(uuid, typeKey,
                                   Status(ErrorCode::Unsupported, "no loader registered for type '" + record->type + "'"));
        }
        if (typeKey != nullptr && loaderIt->second->typeKey() != typeKey) {
            return ephemeralFailed(uuid, typeKey, Status(ErrorCode::TypeMismatch, "asset type mismatch"));
        }
        const std::uint32_t index = allocSlotLocked(uuid, loaderIt->second->typeKey());
        infos[index].loader = loaderIt->second;
        infos[index].record = std::move(*record);
        auto slot = slots[index];
        detail::AssetHandleBase handle(slot, slot->generation.load(std::memory_order_acquire));
        startLoadLocked(index, priority);
        return handle;
    }

    /// Re-reads the registry record of a resident asset (path, dependencies, category, properties).
    Status refreshRecordLocked(std::uint32_t index) {
        const AssetUuid uuid = slots[index]->uuid;
        auto record = registry->find(uuid);
        if (!record) {
            return Status(ErrorCode::NotFound, "asset no longer registered");
        }
        const auto loaderIt = loaders.find(record->type);
        if (loaderIt == loaders.end() || loaderIt->second->typeKey() != slots[index]->typeKey) {
            return Status(ErrorCode::TypeMismatch, "asset type changed to '" + record->type + "'");
        }
        auto order = registry->dependencyOrder(uuid);
        if (!order) {
            return order.status();
        }
        if (record->dependencies != infos[index].record.dependencies) {
            auto held = acquireDepsLocked(record->dependencies, IoPriority::High); // may grow `infos`
            infos[index].previousDeps = std::move(infos[index].deps);
            infos[index].deps = std::move(held);
        }
        infos[index].loader = loaderIt->second;
        infos[index].record = std::move(*record);
        return Status::success();
    }

    void restartLocked(std::uint32_t index, IoPriority priority) {
        auto record = registry->find(slots[index]->uuid);
        if (!record) {
            failLocked(index, Status(ErrorCode::NotFound, "asset no longer registered"));
            return;
        }
        const auto loaderIt = loaders.find(record->type);
        if (loaderIt == loaders.end() || loaderIt->second->typeKey() != slots[index]->typeKey) {
            failLocked(index, Status(ErrorCode::Unsupported, "no compatible loader for type '" + record->type + "'"));
            return;
        }
        infos[index].loader = loaderIt->second;
        infos[index].record = std::move(*record);
        startLoadLocked(index, priority);
    }

    void requestReloadLocked(std::uint32_t index) {
        switch (slots[index]->state.load(std::memory_order_acquire)) {
        case AssetState::Ready: {
            if (infos[index].reloadInFlight) {
                infos[index].reloadAgain = true;
                return;
            }
            Status st = refreshRecordLocked(index);
            if (!st.ok()) {
                ++reloadFailures;
                notifyQueue.emplace_back(slots[index]->uuid, std::move(st));
                return;
            }
            infos[index].reloadInFlight = true;
            infos[index].reloadAgain = false;
            submitReadLocked(index, IoPriority::High, true);
            return;
        }
        case AssetState::Failed: restartLocked(index, IoPriority::High); return; // a fixed file recovers the asset
        default: return;                                                          // Loading: will read fresh data
        }
    }

    void finishReloadLocked(std::uint32_t index) {
        SlotInfo& info = infos[index];
        info.reloadInFlight = false;
        info.previousDeps.clear();
        if (info.reloadAgain) {
            info.reloadAgain = false;
            requestReloadLocked(index);
        }
    }

    /// Reloads every Ready asset that directly depends on `uuid` (their own reload cascades further).
    void reloadDependentsLocked(const AssetUuid& uuid, std::uint32_t self) {
        std::vector<std::uint32_t> dependents;
        for (const auto& [id, index] : byUuid) {
            (void)id;
            if (index == self || slots[index]->state.load(std::memory_order_acquire) != AssetState::Ready) {
                continue;
            }
            for (const auto& dep : infos[index].deps) {
                if (dep.uuid() == uuid) {
                    dependents.push_back(index);
                    break;
                }
            }
        }
        for (const std::uint32_t index : dependents) {
            requestReloadLocked(index);
        }
    }

    /// Watcher overflow: events were lost, so compare every resident asset with its source stamp.
    void rescanLocked() {
        ++rescans;
        std::vector<std::uint32_t> stale;
        for (const auto& [id, index] : byUuid) {
            (void)id;
            if (slots[index]->state.load(std::memory_order_acquire) != AssetState::Ready || infos[index].reloadInFlight) {
                continue;
            }
            if (!sameStamp(infos[index].sourceStamp, vfs->stat(infos[index].record.path))) {
                stale.push_back(index);
            }
        }
        for (const std::uint32_t index : stale) {
            requestReloadLocked(index);
        }
    }

    void flushUnloads() {
        std::vector<PendingUnload> pending;
        {
            std::lock_guard lock(mutex);
            pending.swap(unloadQueue);
        }
        for (auto& p : pending) {
            if (p.loader && p.data) {
                p.loader->onUnloadErased(p.uuid, p.data.get());
            }
        }
    }

    void flushNotifications() {
        std::vector<std::pair<AssetUuid, Status>> pending;
        std::vector<AssetReloadCallback> callbacks;
        {
            std::lock_guard lock(mutex);
            pending.swap(notifyQueue);
            if (pending.empty()) {
                return;
            }
            for (const auto& [id, cb] : subscribers) {
                (void)id;
                callbacks.push_back(cb);
            }
        }
        for (const auto& [uuid, st] : pending) {
            for (auto& cb : callbacks) {
                cb(uuid, st);
            }
        }
    }

    Outcome process(Completion& c) {
        CYPAKYR_TRACE_SCOPE("CyPakyr.AssetManager.finalize");
        AssetUuid uuid;
        {
            std::lock_guard lock(mutex);
            if (c.index >= slots.size() || slots[c.index]->generation.load(std::memory_order_acquire) != c.generation ||
                shuttingDown) {
                return Outcome::Dropped;
            }
            auto& slot = slots[c.index];
            SlotInfo& info = infos[c.index];
            uuid = slot->uuid;
            if (!c.reload && slot->state.load(std::memory_order_acquire) != AssetState::Loading) {
                return Outcome::Dropped;
            }
            info.ioId = 0;
            if (c.status.ok()) {
                for (const auto& dep : info.deps) {
                    const AssetState ds = dep.state();
                    if (ds == AssetState::Failed) {
                        c.status = Status(ErrorCode::DependencyFailed,
                                          "dependency " + dep.uuid().toString() + " failed: " + dep.error().toString());
                        break;
                    }
                    if (ds != AssetState::Ready) {
                        return Outcome::Deferred;
                    }
                }
            }
            if (!c.status.ok()) {
                if (c.reload) {
                    ++reloadFailures;
                    notifyQueue.emplace_back(uuid, c.status);
                    finishReloadLocked(c.index);
                } else {
                    failLocked(c.index, c.status);
                }
            }
        }
        if (!c.status.ok()) {
            flushNotifications();
            return Outcome::Failed;
        }

        AssetLoadContext ctx{*c.record, *c.bytes, c.reload,
                             [this](const AssetUuid& id, const void* typeKey) -> std::shared_ptr<void> {
                                 std::lock_guard lock(mutex);
                                 const auto it = byUuid.find(id);
                                 if (it == byUuid.end()) {
                                     return nullptr;
                                 }
                                 const auto& s = slots[it->second];
                                 if (s->typeKey != typeKey || s->state.load() != AssetState::Ready) {
                                     return nullptr;
                                 }
                                 return s->data();
                             }};
        Status st;
        try {
            st = c.loader->finalizeErased(c.decoded.get(), ctx);
        } catch (const std::exception& e) {
            st = Status(ErrorCode::Internal, std::string("finalize threw: ") + e.what());
        } catch (...) {
            st = Status(ErrorCode::Internal, "finalize threw");
        }

        {
            std::lock_guard lock(mutex);
            if (slots[c.index]->generation.load(std::memory_order_acquire) != c.generation) {
                return Outcome::Dropped;
            }
            auto slot = slots[c.index];
            if (!st.ok()) {
                c.status = st;
                if (c.reload) {
                    ++reloadFailures;
                    notifyQueue.emplace_back(uuid, st);
                    finishReloadLocked(c.index);
                } else {
                    failLocked(c.index, st);
                }
            } else {
                const std::uint64_t cost = c.loader->memoryCostErased(c.decoded.get(), c.bytes->size());
                auto old = slot->exchangeData(c.decoded);
                if (old) {
                    unloadQueue.push_back(PendingUnload{infos[c.index].loader, uuid, std::move(old)});
                }
                chargeLocked(c.index, cost);
                infos[c.index].sourceStamp = c.stamp;
                slot->setError(Status::success());
                slot->state.store(AssetState::Ready, std::memory_order_release);
                slot->touch();
                if (c.reload) {
                    slot->version.fetch_add(1, std::memory_order_acq_rel);
                    ++reloads;
                    notifyQueue.emplace_back(uuid, Status::success());
                    finishReloadLocked(c.index);
                    if (config.reloadDependents) {
                        reloadDependentsLocked(uuid, c.index);
                    }
                }
                const std::string category = infos[c.index].chargedCategory;
                enforceBudgetLocked(category);
                if (config.hardBudgets && budget.overflow(category) > 0 &&
                    slot->generation.load(std::memory_order_acquire) == c.generation) {
                    // Even after evicting every unreferenced asset the category does not fit.
                    if (auto data = slot->exchangeData(nullptr)) {
                        unloadQueue.push_back(PendingUnload{infos[c.index].loader, uuid, std::move(data)});
                    }
                    releaseChargeLocked(c.index);
                    c.status = Status(ErrorCode::OutOfBudget, "category '" + category + "' is over budget");
                    if (c.reload && !notifyQueue.empty() && notifyQueue.back().first == uuid) {
                        notifyQueue.back().second = c.status;
                    }
                    failLocked(c.index, c.status);
                }
            }
        }
        flushUnloads();
        flushNotifications();
        return c.status.ok() ? Outcome::Finalized : Outcome::Failed;
    }

    /// A "<asset>.meta" changed on disk: update the registry, then reload the asset if it is resident.
    void handleMetaChange(const VirtualPath& metaPath) {
        const IMetaCodec& codec = *config.metaCodec;
        auto bytes = vfs->readAll(metaPath);
        if (!bytes) {
            return;
        }
        auto meta = codec.decode(*bytes);
        if (!meta) {
            return; // half-written or invalid .meta: keep the current record until a valid save arrives
        }
        const std::string& p = metaPath.str();
        auto assetPath = VirtualPath::parse(std::string_view(p).substr(0, p.size() - 5));
        if (!assetPath) {
            return;
        }
        const auto previous = registry->find(meta->uuid);
        if (!registry->addOrReplace(AssetRecord::fromMeta(*meta, std::move(assetPath).value())).ok()) {
            return;
        }
        if (auto order = registry->dependencyOrder(meta->uuid); !order) {
            // The new dependencies would create a cycle (or dangle): restore the previous record.
            if (previous) {
                (void)registry->addOrReplace(*previous);
            } else {
                registry->remove(meta->uuid);
            }
            std::lock_guard lock(mutex);
            notifyQueue.emplace_back(meta->uuid, order.status());
            return;
        }
        std::lock_guard lock(mutex);
        ++metaReloads;
        if (const auto it = byUuid.find(meta->uuid); it != byUuid.end()) {
            requestReloadLocked(it->second);
        }
    }

    void pumpHotReload() {
        std::shared_ptr<IFileWatcher> w;
        {
            std::lock_guard lock(mutex);
            w = watcher;
        }
        if (!w) {
            return;
        }
        std::vector<FileChangeEvent> events;
        w->poll(events);
        bool overflow = false;
        for (const auto& e : events) {
            if (e.kind == FileChangeKind::Overflow) {
                overflow = true;
                continue;
            }
            if (e.kind == FileChangeKind::Removed) {
                continue; // keep the last good version alive
            }
            for (const auto& vp : vfs->virtualPathsFromNative(e.path)) {
                if (vp.extension() == ".meta") {
                    handleMetaChange(vp);
                    continue;
                }
                const auto uuid = registry->findByPath(vp);
                if (!uuid) {
                    continue;
                }
                std::lock_guard lock(mutex);
                const auto it = byUuid.find(*uuid);
                if (it != byUuid.end()) {
                    requestReloadLocked(it->second);
                }
            }
        }
        if (overflow) {
            std::lock_guard lock(mutex);
            rescanLocked();
        }
        flushNotifications();
    }
};

// -------------------------------------------------------------------------------------------------------------

AssetManager::AssetManager(std::shared_ptr<Vfs> vfs, std::shared_ptr<AsyncIoQueue> io,
                           std::shared_ptr<AssetRegistry> registry, AssetManagerConfig config)
    : impl_(std::make_unique<Impl>()) {
    impl_->vfs = std::move(vfs);
    impl_->io = std::move(io);
    impl_->registry = registry ? std::move(registry) : std::make_shared<AssetRegistry>();
    impl_->config = std::move(config);
    if (!impl_->config.metaCodec) {
        impl_->config.metaCodec = std::make_shared<TextMetaCodec>();
    }
}

AssetManager::~AssetManager() {
    {
        std::lock_guard lock(impl_->mutex);
        impl_->shuttingDown = true;
        for (auto& info : impl_->infos) {
            if (info.ioId != 0) {
                impl_->io->cancel(info.ioId);
            }
        }
    }
    {
        std::unique_lock lock(impl_->completionMutex);
        impl_->inflightCv.wait(lock, [&] { return impl_->inflight == 0; });
        impl_->completions.clear();
    }
    impl_->backlog.clear();
    {
        std::lock_guard lock(impl_->mutex);
        for (std::uint32_t i = 0; i < impl_->slots.size(); ++i) {
            auto& slot = impl_->slots[i];
            if (!slot) {
                continue;
            }
            if (auto data = slot->exchangeData(nullptr)) {
                impl_->unloadQueue.push_back(PendingUnload{impl_->infos[i].loader, slot->uuid, std::move(data)});
            }
            impl_->infos[i].deps.clear();
            impl_->infos[i].previousDeps.clear();
            slot->state.store(AssetState::Unloaded, std::memory_order_release);
            slot->generation.fetch_add(1, std::memory_order_acq_rel); // outstanding handles become invalid
        }
        impl_->notifyQueue.clear();
    }
    impl_->flushUnloads();
}

Status AssetManager::registerLoaderErased(std::shared_ptr<IAssetLoaderBase> loader) {
    if (!loader) {
        return Status(ErrorCode::InvalidArgument, "null loader");
    }
    const std::string type(loader->typeName());
    if (!isValidAssetIdentifier(type)) {
        return Status(ErrorCode::InvalidArgument, "invalid loader type name");
    }
    std::lock_guard lock(impl_->mutex);
    if (!impl_->loaders.emplace(type, std::move(loader)).second) {
        return Status(ErrorCode::AlreadyExists, "a loader is already registered for '" + type + "'");
    }
    return Status::success();
}

detail::AssetHandleBase AssetManager::acquire(const AssetUuid& uuid, const void* typeKey, IoPriority priority,
                                              bool load) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AssetManager.acquire");
    detail::AssetHandleBase handle;
    {
        std::lock_guard lock(impl_->mutex);
        handle = impl_->acquireLocked(uuid, typeKey, priority, load);
    }
    impl_->flushUnloads();
    return handle;
}

std::size_t AssetManager::pollCompleted(std::chrono::microseconds budget) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AssetManager.pollCompleted");
    const auto start = std::chrono::steady_clock::now();
    impl_->pumpHotReload();
    std::deque<Completion> work;
    work.swap(impl_->backlog);
    {
        std::lock_guard lock(impl_->completionMutex);
        for (auto& c : impl_->completions) {
            work.push_back(std::move(c));
        }
        impl_->completions.clear();
    }
    std::size_t finalized = 0;
    std::size_t processed = 0;
    bool progress = true;
    while (!work.empty() && progress) {
        progress = false;
        std::deque<Completion> deferred;
        while (!work.empty()) {
            if (processed > 0 && std::chrono::steady_clock::now() - start > budget) {
                break;
            }
            Completion c = std::move(work.front());
            work.pop_front();
            const Outcome outcome = impl_->process(c);
            if (outcome == Outcome::Deferred) {
                deferred.push_back(std::move(c));
                continue;
            }
            ++processed;
            progress = true;
            if (outcome == Outcome::Finalized) {
                ++finalized;
            }
        }
        // Out of time: keep the untouched items first, then the deferred ones.
        for (auto& c : deferred) {
            work.push_back(std::move(c));
        }
        if (processed > 0 && std::chrono::steady_clock::now() - start > budget) {
            break;
        }
    }
    impl_->backlog = std::move(work);
    impl_->flushNotifications();
    return finalized;
}

bool AssetManager::isIdle() const {
    std::lock_guard lock(impl_->completionMutex);
    return impl_->inflight == 0 && impl_->completions.empty() && impl_->backlog.empty();
}

AssetState AssetManager::state(const AssetUuid& uuid) const {
    std::lock_guard lock(impl_->mutex);
    const auto it = impl_->byUuid.find(uuid);
    return it == impl_->byUuid.end() ? AssetState::Unloaded
                                     : impl_->slots[it->second]->state.load(std::memory_order_acquire);
}

Status AssetManager::requestReload(const AssetUuid& uuid) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AssetManager.requestReload");
    {
        std::lock_guard lock(impl_->mutex);
        const auto it = impl_->byUuid.find(uuid);
        if (it == impl_->byUuid.end()) {
            return Status(ErrorCode::NotFound, "asset not loaded");
        }
        impl_->requestReloadLocked(it->second);
    }
    impl_->flushNotifications();
    return Status::success();
}

void AssetManager::enableHotReload(std::shared_ptr<IFileWatcher> watcher) {
    std::lock_guard lock(impl_->mutex);
    impl_->watcher = std::move(watcher);
}

void AssetManager::disableHotReload() {
    std::lock_guard lock(impl_->mutex);
    impl_->watcher.reset();
}

AssetSubscriptionId AssetManager::onAssetReloaded(AssetReloadCallback callback) {
    std::lock_guard lock(impl_->mutex);
    const AssetSubscriptionId id = impl_->nextSubscription++;
    impl_->subscribers.emplace(id, std::move(callback));
    return id;
}

void AssetManager::unsubscribe(AssetSubscriptionId id) {
    std::lock_guard lock(impl_->mutex);
    impl_->subscribers.erase(id);
}

void AssetManager::setBudget(std::string_view category, std::uint64_t bytes) {
    {
        std::lock_guard lock(impl_->mutex);
        impl_->budget.setQuota(category, bytes);
        impl_->enforceBudgetLocked(std::string(category));
    }
    impl_->flushUnloads();
}

std::size_t AssetManager::collectGarbage() {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AssetManager.collectGarbage");
    std::size_t count = 0;
    {
        std::lock_guard lock(impl_->mutex);
        bool changed = true;
        while (changed) { // releasing dependents may make their dependencies collectable
            changed = false;
            std::vector<std::uint32_t> indices;
            indices.reserve(impl_->byUuid.size());
            for (const auto& [uuid, index] : impl_->byUuid) {
                (void)uuid;
                indices.push_back(index);
            }
            for (const std::uint32_t index : indices) {
                if (impl_->isEvictable(index)) {
                    impl_->evictLocked(index);
                    ++count;
                    changed = true;
                }
            }
        }
    }
    impl_->flushUnloads();
    return count;
}

AssetManagerStats AssetManager::stats() const {
    std::lock_guard lock(impl_->mutex);
    AssetManagerStats s;
    for (const auto& [uuid, index] : impl_->byUuid) {
        (void)uuid;
        switch (impl_->slots[index]->state.load(std::memory_order_acquire)) {
        case AssetState::Ready: ++s.resident; break;
        case AssetState::Loading: ++s.loading; break;
        case AssetState::Failed: ++s.failed; break;
        default: break;
        }
    }
    s.evictions = impl_->evictions;
    s.reloads = impl_->reloads;
    s.reloadFailures = impl_->reloadFailures;
    s.metaReloads = impl_->metaReloads;
    s.rescans = impl_->rescans;
    s.bytesUsed = impl_->budget.totalUsed();
    return s;
}

std::vector<BudgetCategoryStats> AssetManager::budgetStats() const { return impl_->budget.stats(); }

const std::shared_ptr<AssetRegistry>& AssetManager::registry() const noexcept { return impl_->registry; }

} // namespace cypakyr
