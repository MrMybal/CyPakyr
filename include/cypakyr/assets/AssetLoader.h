// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/assets/AssetHandle.h"
#include "cypakyr/assets/AssetRegistry.h"
#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"

#include <functional>
#include <memory>
#include <string_view>

namespace cypakyr {

/// Everything a loader sees about the asset being loaded.
struct AssetLoadContext {
    const AssetRecord& record;
    ByteSpan bytes;     ///< whole source file (valid during decode *and* finalize)
    bool isReload = false;
    /// Resolves an already-Ready dependency (only meaningful in finalizeOnMain, where all dependencies are Ready).
    std::function<std::shared_ptr<void>(const AssetUuid&, const void* typeKey)> resolveDependency;

    template <class D>
    [[nodiscard]] std::shared_ptr<const D> dependency(const AssetUuid& id) const {
        if (!resolveDependency) {
            return nullptr;
        }
        return std::static_pointer_cast<const D>(resolveDependency(id, assetTypeKey<D>()));
    }
};

/// Type-erased loader interface used by the AssetManager. Implement IAssetLoader<T> instead.
class IAssetLoaderBase {
public:
    virtual ~IAssetLoaderBase() = default;
    /// Must match AssetRecord::type ("texture", "mesh", ...).
    [[nodiscard]] virtual std::string_view typeName() const noexcept = 0;
    [[nodiscard]] virtual const void* typeKey() const noexcept = 0;
    [[nodiscard]] virtual Result<std::shared_ptr<void>> decodeErased(const AssetLoadContext& ctx) = 0;
    [[nodiscard]] virtual Status finalizeErased(void* asset, const AssetLoadContext& ctx) = 0;
    virtual void onUnloadErased(const AssetUuid& uuid, void* asset) = 0;
    [[nodiscard]] virtual std::size_t memoryCostErased(const void* asset, std::size_t sourceBytes) const = 0;
};

/// Per-engine loader (CyTexyr textures, Cyprisme meshes, CyPhonyr sounds, ...). CyPakyr never decodes formats
/// itself: each engine registers its loader.
///
/// Threading contract:
///  * decodeOnWorker  — I/O worker threads, possibly concurrently for different assets; no main-thread APIs;
///  * finalizeOnMain  — main thread, inside AssetManager::pollCompleted(), all dependencies Ready (GPU upload...);
///  * onUnload        — main thread, when the manager drops its reference (eviction or replaced by a hot-reload).
///    Snapshots obtained through AssetHandle::get() may still keep the object alive afterwards.
template <class T>
class IAssetLoader : public IAssetLoaderBase {
public:
    using AssetType = T;

    [[nodiscard]] virtual Result<std::shared_ptr<T>> decodeOnWorker(const AssetLoadContext& ctx) = 0;
    [[nodiscard]] virtual Status finalizeOnMain(T& asset, const AssetLoadContext& ctx) {
        (void)asset;
        (void)ctx;
        return Status::success();
    }
    virtual void onUnload(const AssetUuid& uuid, T& asset) {
        (void)uuid;
        (void)asset;
    }
    /// Resident cost charged to the asset's budget category (defaults to the source size).
    [[nodiscard]] virtual std::size_t memoryCost(const T& asset, std::size_t sourceBytes) const {
        (void)asset;
        return sourceBytes;
    }

    [[nodiscard]] const void* typeKey() const noexcept final { return assetTypeKey<T>(); }

    [[nodiscard]] Result<std::shared_ptr<void>> decodeErased(const AssetLoadContext& ctx) final {
        auto decoded = decodeOnWorker(ctx);
        if (!decoded) {
            return decoded.status();
        }
        if (!*decoded) {
            return Status(ErrorCode::Internal, "loader returned a null asset");
        }
        return std::shared_ptr<void>(std::move(decoded).value());
    }
    [[nodiscard]] Status finalizeErased(void* asset, const AssetLoadContext& ctx) final {
        return finalizeOnMain(*static_cast<T*>(asset), ctx);
    }
    void onUnloadErased(const AssetUuid& uuid, void* asset) final { onUnload(uuid, *static_cast<T*>(asset)); }
    [[nodiscard]] std::size_t memoryCostErased(const void* asset, std::size_t sourceBytes) const final {
        return memoryCost(*static_cast<const T*>(asset), sourceBytes);
    }
};

} // namespace cypakyr
