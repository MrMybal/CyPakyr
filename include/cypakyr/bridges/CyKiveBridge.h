// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Optional bridge (CYPAKYR_ENABLE_CYKIVE=ON, target CyPakyr::CyKiveBridge): compact binary .meta codec built on the
// CyKive binary wire primitives. CyPakyr itself never depends on CyKive.
#pragma once

#include "cypakyr/assets/AssetMeta.h"

namespace cypakyr {

/// Binary layout (CyKive little-endian / varuint primitives):
///   "CYMT" | u32 version=1 | uuid[16] | str type | str category | varuint depCount | uuid[16]*
///   | varuint propCount | (str key, str value)*        where str = varuint length + UTF-8 bytes.
/// Same limits and validation rules as TextMetaCodec; trailing bytes are rejected.
class CyKiveMetaCodec final : public IMetaCodec {
public:
    [[nodiscard]] std::string_view name() const noexcept override { return "cykive-binary-v1"; }
    [[nodiscard]] Result<ByteBuffer> encode(const AssetMeta& meta) const override;
    [[nodiscard]] Result<AssetMeta> decode(ByteSpan bytes) const override;
};

} // namespace cypakyr
