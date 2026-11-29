// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "cypakyr/core/ByteSource.h"

#include <algorithm>
#include <cstring>

namespace cypakyr {
namespace {

class MemoryByteSource final : public IByteSource {
public:
    explicit MemoryByteSource(std::shared_ptr<const ByteBuffer> buffer) : buffer_(std::move(buffer)) {}

    std::uint64_t size() const noexcept override { return buffer_ ? buffer_->size() : 0; }

    Result<std::size_t> readAt(std::uint64_t offset, MutableByteSpan dst) const override {
        const std::uint64_t total = size();
        if (offset > total) {
            return Status(ErrorCode::InvalidArgument, "read offset beyond end of buffer");
        }
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(dst.size(), total - offset));
        if (count > 0) {
            std::memcpy(dst.data(), buffer_->data() + offset, count);
        }
        return count;
    }

    const Byte* mappedData() const noexcept override {
        return (buffer_ && !buffer_->empty()) ? buffer_->data() : nullptr;
    }

private:
    std::shared_ptr<const ByteBuffer> buffer_;
};

class SubByteSource final : public IByteSource {
public:
    SubByteSource(std::shared_ptr<IByteSource> parent, std::uint64_t offset, std::uint64_t size)
        : parent_(std::move(parent)), offset_(offset), size_(size) {}

    std::uint64_t size() const noexcept override { return size_; }

    Result<std::size_t> readAt(std::uint64_t offset, MutableByteSpan dst) const override {
        if (offset > size_) {
            return Status(ErrorCode::InvalidArgument, "read offset beyond end of sub-range");
        }
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(dst.size(), size_ - offset));
        return parent_->readAt(offset_ + offset, dst.first(count));
    }

    const Byte* mappedData() const noexcept override {
        const Byte* base = parent_->mappedData();
        return base ? base + offset_ : nullptr;
    }

private:
    std::shared_ptr<IByteSource> parent_;
    std::uint64_t offset_;
    std::uint64_t size_;
};

} // namespace

std::shared_ptr<IByteSource> makeMemoryByteSource(std::shared_ptr<const ByteBuffer> buffer) {
    return std::make_shared<MemoryByteSource>(std::move(buffer));
}

Result<std::shared_ptr<IByteSource>> makeSubByteSource(std::shared_ptr<IByteSource> parent, std::uint64_t offset,
                                                       std::uint64_t size) {
    if (!parent) {
        return Status(ErrorCode::InvalidArgument, "null parent source");
    }
    const std::uint64_t total = parent->size();
    if (offset > total || size > total - offset) {
        return Status(ErrorCode::InvalidArgument, "sub-range outside parent source");
    }
    return std::shared_ptr<IByteSource>(std::make_shared<SubByteSource>(std::move(parent), offset, size));
}

Status readExact(const IByteSource& source, std::uint64_t offset, MutableByteSpan dst) {
    const std::uint64_t total = source.size();
    if (offset > total || dst.size() > total - offset) {
        return Status(ErrorCode::Truncated, "read past end of source");
    }
    auto got = source.readAt(offset, dst);
    if (!got) {
        return got.status();
    }
    if (*got != dst.size()) {
        return Status(ErrorCode::Truncated, "short read");
    }
    return Status::success();
}

} // namespace cypakyr
