// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"

#include <cstdint>
#include <filesystem>
#include <memory>

namespace cypakyr {

/// Random-access, immutable byte source (file, memory map, memory buffer, Android asset, ...).
/// `readAt` must be safe to call concurrently from several threads (positional reads, no shared cursor).
class IByteSource {
public:
    virtual ~IByteSource() = default;

    [[nodiscard]] virtual std::uint64_t size() const noexcept = 0;
    /// Reads up to `dst.size()` bytes at `offset` (short only at end of source). `offset > size()` is an error.
    [[nodiscard]] virtual Result<std::size_t> readAt(std::uint64_t offset, MutableByteSpan dst) const = 0;
    /// Non-null when the whole source is addressable in memory (memory map / buffer): zero-copy reads.
    [[nodiscard]] virtual const Byte* mappedData() const noexcept { return nullptr; }
};

/// Opens a native file for positional reads. When `memoryMap` is true the file is mapped read-only (falls back
/// to positional reads if mapping is not possible, e.g. empty files).
[[nodiscard]] Result<std::shared_ptr<IByteSource>> openFileByteSource(const std::filesystem::path& path,
                                                                    bool memoryMap = false);

/// Wraps an immutable in-memory buffer.
[[nodiscard]] std::shared_ptr<IByteSource> makeMemoryByteSource(std::shared_ptr<const ByteBuffer> buffer);

/// Exposes the sub-range `[offset, offset + size)` of another source (e.g. a .cypak stored inside an APK).
[[nodiscard]] Result<std::shared_ptr<IByteSource>> makeSubByteSource(std::shared_ptr<IByteSource> parent,
                                                                   std::uint64_t offset, std::uint64_t size);

/// Reads exactly `dst.size()` bytes or fails with ErrorCode::Truncated.
[[nodiscard]] Status readExact(const IByteSource& source, std::uint64_t offset, MutableByteSpan dst);

} // namespace cypakyr
