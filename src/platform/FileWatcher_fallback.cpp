// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Platforms without a native backend: createFileWatcher() falls back to the polling watcher.
#if !defined(_WIN32) && !defined(__linux__) && !defined(__ANDROID__) && !defined(__APPLE__)

#include "FileWatcherBackends.h"

namespace cypakyr::detail {

std::unique_ptr<IFileWatcher> createNativeFileWatcher(const FileWatcherConfig& config) {
    (void)config;
    return nullptr;
}

} // namespace cypakyr::detail

#endif
