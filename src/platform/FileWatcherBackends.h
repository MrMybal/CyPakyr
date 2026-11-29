// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Private: native file-watcher factory implemented by exactly one platform source file.
#pragma once

#include "cypakyr/vfs/FileWatcher.h"

#include <memory>

namespace cypakyr::detail {

/// Returns the native watcher for this platform, or nullptr when none is available (polling fallback).
std::unique_ptr<IFileWatcher> createNativeFileWatcher(const FileWatcherConfig& config);

} // namespace cypakyr::detail
