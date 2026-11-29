// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "cypakyr/bridges/CyKiveBridge.h"

#include <cykive/binary/BinaryReader.h>
#include <cykive/binary/BinaryWriter.h>

#include <cstring>

namespace cypakyr {
namespace {

constexpr std::uint32_t kMagic = 0x544D5943u; // "CYMT" little-endian
constexpr std::uint32_t kVersion = 1;

void writeString(cykive::BinaryWriter& w, std::string_view s) {
    w.writeVarUIntValue(s.size());
    w.writeRawBytes(s.data(), s.size());
}

Status corrupt(const char* what) { return Status(ErrorCode::Corrupt, std::string("cykive .meta: ") + what); }

bool readString(cykive::BinaryReader& r, std::string& out) {
    std::uint64_t len = 0;
    if (!r.readVarUIntValue(len).isOk() || len > TextMetaCodec::kMaxFieldLength || len > r.remaining()) {
        return false;
    }
    std::span<const std::uint8_t> slice;
    if (!r.readSlice(len, slice).isOk()) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(slice.data()), slice.size());
    return true;
}

bool readUuid(cykive::BinaryReader& r, AssetUuid& out) {
    std::span<const std::uint8_t> slice;
    if (!r.readSlice(16, slice).isOk() || slice.size() != 16) {
        return false;
    }
    AssetUuid::Bytes b{};
    std::memcpy(b.data(), slice.data(), 16);
    out = AssetUuid(b);
    return true;
}

} // namespace

Result<ByteBuffer> CyKiveMetaCodec::encode(const AssetMeta& meta) const {
    // Reuse the text codec's validation so both codecs accept exactly the same metadata.
    auto validated = TextMetaCodec().encode(meta);
    if (!validated) {
        return validated.status();
    }
    cykive::BinaryWriter w;
    w.writeLe32(kMagic);
    w.writeLe32(kVersion);
    w.writeRawBytes(meta.uuid.bytes().data(), 16);
    writeString(w, meta.type);
    writeString(w, meta.category);
    w.writeVarUIntValue(meta.dependencies.size());
    for (const auto& dep : meta.dependencies) {
        w.writeRawBytes(dep.bytes().data(), 16);
    }
    w.writeVarUIntValue(meta.properties.size());
    for (const auto& [key, value] : meta.properties) {
        writeString(w, key);
        writeString(w, value);
    }
    if (!w.status().isOk()) {
        return Status(ErrorCode::Internal, "CyKive writer failed");
    }
    const auto& buffer = w.buffer();
    return ByteBuffer(buffer.begin(), buffer.end());
}

Result<AssetMeta> CyKiveMetaCodec::decode(ByteSpan bytes) const {
    if (bytes.size() > TextMetaCodec::kMaxSize) {
        return Status(ErrorCode::LimitExceeded, "cykive .meta too large");
    }
    cykive::BinaryReader r(std::span<const std::uint8_t>(bytes.data(), bytes.size()));
    std::uint32_t magic = 0;
    std::uint32_t version = 0;
    if (!r.readLe32(magic).isOk() || magic != kMagic) {
        return corrupt("bad magic");
    }
    if (!r.readLe32(version).isOk() || version != kVersion) {
        return Status(ErrorCode::Unsupported, "cykive .meta: unsupported version");
    }
    AssetMeta meta;
    if (!readUuid(r, meta.uuid) || meta.uuid.isNil()) {
        return corrupt("invalid uuid");
    }
    if (!readString(r, meta.type) || !isValidAssetIdentifier(meta.type) || !readString(r, meta.category) ||
        !isValidAssetIdentifier(meta.category)) {
        return corrupt("invalid type or category");
    }
    std::uint64_t count = 0;
    if (!r.readVarUIntValue(count).isOk() || count > TextMetaCodec::kMaxDependencies || count * 16 > r.remaining()) {
        return corrupt("invalid dependency count");
    }
    meta.dependencies.resize(static_cast<std::size_t>(count));
    for (auto& dep : meta.dependencies) {
        if (!readUuid(r, dep) || dep.isNil()) {
            return corrupt("invalid dependency");
        }
    }
    if (!r.readVarUIntValue(count).isOk() || count > TextMetaCodec::kMaxProperties || count * 2 > r.remaining()) {
        return corrupt("invalid property count");
    }
    for (std::uint64_t i = 0; i < count; ++i) {
        std::string key;
        std::string value;
        if (!readString(r, key) || !readString(r, value) || !meta.properties.emplace(std::move(key), std::move(value)).second) {
            return corrupt("invalid property");
        }
    }
    if (r.remaining() != 0) {
        return corrupt("trailing bytes");
    }
    // Final check with the shared rules (keys, control characters...).
    if (!TextMetaCodec().encode(meta).ok()) {
        return corrupt("metadata violates the .meta rules");
    }
    return meta;
}

} // namespace cypakyr
