// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Test-only block codec proving the IPakCompressor plug-in path (stands in for future CyFold codecs).
#pragma once

#include "cypakyr/pak/PakCompressor.h"

#include <cstring>

namespace cypakyr::test {

/// Byte-oriented RLE: pairs (runLength 1..255, value). Deterministic, validates untrusted input strictly.
class RleTestCompressor final : public IPakCompressor {
public:
    static constexpr std::uint32_t kId = pak::CompressorIds::UserFirst + 1;

    std::uint32_t id() const noexcept override { return kId; }
    std::string_view name() const noexcept override { return "RleTest"; }
    std::size_t maxCompressedSize(std::size_t n) const noexcept override { return n * 2; }

    Result<std::size_t> compress(ByteSpan src, MutableByteSpan dst) const override {
        std::size_t out = 0;
        for (std::size_t i = 0; i < src.size();) {
            std::size_t run = 1;
            while (i + run < src.size() && run < 255 && src[i + run] == src[i]) {
                ++run;
            }
            if (out + 2 > dst.size()) {
                return Status(ErrorCode::InvalidArgument, "dst too small");
            }
            dst[out++] = static_cast<Byte>(run);
            dst[out++] = src[i];
            i += run;
        }
        return out;
    }

    Status decompress(ByteSpan src, MutableByteSpan dst) const override {
        if (src.size() % 2 != 0) {
            return Status(ErrorCode::Corrupt, "odd RLE stream");
        }
        std::size_t out = 0;
        for (std::size_t i = 0; i < src.size(); i += 2) {
            const std::size_t run = src[i];
            if (run == 0 || run > dst.size() - out) {
                return Status(ErrorCode::Corrupt, "RLE overflow");
            }
            std::memset(dst.data() + out, src[i + 1], run);
            out += run;
        }
        if (out != dst.size()) {
            return Status(ErrorCode::Corrupt, "RLE size mismatch");
        }
        return Status::success();
    }
};

inline std::shared_ptr<const PakCompressorRegistry> makeTestRegistry() {
    auto registry = std::make_shared<PakCompressorRegistry>();
    (void)registry->add(std::make_shared<RleTestCompressor>());
    return registry;
}

} // namespace cypakyr::test
