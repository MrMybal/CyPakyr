// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/assets/AssetHandle.h"
#include "cypakyr/assets/AssetLoader.h"
#include "cypakyr/assets/AssetRegistry.h"
#include "cypakyr/assets/MemoryBudget.h"
#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"
#include "cypakyr/io/AsyncIoQueue.h"
#include "cypakyr/vfs/FileWatcher.h"
#include "cypakyr/vfs/Vfs.h"

#include <chrono>
#include <functional>
#include <memory>
#include <string_view>
#include <thread>

namespace cypakyr {

struct AssetManagerConfig {
    /// Hard budgets: an asset that cannot fit even after evicting every unreferenced asset of its category fails
    /// with ErrorCode::OutOfBudget. Soft budgets (default) keep it and report the overflow in stats.
    bool hardBudgets = false;
    /// After a successful hot-reload, resident assets depending on the reloaded one are reloaded too (transitively),
    /// so that their finalizeOnMain sees the new dependency data.
    bool reloadDependents = true;
    /// Codec used to re-read "<asset>.meta" files changed on disk during hot-reload (null = TextMetaCodec).
    std::shared_ptr<const IMetaCodec> metaCodec;
};

struct AssetManagerStats {
    std::size_t resident = 0;   ///< Ready slots
    std::size_t loading = 0;
    std::size_t failed = 0;
    std::size_t evictions = 0;
    std::size_t reloads = 0;    ///< successful hot-reloads
    std::size_t reloadFailures = 0;
    std::size_t metaReloads = 0;   ///< .meta files re-read from disk (registry updated)
    std::size_t rescans = 0;       ///< watcher overflows handled by comparing source stamps
    std::uint64_t bytesUsed = 0;
};

using AssetSubscriptionId = std::uint64_t;
/// Hot-reload notification: `status` is OK when the new version is live, an error when it was rejected (the
/// previous version stays live in that case).
using AssetReloadCallback = std::function<void(const AssetUuid& uuid, const Status& status)>;

/// UUID-addressed asset manager.
///
/// Pipeline: loadAsync<T>(uuid) -> dependency closure (cycle-checked) -> AsyncIoQueue read -> loader
/// decodeOnWorker (worker thread) -> pollCompleted() on the main thread: finalizeOnMain once every dependency is
/// Ready -> Ready. Loaded assets hold handles on their dependencies, so a dependency is never evicted before its
/// dependents. Budgets: unreferenced Ready assets (refCount == 0) are evicted in LRU order when their category
/// exceeds its quota (only that category's slots are examined). Hot-reload: FileWatcher events (or requestReload)
/// re-read and decode the file into a temporary, then swap it atomically into the existing slot; handles stay valid,
/// dependents are reloaded in cascade and subscribers are notified. A changed "<asset>.meta" updates the registry
/// (type, category, dependencies, properties) and reloads the asset; a watcher overflow triggers a rescan that
/// reloads every resident asset whose source size/modification stamp changed.
///
/// Threading: every public method must be called from the main thread, except handle operations (any thread).
class AssetManager {
public:
    AssetManager(std::shared_ptr<Vfs> vfs, std::shared_ptr<AsyncIoQueue> io, std::shared_ptr<AssetRegistry> registry,
                 AssetManagerConfig config = {});
    ~AssetManager();
    AssetManager(const AssetManager&) = delete;
    AssetManager& operator=(const AssetManager&) = delete;

    template <class T>
    Status registerLoader(std::shared_ptr<IAssetLoader<T>> loader) {
        return registerLoaderErased(std::move(loader));
    }

    /// Returns immediately. Unknown UUIDs, missing loaders, type mismatches and cycles yield a handle in the
    /// Failed state carrying the error (never a null handle).
    template <class T>
    [[nodiscard]] AssetHandle<T> loadAsync(const AssetUuid& uuid, IoPriority priority = IoPriority::Normal) {
        return AssetHandle<T>(acquire(uuid, assetTypeKey<T>(), priority, true));
    }
    /// Handle to an asset already known to the manager (any state), or an empty handle.
    template <class T>
    [[nodiscard]] AssetHandle<T> find(const AssetUuid& uuid) {
        return AssetHandle<T>(acquire(uuid, assetTypeKey<T>(), IoPriority::Normal, false));
    }
    /// Convenience for tools/tests: loads and pumps pollCompleted() until Ready/Failed or timeout.
    template <class T>
    [[nodiscard]] Result<AssetHandle<T>> loadBlocking(const AssetUuid& uuid,
                                                      std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
        AssetHandle<T> handle = loadAsync<T>(uuid, IoPriority::Critical);
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (handle.state() == AssetState::Loading) {
            if (std::chrono::steady_clock::now() > deadline) {
                return Status(ErrorCode::Timeout, "asset load timed out");
            }
            if (pollCompleted(std::chrono::milliseconds(5)) == 0) {
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        }
        if (handle.isFailed()) {
            return handle.error();
        }
        return handle;
    }

    /// Main thread: processes hot-reload events and finalizes decoded assets until `budget` is spent (at least one
    /// item is always processed). Returns the number of assets finalized (loads + reloads).
    std::size_t pollCompleted(std::chrono::microseconds budget = std::chrono::milliseconds(2));
    /// True when nothing is loading or waiting for finalization.
    [[nodiscard]] bool isIdle() const;

    [[nodiscard]] AssetState state(const AssetUuid& uuid) const;

    /// Re-reads and re-decodes a Ready asset; the swap happens in a later pollCompleted().
    Status requestReload(const AssetUuid& uuid);
    /// Uses `watcher` (already watching the dev directories) to hot-reload assets whose native file changed.
    void enableHotReload(std::shared_ptr<IFileWatcher> watcher);
    void disableHotReload();
    AssetSubscriptionId onAssetReloaded(AssetReloadCallback callback);
    void unsubscribe(AssetSubscriptionId id);

    void setBudget(std::string_view category, std::uint64_t bytes);
    /// Evicts every unreferenced Ready/Failed asset. Returns the number evicted.
    std::size_t collectGarbage();
    [[nodiscard]] AssetManagerStats stats() const;
    [[nodiscard]] std::vector<BudgetCategoryStats> budgetStats() const;

    [[nodiscard]] const std::shared_ptr<AssetRegistry>& registry() const noexcept;

private:
    struct Impl;

    Status registerLoaderErased(std::shared_ptr<IAssetLoaderBase> loader);
    [[nodiscard]] detail::AssetHandleBase acquire(const AssetUuid& uuid, const void* typeKey, IoPriority priority,
                                                  bool load);

    std::unique_ptr<Impl> impl_;
};

} // namespace cypakyr
