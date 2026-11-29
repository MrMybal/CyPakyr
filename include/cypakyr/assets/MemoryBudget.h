// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace cypakyr {

struct BudgetCategoryStats {
    std::string name;
    std::uint64_t quota = 0; ///< 0 = unlimited
    std::uint64_t used = 0;
    std::uint64_t peak = 0;
    std::size_t assets = 0;
    std::size_t evictions = 0;
};

/// Per-category memory accounting (bytes as reported by IAssetLoader::memoryCost). Thread-safe.
/// The policy (LRU eviction of unreferenced assets) is applied by the AssetManager.
class MemoryBudget {
public:
    void setQuota(std::string_view category, std::uint64_t bytes);
    [[nodiscard]] std::uint64_t quota(std::string_view category) const;
    void charge(std::string_view category, std::uint64_t bytes);
    void release(std::string_view category, std::uint64_t bytes);
    void recordEviction(std::string_view category);
    [[nodiscard]] std::uint64_t used(std::string_view category) const;
    /// Bytes above quota (0 when within budget or unlimited).
    [[nodiscard]] std::uint64_t overflow(std::string_view category) const;
    [[nodiscard]] std::uint64_t totalUsed() const;
    [[nodiscard]] std::vector<BudgetCategoryStats> stats() const;

private:
    mutable std::mutex mutex_;
    std::map<std::string, BudgetCategoryStats, std::less<>> categories_;
    BudgetCategoryStats& slotLocked(std::string_view category);
};

} // namespace cypakyr
