// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/assets/AssetMeta.h"
#include "cypakyr/core/Status.h"
#include "cypakyr/core/Uuid.h"
#include "cypakyr/vfs/VirtualPath.h"
#include "cypakyr/vfs/Vfs.h"

#include <map>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace cypakyr {

/// Catalogue entry: the only place where a UUID is bound to a path. Renaming / moving an asset only updates the
/// record — every reference (scenes, materials, prefabs) keeps pointing at the UUID.
struct AssetRecord {
    AssetUuid uuid;
    VirtualPath path;
    std::string type;
    std::string category = "default";
    std::vector<AssetUuid> dependencies;
    std::map<std::string, std::string> properties;

    [[nodiscard]] static AssetRecord fromMeta(const AssetMeta& meta, VirtualPath path);
};

struct MetaScanReport {
    std::size_t registered = 0;
    std::vector<std::pair<VirtualPath, Status>> errors; ///< .meta files that could not be used
};

/// Thread-safe index UUID <-> VirtualPath <-> type <-> dependencies.
class AssetRegistry {
public:
    /// Fails with AlreadyExists if the UUID or the path is already registered.
    Status add(AssetRecord record);
    /// Inserts or replaces the record for `record.uuid` (path conflicts with *another* UUID still fail).
    Status addOrReplace(AssetRecord record);
    bool remove(const AssetUuid& uuid);
    /// Moves an asset: UUID stays stable.
    Status rename(const AssetUuid& uuid, const VirtualPath& newPath);
    void clear();

    [[nodiscard]] std::optional<AssetRecord> find(const AssetUuid& uuid) const;
    [[nodiscard]] std::optional<AssetUuid> findByPath(const VirtualPath& path) const;
    [[nodiscard]] std::size_t size() const;
    [[nodiscard]] std::vector<AssetUuid> uuids() const; ///< sorted
    [[nodiscard]] std::vector<AssetUuid> dependentsOf(const AssetUuid& uuid) const;

    /// Dependency closure of `uuid` in load order (dependencies first, `uuid` last).
    /// Errors: NotFound (unknown asset or dangling dependency), DependencyCycle (message lists the cycle).
    [[nodiscard]] Result<std::vector<AssetUuid>> dependencyOrder(const AssetUuid& uuid) const;
    /// Cyclic strongly connected components of the whole graph (Tarjan), each sorted by UUID; empty if acyclic.
    [[nodiscard]] std::vector<std::vector<AssetUuid>> findCycles() const;

    /// Registers every "<asset>.meta" found under `root` (the asset path is the meta path without ".meta").
    [[nodiscard]] MetaScanReport scanMeta(const Vfs& vfs, const VirtualPath& root, const IMetaCodec& codec,
                                          bool recursive = true);

private:
    [[nodiscard]] Status insertLocked(AssetRecord record, bool replace);

    mutable std::shared_mutex mutex_;
    std::unordered_map<AssetUuid, AssetRecord> records_;
    std::unordered_map<VirtualPath, AssetUuid> byPath_;
};

} // namespace cypakyr
