// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "cypakyr/bridges/CyFoldBridge.h"

#include <cyfold/codec/BalancedCodec.h>
#include <cyfold/codec/FastCodec.h>

#include <cstring>
#include <vector>

namespace cypakyr {
namespace {

Status fromCyFold(const cyfold::Status& st, ErrorCode fallback) {
    if (st.isOk()) {
        return Status::success();
    }
    return Status(fallback, "CyFold: " + st.toString());
}

template <class Encode>
Result<std::size_t> encodeWith(Encode&& encode, ByteSpan src, MutableByteSpan dst) {
    if (src.size() > kCyFoldMaxBlockSize) {
        return Status(ErrorCode::InvalidArgument, "CyFold blocks are limited to 64 KiB");
    }
    std::vector<std::uint8_t> payload;
    Status st = fromCyFold(encode(std::span<const std::uint8_t>(src.data(), src.size()), payload), ErrorCode::Internal);
    if (!st.ok()) {
        return st;
    }
    if (payload.size() > dst.size()) {
        return Status(ErrorCode::LimitExceeded, "compressed block larger than the destination");
    }
    if (!payload.empty()) {
        std::memcpy(dst.data(), payload.data(), payload.size());
    }
    return payload.size();
}

} // namespace

Result<std::size_t> CyFoldFastCompressor::compress(ByteSpan src, MutableByteSpan dst) const {
    return encodeWith([this](std::span<const std::uint8_t> in, std::vector<std::uint8_t>& out) {
        return cyfold::encodeFastBlock(in, level_, out);
    }, src, dst);
}

Status CyFoldFastCompressor::decompress(ByteSpan src, MutableByteSpan dst) const {
    return fromCyFold(cyfold::decodeFastBlock(std::span<const std::uint8_t>(src.data(), src.size()),
                                              std::span<std::uint8_t>(dst.data(), dst.size())),
                      ErrorCode::Corrupt);
}

Result<std::size_t> CyFoldBalancedCompressor::compress(ByteSpan src, MutableByteSpan dst) const {
    return encodeWith([this](std::span<const std::uint8_t> in, std::vector<std::uint8_t>& out) {
        return cyfold::encodeBalancedBlock(in, level_, out);
    }, src, dst);
}

Status CyFoldBalancedCompressor::decompress(ByteSpan src, MutableByteSpan dst) const {
    return fromCyFold(cyfold::decodeBalancedBlock(std::span<const std::uint8_t>(src.data(), src.size()),
                                                  std::span<std::uint8_t>(dst.data(), dst.size())),
                      ErrorCode::Corrupt);
}

Status registerCyFoldCompressors(PakCompressorRegistry& registry, std::uint8_t fastLevel, std::uint8_t balancedLevel) {
    CYPAKYR_RETURN_IF_ERROR(registry.add(std::make_shared<CyFoldFastCompressor>(fastLevel)));
    return registry.add(std::make_shared<CyFoldBalancedCompressor>(balancedLevel));
}

} // namespace cypakyr
