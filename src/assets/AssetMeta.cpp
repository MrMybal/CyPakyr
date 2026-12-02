// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "Trace.h"
#include "cypakyr/assets/AssetMeta.h"

namespace cypakyr {
namespace {

constexpr std::string_view kHeader = "# cypakyr-meta 1";

std::string_view trim(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

bool hasControlChars(std::string_view s) noexcept {
    for (char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if ((c < 0x20 && c != '\t') || c == 0x7F) {
            return true;
        }
    }
    return false;
}

bool isValidPropertyKey(std::string_view k) noexcept {
    if (k.empty() || k.size() > 128) {
        return false;
    }
    for (char c : k) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                        c == '.' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

Status bad(const std::string& what) { return Status(ErrorCode::Corrupt, ".meta: " + what); }

} // namespace

bool isValidAssetIdentifier(std::string_view id) noexcept {
    if (id.empty() || id.size() > 64) {
        return false;
    }
    for (char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

Result<ByteBuffer> TextMetaCodec::encode(const AssetMeta& meta) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.TextMetaCodec.encode");
    if (meta.uuid.isNil()) {
        return Status(ErrorCode::InvalidArgument, "meta uuid is nil");
    }
    if (!isValidAssetIdentifier(meta.type) || !isValidAssetIdentifier(meta.category)) {
        return Status(ErrorCode::InvalidArgument, "invalid meta type or category");
    }
    if (meta.dependencies.size() > kMaxDependencies || meta.properties.size() > kMaxProperties) {
        return Status(ErrorCode::LimitExceeded, "too many meta dependencies or properties");
    }
    std::string text;
    text += kHeader;
    text += "\nuuid = " + meta.uuid.toString();
    text += "\ntype = " + meta.type;
    text += "\ncategory = " + meta.category;
    for (const auto& dep : meta.dependencies) {
        text += "\ndependency = " + dep.toString();
    }
    for (const auto& [key, value] : meta.properties) {
        if (!isValidPropertyKey(key) || value.size() > kMaxFieldLength || hasControlChars(value) ||
            trim(value) != value) {
            return Status(ErrorCode::InvalidArgument, "property not representable: " + key);
        }
        text += "\nprop." + key + " = " + value;
    }
    text += "\n";
    return ByteBuffer(text.begin(), text.end());
}

Result<AssetMeta> TextMetaCodec::decode(ByteSpan bytes) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.TextMetaCodec.decode");
    if (bytes.size() > kMaxSize) {
        return Status(ErrorCode::LimitExceeded, ".meta file too large");
    }
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    AssetMeta meta;
    bool haveUuid = false;
    bool haveType = false;
    bool haveCategory = false;
    bool first = true;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t eol = text.find('\n', pos);
        const std::string_view rawLine = text.substr(pos, eol == std::string_view::npos ? std::string_view::npos : eol - pos);
        pos = eol == std::string_view::npos ? text.size() + 1 : eol + 1;
        const std::string_view line = trim(rawLine);
        if (first) {
            first = false;
            if (line != kHeader) {
                return bad("missing '# cypakyr-meta 1' header");
            }
            continue;
        }
        if (line.empty() || line.front() == '#') {
            continue;
        }
        if (hasControlChars(line)) {
            return bad("control character");
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            return bad("expected 'key = value'");
        }
        const std::string_view key = trim(line.substr(0, eq));
        const std::string_view value = trim(line.substr(eq + 1));
        if (value.size() > kMaxFieldLength) {
            return bad("value too long");
        }
        if (key == "uuid") {
            const auto id = AssetUuid::parse(value);
            if (haveUuid || !id || id->isNil()) {
                return bad("invalid or duplicate uuid");
            }
            meta.uuid = *id;
            haveUuid = true;
        } else if (key == "type") {
            if (haveType || !isValidAssetIdentifier(value)) {
                return bad("invalid or duplicate type");
            }
            meta.type = std::string(value);
            haveType = true;
        } else if (key == "category") {
            if (haveCategory || !isValidAssetIdentifier(value)) {
                return bad("invalid or duplicate category");
            }
            meta.category = std::string(value);
            haveCategory = true;
        } else if (key == "dependency") {
            const auto id = AssetUuid::parse(value);
            if (!id || id->isNil()) {
                return bad("invalid dependency uuid");
            }
            if (meta.dependencies.size() >= kMaxDependencies) {
                return Status(ErrorCode::LimitExceeded, ".meta: too many dependencies");
            }
            meta.dependencies.push_back(*id);
        } else if (key.substr(0, 5) == "prop.") {
            const std::string_view prop = key.substr(5);
            if (!isValidPropertyKey(prop)) {
                return bad("invalid property key");
            }
            if (meta.properties.size() >= kMaxProperties) {
                return Status(ErrorCode::LimitExceeded, ".meta: too many properties");
            }
            if (!meta.properties.emplace(std::string(prop), std::string(value)).second) {
                return bad("duplicate property");
            }
        } else {
            return bad("unknown key '" + std::string(key.substr(0, 64)) + "'");
        }
    }
    if (first) {
        return bad("empty file");
    }
    if (!haveUuid || !haveType) {
        return bad("uuid and type are required");
    }
    return meta;
}

} // namespace cypakyr
