// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "cypakyr/pak/PakCompressor.h"

#include <cstring>

namespace cypakyr {

Result<std::size_t> StoredRawCompressor::compress(ByteSpan src, MutableByteSpan dst) const {
    if (dst.size() < src.size()) {
        return Status(ErrorCode::InvalidArgument, "destination too small");
    }
    if (!src.empty()) {
        std::memcpy(dst.data(), src.data(), src.size());
    }
    return src.size();
}

Status StoredRawCompressor::decompress(ByteSpan src, MutableByteSpan dst) const {
    if (src.size() != dst.size()) {
        return Status(ErrorCode::Corrupt, "StoredRaw size mismatch");
    }
    if (!src.empty()) {
        std::memcpy(dst.data(), src.data(), src.size());
    }
    return Status::success();
}

PakCompressorRegistry::PakCompressorRegistry() {
    compressors_.emplace(pak::CompressorIds::StoredRaw, std::make_shared<StoredRawCompressor>());
}

Status PakCompressorRegistry::add(std::shared_ptr<const IPakCompressor> compressor) {
    if (!compressor) {
        return Status(ErrorCode::InvalidArgument, "null compressor");
    }
    const auto [it, inserted] = compressors_.emplace(compressor->id(), compressor);
    (void)it;
    if (!inserted) {
        return Status(ErrorCode::AlreadyExists, "compressor id already registered");
    }
    return Status::success();
}

const IPakCompressor* PakCompressorRegistry::find(std::uint32_t id) const noexcept {
    const auto it = compressors_.find(id);
    return it == compressors_.end() ? nullptr : it->second.get();
}

std::shared_ptr<const PakCompressorRegistry> PakCompressorRegistry::defaultRegistry() {
    // Not a function static: that kept its allocations until the process ended, which a host counting
    // what is still allocated at exit reports as a leak. A registry holding StoredRaw alone is two small
    // allocations: each caller gets its own.
    return std::make_shared<const PakCompressorRegistry>();
}

} // namespace cypakyr
