// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#define CYPAKYR_VERSION_MAJOR 0
#define CYPAKYR_VERSION_MINOR 2
#define CYPAKYR_VERSION_PATCH 1
#define CYPAKYR_VERSION_STRING "0.2.1"

namespace cypakyr {

struct LibraryVersion {
    int major;
    int minor;
    int patch;
    const char* text;
};

[[nodiscard]] constexpr LibraryVersion libraryVersion() noexcept {
    return {CYPAKYR_VERSION_MAJOR, CYPAKYR_VERSION_MINOR, CYPAKYR_VERSION_PATCH, CYPAKYR_VERSION_STRING};
}

} // namespace cypakyr
