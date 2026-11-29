// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "cypakyr/core/Uuid.h"

#include <cstring>
#include <mutex>
#include <random>

namespace cypakyr {
namespace {

// Minimal SHA-1 (FIPS 180-4), used only for RFC 4122 version-5 UUIDs (not for security).
class Sha1 {
public:
    void update(const std::uint8_t* data, std::size_t len) {
        for (std::size_t i = 0; i < len; ++i) {
            block_[blockLen_++] = data[i];
            if (blockLen_ == 64) {
                transform();
                blockLen_ = 0;
            }
        }
        bitLength_ += static_cast<std::uint64_t>(len) * 8u;
    }

    std::array<std::uint8_t, 20> finish() {
        const std::uint64_t bits = bitLength_;
        const std::uint8_t pad = 0x80;
        update(&pad, 1);
        const std::uint8_t zero = 0;
        while (blockLen_ != 56) {
            update(&zero, 1);
        }
        std::uint8_t lenBytes[8];
        for (int i = 0; i < 8; ++i) {
            lenBytes[i] = static_cast<std::uint8_t>(bits >> (56 - 8 * i));
        }
        update(lenBytes, 8);
        std::array<std::uint8_t, 20> out{};
        for (std::size_t i = 0; i < 5; ++i) {
            for (std::size_t j = 0; j < 4; ++j) {
                out[i * 4 + j] = static_cast<std::uint8_t>(h_[i] >> (24 - 8 * j));
            }
        }
        return out;
    }

private:
    static std::uint32_t rotl(std::uint32_t x, int r) { return (x << r) | (x >> (32 - r)); }

    void transform() {
        std::uint32_t w[80];
        for (std::size_t i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(block_[i * 4]) << 24) |
                   (static_cast<std::uint32_t>(block_[i * 4 + 1]) << 16) |
                   (static_cast<std::uint32_t>(block_[i * 4 + 2]) << 8) | block_[i * 4 + 3];
        }
        for (std::size_t i = 16; i < 80; ++i) {
            w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }
        std::uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4];
        for (std::size_t i = 0; i < 80; ++i) {
            std::uint32_t f, k;
            if (i < 20) {
                f = (b & c) | (~b & d);
                k = 0x5A827999u;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1u;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCu;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6u;
            }
            const std::uint32_t t = rotl(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotl(b, 30);
            b = a;
            a = t;
        }
        h_[0] += a;
        h_[1] += b;
        h_[2] += c;
        h_[3] += d;
        h_[4] += e;
    }

    std::uint32_t h_[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    std::uint8_t block_[64]{};
    std::size_t blockLen_ = 0;
    std::uint64_t bitLength_ = 0;
};

int hexValue(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

} // namespace

AssetUuid AssetUuid::generateV4() {
    static std::mutex mutex;
    static std::mt19937_64 engine = [] {
        std::random_device rd;
        std::seed_seq seq{rd(), rd(), rd(), rd(), rd(), rd(), rd(), rd()};
        return std::mt19937_64(seq);
    }();
    std::uint64_t hi = 0;
    std::uint64_t lo = 0;
    {
        std::lock_guard lock(mutex);
        hi = engine();
        lo = engine();
    }
    AssetUuid id = fromHalves(hi, lo);
    id.bytes_[6] = static_cast<std::uint8_t>((id.bytes_[6] & 0x0F) | 0x40);
    id.bytes_[8] = static_cast<std::uint8_t>((id.bytes_[8] & 0x3F) | 0x80);
    return id;
}

AssetUuid AssetUuid::fromNameV5(const AssetUuid& namespaceId, std::string_view name) {
    Sha1 sha;
    sha.update(namespaceId.bytes_.data(), namespaceId.bytes_.size());
    sha.update(reinterpret_cast<const std::uint8_t*>(name.data()), name.size());
    const auto digest = sha.finish();
    AssetUuid id;
    std::memcpy(id.bytes_.data(), digest.data(), 16);
    id.bytes_[6] = static_cast<std::uint8_t>((id.bytes_[6] & 0x0F) | 0x50);
    id.bytes_[8] = static_cast<std::uint8_t>((id.bytes_[8] & 0x3F) | 0x80);
    return id;
}

std::optional<AssetUuid> AssetUuid::parse(std::string_view text) noexcept {
    if (text.size() == 38 && text.front() == '{' && text.back() == '}') {
        text = text.substr(1, 36);
    }
    if (text.size() != 36) {
        return std::nullopt;
    }
    AssetUuid id;
    std::size_t byteIndex = 0;
    for (std::size_t i = 0; i < 36;) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (text[i] != '-') {
                return std::nullopt;
            }
            ++i;
            continue;
        }
        const int hi = hexValue(text[i]);
        const int lo = hexValue(text[i + 1]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        id.bytes_[byteIndex++] = static_cast<std::uint8_t>((hi << 4) | lo);
        i += 2;
    }
    return id;
}

AssetUuid AssetUuid::assetNamespace() noexcept {
    // Frozen forever: changing it would change every deterministic v5 asset UUID.
    return fromHalves(0xC7A0B2F45E1D4C3Aull, 0x9B8E435950414B59ull);
}

AssetUuid AssetUuid::dnsNamespace() noexcept { return fromHalves(0x6BA7B8109DAD11D1ull, 0x80B400C04FD430C8ull); }

std::string AssetUuid::toString() const {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (std::size_t i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            out.push_back('-');
        }
        out.push_back(kHex[bytes_[i] >> 4]);
        out.push_back(kHex[bytes_[i] & 0x0F]);
    }
    return out;
}

} // namespace cypakyr
