// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "cypakyr/assets/MemoryBudget.h"

#include <algorithm>

namespace cypakyr {

BudgetCategoryStats& MemoryBudget::slotLocked(std::string_view category) {
    auto it = categories_.find(category);
    if (it == categories_.end()) {
        it = categories_.emplace(std::string(category), BudgetCategoryStats{}).first;
        it->second.name = std::string(category);
    }
    return it->second;
}

void MemoryBudget::setQuota(std::string_view category, std::uint64_t bytes) {
    std::lock_guard lock(mutex_);
    slotLocked(category).quota = bytes;
}

std::uint64_t MemoryBudget::quota(std::string_view category) const {
    std::lock_guard lock(mutex_);
    const auto it = categories_.find(category);
    return it == categories_.end() ? 0 : it->second.quota;
}

void MemoryBudget::charge(std::string_view category, std::uint64_t bytes) {
    std::lock_guard lock(mutex_);
    auto& s = slotLocked(category);
    s.used += bytes;
    ++s.assets;
    s.peak = std::max(s.peak, s.used);
}

void MemoryBudget::release(std::string_view category, std::uint64_t bytes) {
    std::lock_guard lock(mutex_);
    auto& s = slotLocked(category);
    s.used -= std::min(s.used, bytes);
    if (s.assets > 0) {
        --s.assets;
    }
}

void MemoryBudget::recordEviction(std::string_view category) {
    std::lock_guard lock(mutex_);
    ++slotLocked(category).evictions;
}

std::uint64_t MemoryBudget::used(std::string_view category) const {
    std::lock_guard lock(mutex_);
    const auto it = categories_.find(category);
    return it == categories_.end() ? 0 : it->second.used;
}

std::uint64_t MemoryBudget::overflow(std::string_view category) const {
    std::lock_guard lock(mutex_);
    const auto it = categories_.find(category);
    if (it == categories_.end() || it->second.quota == 0 || it->second.used <= it->second.quota) {
        return 0;
    }
    return it->second.used - it->second.quota;
}

std::uint64_t MemoryBudget::totalUsed() const {
    std::lock_guard lock(mutex_);
    std::uint64_t total = 0;
    for (const auto& [name, s] : categories_) {
        (void)name;
        total += s.used;
    }
    return total;
}

std::vector<BudgetCategoryStats> MemoryBudget::stats() const {
    std::lock_guard lock(mutex_);
    std::vector<BudgetCategoryStats> out;
    for (const auto& [name, s] : categories_) {
        (void)name;
        out.push_back(s);
    }
    return out;
}

} // namespace cypakyr
