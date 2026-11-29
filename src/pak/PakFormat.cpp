// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "cypakyr/pak/PakFormat.h"

#include "cypakyr/core/Hash.h"

#include <cstring>

namespace cypakyr::pak {

std::uint32_t computeHeaderChecksum(const std::uint8_t in[kHeaderSize]) noexcept {
    std::uint8_t copy[kHeaderSize];
    std::memcpy(copy, in, kHeaderSize);
    storeU32(copy + 36, 0);
    return static_cast<std::uint32_t>(xxh64(copy, kHeaderSize) & 0xFFFFFFFFu);
}

void encodeHeader(const PakHeader& h, std::uint8_t out[kHeaderSize]) noexcept {
    std::memset(out, 0, kHeaderSize);
    std::memcpy(out, kMagic.data(), kMagic.size());
    storeU32(out + 8, h.entryCount);
    storeU32(out + 12, h.dataAlignment);
    storeU64(out + 16, h.indexOffset);
    storeU64(out + 24, h.indexSize);
    storeU32(out + 32, h.flags);
    storeU32(out + 36, 0);
    storeU64(out + 40, h.indexChecksum);
    storeU32(out + 36, computeHeaderChecksum(out));
}

bool decodeHeader(const std::uint8_t in[kHeaderSize], PakHeader& h) noexcept {
    if (std::memcmp(in, kMagic.data(), kMagic.size()) != 0) {
        return false;
    }
    h.entryCount = loadU32(in + 8);
    h.dataAlignment = loadU32(in + 12);
    h.indexOffset = loadU64(in + 16);
    h.indexSize = loadU64(in + 24);
    h.flags = loadU32(in + 32);
    h.headerChecksum = loadU32(in + 36);
    h.indexChecksum = loadU64(in + 40);
    return true;
}

void encodePreamble(const PakIndexPreamble& p, std::uint8_t out[kIndexPreambleSize]) noexcept {
    storeU32(out + 0, p.entryRecordSize);
    storeU32(out + 4, p.blockRecordSize);
    storeU32(out + 8, p.blockCount);
    storeU32(out + 12, p.stringTableSize);
    storeU64(out + 16, p.baseIndexChecksum);
    storeU32(out + 24, p.pageSize);
    storeU32(out + 28, p.pageHashCount);
}

void decodePreamble(const std::uint8_t in[kIndexPreambleSize], PakIndexPreamble& p) noexcept {
    p.entryRecordSize = loadU32(in + 0);
    p.blockRecordSize = loadU32(in + 4);
    p.blockCount = loadU32(in + 8);
    p.stringTableSize = loadU32(in + 12);
    p.baseIndexChecksum = loadU64(in + 16);
    p.pageSize = loadU32(in + 24);
    p.pageHashCount = loadU32(in + 28);
}

void encodeEntry(const PakEntryRecord& e, std::uint8_t out[kEntryRecordSize]) noexcept {
    storeU64(out + 0, e.pathHash);
    storeU32(out + 8, e.pathOffset);
    storeU32(out + 12, e.pathLength);
    storeU64(out + 16, e.dataOffset);
    storeU64(out + 24, e.storedSize);
    storeU64(out + 32, e.originalSize);
    storeU64(out + 40, e.contentHash);
    storeU32(out + 48, e.compressorId);
    storeU32(out + 52, e.flags);
    storeU32(out + 56, e.blockSize);
    storeU32(out + 60, e.firstBlock);
}

void decodeEntry(const std::uint8_t in[kEntryRecordSize], PakEntryRecord& e) noexcept {
    e.pathHash = loadU64(in + 0);
    e.pathOffset = loadU32(in + 8);
    e.pathLength = loadU32(in + 12);
    e.dataOffset = loadU64(in + 16);
    e.storedSize = loadU64(in + 24);
    e.originalSize = loadU64(in + 32);
    e.contentHash = loadU64(in + 40);
    e.compressorId = loadU32(in + 48);
    e.flags = loadU32(in + 52);
    e.blockSize = loadU32(in + 56);
    e.firstBlock = loadU32(in + 60);
}

void encodeBlock(const PakBlockRecord& b, std::uint8_t out[kBlockRecordSize]) noexcept {
    storeU64(out + 0, b.offset);
    storeU32(out + 8, b.storedSize);
    storeU32(out + 12, b.flags);
}

void decodeBlock(const std::uint8_t in[kBlockRecordSize], PakBlockRecord& b) noexcept {
    b.offset = loadU64(in + 0);
    b.storedSize = loadU32(in + 8);
    b.flags = loadU32(in + 12);
}

} // namespace cypakyr::pak
