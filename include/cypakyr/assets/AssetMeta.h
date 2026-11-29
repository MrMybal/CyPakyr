// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"
#include "cypakyr/core/Uuid.h"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace cypakyr {

/// Sidecar metadata stored next to an asset ("ship.cyprisme.meta" describes "ship.cyprisme").
struct AssetMeta {
    AssetUuid uuid;
    std::string type;                         ///< loader type name ("texture", "mesh", "sound", ...)
    std::string category = "default";         ///< memory budget category
    std::vector<AssetUuid> dependencies;      ///< hard dependencies, loaded before this asset is finalized
    std::map<std::string, std::string> properties; ///< importer settings, free-form (sorted => deterministic)

    friend bool operator==(const AssetMeta&, const AssetMeta&) = default;
};

/// Pluggable .meta serialization (CyKive provides a binary/versioned codec through CyPakyr::CyKiveBridge).
class IMetaCodec {
public:
    virtual ~IMetaCodec() = default;
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;
    [[nodiscard]] virtual Result<ByteBuffer> encode(const AssetMeta& meta) const = 0;
    /// Input is untrusted: implementations must validate everything and never crash.
    [[nodiscard]] virtual Result<AssetMeta> decode(ByteSpan bytes) const = 0;
};

/// Built-in, dependency-free, human-readable codec:
///
///     # cypakyr-meta 1
///     uuid = 886313e1-3b8a-5372-9b90-0c9aee199e5d
///     type = texture
///     category = textures
///     dependency = 6ba7b810-9dad-11d1-80b4-00c04fd430c8
///     prop.srgb = true
///
/// Encoding is deterministic (fixed key order, properties sorted, LF line endings).
class TextMetaCodec final : public IMetaCodec {
public:
    static constexpr std::size_t kMaxSize = 1u << 20;
    static constexpr std::size_t kMaxDependencies = 4096;
    static constexpr std::size_t kMaxProperties = 4096;
    static constexpr std::size_t kMaxFieldLength = 4096;

    [[nodiscard]] std::string_view name() const noexcept override { return "text-v1"; }
    [[nodiscard]] Result<ByteBuffer> encode(const AssetMeta& meta) const override;
    [[nodiscard]] Result<AssetMeta> decode(ByteSpan bytes) const override;
};

/// Validates a type / category identifier: [a-z0-9_.-], 1..64 characters.
[[nodiscard]] bool isValidAssetIdentifier(std::string_view id) noexcept;

} // namespace cypakyr
