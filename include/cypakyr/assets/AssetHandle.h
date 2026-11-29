// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Status.h"
#include "cypakyr/core/Uuid.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

namespace cypakyr {

enum class AssetState : std::uint8_t {
    Unloaded, ///< not resident (never loaded, evicted, or manager destroyed)
    Loading,  ///< I/O, worker decode or waiting for dependencies / main-thread finalization
    Ready,    ///< data available through AssetHandle::get()
    Failed,   ///< see AssetHandle::error()
};

[[nodiscard]] const char* toString(AssetState state) noexcept;

/// Unique per-type key without RTTI (address of a per-instantiation static). The variable is deliberately
/// non-const so that identical-COMDAT folding (MSVC /OPT:ICF) can never merge two keys.
template <class T>
[[nodiscard]] const void* assetTypeKey() noexcept {
    static char key = 0;
    return &key;
}

class AssetManager;

namespace detail {

/// Shared slot behind every handle. Slots live in the manager's table and are reused after eviction with an
/// incremented generation, so a handle can always tell whether it still designates the asset it was created for.
struct AssetSlot {
    AssetUuid uuid;
    const void* typeKey = nullptr;
    std::uint32_t index = 0;
    std::atomic<std::uint32_t> generation{1};
    std::atomic<std::uint32_t> refCount{0};
    std::atomic<std::uint64_t> lastUse{0};
    std::atomic<AssetState> state{AssetState::Unloaded};
    std::atomic<std::uint32_t> version{0}; ///< incremented by every successful hot-reload
    std::shared_ptr<std::atomic<std::uint64_t>> clock;

    [[nodiscard]] std::shared_ptr<void> data() const {
        std::lock_guard lock(mutex);
        return payload;
    }
    [[nodiscard]] Status error() const {
        std::lock_guard lock(mutex);
        return lastError;
    }
    void setData(std::shared_ptr<void> value) {
        std::lock_guard lock(mutex);
        payload = std::move(value);
    }
    std::shared_ptr<void> exchangeData(std::shared_ptr<void> value) {
        std::lock_guard lock(mutex);
        std::swap(payload, value);
        return value;
    }
    void setError(Status st) {
        std::lock_guard lock(mutex);
        lastError = std::move(st);
    }
    void touch() noexcept {
        if (clock) {
            lastUse.store(clock->fetch_add(1, std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        }
    }

    mutable std::mutex mutex;
    std::shared_ptr<void> payload;
    Status lastError;
};

/// Type-erased, ref-counted handle core.
class AssetHandleBase {
public:
    AssetHandleBase() noexcept = default;
    AssetHandleBase(std::shared_ptr<AssetSlot> slot, std::uint32_t generation) noexcept
        : slot_(std::move(slot)), generation_(generation) {
        acquire();
    }
    AssetHandleBase(const AssetHandleBase& o) noexcept : slot_(o.slot_), generation_(o.generation_) { acquire(); }
    AssetHandleBase(AssetHandleBase&& o) noexcept
        : slot_(std::move(o.slot_)), generation_(o.generation_), held_(o.held_) {
        o.held_ = false;
    }
    AssetHandleBase& operator=(const AssetHandleBase& o) noexcept {
        if (this != &o) {
            AssetHandleBase copy(o);
            swap(copy);
        }
        return *this;
    }
    AssetHandleBase& operator=(AssetHandleBase&& o) noexcept {
        if (this != &o) {
            AssetHandleBase moved(std::move(o));
            swap(moved);
        }
        return *this;
    }
    ~AssetHandleBase() { release(); }

    void reset() noexcept {
        release();
        slot_.reset();
    }

    /// True while the handle designates a live slot generation (false after the manager is destroyed).
    [[nodiscard]] bool isValid() const noexcept {
        return slot_ && slot_->generation.load(std::memory_order_acquire) == generation_;
    }
    [[nodiscard]] AssetState state() const noexcept {
        return isValid() ? slot_->state.load(std::memory_order_acquire) : AssetState::Unloaded;
    }
    [[nodiscard]] bool isReady() const noexcept { return state() == AssetState::Ready; }
    [[nodiscard]] bool isFailed() const noexcept { return state() == AssetState::Failed; }
    [[nodiscard]] Status error() const {
        return isValid() ? slot_->error() : Status(ErrorCode::NotFound, "invalid asset handle");
    }
    [[nodiscard]] AssetUuid uuid() const noexcept { return slot_ ? slot_->uuid : AssetUuid(); }
    [[nodiscard]] std::uint32_t version() const noexcept {
        return isValid() ? slot_->version.load(std::memory_order_acquire) : 0;
    }
    /// Stable 64-bit id: slot index (high 32 bits) + generation (low 32 bits). 0 for an empty handle.
    [[nodiscard]] std::uint64_t id() const noexcept {
        return slot_ ? (static_cast<std::uint64_t>(slot_->index) << 32) | generation_ : 0;
    }
    [[nodiscard]] std::uint32_t generation() const noexcept { return generation_; }
    [[nodiscard]] std::uint32_t refCount() const noexcept {
        return slot_ ? slot_->refCount.load(std::memory_order_acquire) : 0;
    }

    friend bool operator==(const AssetHandleBase& a, const AssetHandleBase& b) noexcept {
        return a.slot_ == b.slot_ && a.generation_ == b.generation_;
    }

protected:
    [[nodiscard]] std::shared_ptr<void> rawData() const {
        if (!isValid() || slot_->state.load(std::memory_order_acquire) != AssetState::Ready) {
            return nullptr;
        }
        slot_->touch();
        return slot_->data();
    }
    [[nodiscard]] const std::shared_ptr<AssetSlot>& slot() const noexcept { return slot_; }

private:
    friend class cypakyr::AssetManager;

    void acquire() noexcept {
        if (isValid()) {
            slot_->refCount.fetch_add(1, std::memory_order_acq_rel);
            held_ = true;
        }
    }
    void release() noexcept {
        if (held_ && slot_) {
            slot_->touch();
            slot_->refCount.fetch_sub(1, std::memory_order_acq_rel);
        }
        held_ = false;
    }
    void swap(AssetHandleBase& o) noexcept {
        std::swap(slot_, o.slot_);
        std::swap(generation_, o.generation_);
        std::swap(held_, o.held_);
    }

    std::shared_ptr<AssetSlot> slot_;
    std::uint32_t generation_ = 0;
    bool held_ = false;
};

} // namespace detail

/// Typed, ref-counted, generational handle to an asset identified by its AssetUuid.
///
/// `get()` returns a snapshot `shared_ptr<const T>`: it stays valid even if the asset is hot-reloaded or evicted
/// meanwhile (the manager swaps the slot atomically; old data dies with its last snapshot). While at least one
/// handle exists, the asset is never evicted.
template <class T>
class AssetHandle : public detail::AssetHandleBase {
public:
    AssetHandle() noexcept = default;

    [[nodiscard]] std::shared_ptr<const T> get() const { return std::static_pointer_cast<const T>(rawData()); }
    explicit operator bool() const noexcept { return isValid(); }

private:
    friend class AssetManager;
    explicit AssetHandle(detail::AssetHandleBase base) noexcept : detail::AssetHandleBase(std::move(base)) {}
};

} // namespace cypakyr
