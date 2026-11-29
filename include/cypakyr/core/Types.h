// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace cypakyr {

using Byte = std::uint8_t;
using ByteBuffer = std::vector<Byte>;
using ByteSpan = std::span<const Byte>;
using MutableByteSpan = std::span<Byte>;

/// A half-open byte range `[offset, offset + size)` inside a file.
struct ByteRange {
    std::uint64_t offset = 0;
    std::uint64_t size = 0;

    [[nodiscard]] constexpr std::uint64_t end() const noexcept { return offset + size; }
    friend constexpr bool operator==(const ByteRange&, const ByteRange&) = default;
};

/// I/O scheduling priority. Lower numeric value is served first.
enum class IoPriority : std::uint8_t {
    Critical = 0,   ///< Blocking the frame / player-visible (e.g. the next streamed mip in view).
    High = 1,       ///< Needed soon (level streaming ring).
    Normal = 2,     ///< Default.
    Background = 3, ///< Prefetch, editor thumbnails, telemetry.
};
inline constexpr std::size_t kIoPriorityCount = 4;

/// Mount priority: higher value wins when several mounts provide the same virtual path.
using MountPriority = std::int32_t;

namespace MountPriorities {
inline constexpr MountPriority Base = 0;        ///< base.cypak
inline constexpr MountPriority Dlc = 100;       ///< DLC packs
inline constexpr MountPriority Patch = 100;     ///< Incremental patch paks (may carry tombstones)
inline constexpr MountPriority Mod = 200;       ///< User mods
inline constexpr MountPriority DevLocal = 1000; ///< Loose files on disk (editor / dev builds)
} // namespace MountPriorities

} // namespace cypakyr
