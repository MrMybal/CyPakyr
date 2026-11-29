// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Android only: mounts the APK "assets/" folder through AAssetManager. Compiled when targeting the Android NDK.
#pragma once

#if defined(__ANDROID__)

#include "cypakyr/core/ByteSource.h"
#include "cypakyr/vfs/MountPoint.h"

#include <memory>
#include <string>

struct AAssetManager;

namespace cypakyr {

/// Read-only mount over APK assets. `assetRoot` is a folder inside assets/ ("" = assets root).
/// Note: AAssetManager cannot enumerate sub-directories reliably, so `list()` reports files only.
/// Prefer shipping one `base.cypak` stored *uncompressed* in the APK and opening it with `openApkAssetByteSource`
/// + PakReader: entries are then read with pread() directly from the APK file descriptor.
class AndroidApkMount final : public IMount {
public:
    AndroidApkMount(AAssetManager* manager, std::string assetRoot = {});

    [[nodiscard]] std::string_view kind() const noexcept override { return "AndroidApk"; }
    [[nodiscard]] Result<FileStat> stat(std::string_view rel) const override;
    [[nodiscard]] Result<std::size_t> readRange(std::string_view rel, std::uint64_t offset,
                                                MutableByteSpan dst) const override;
    [[nodiscard]] Status list(std::string_view relDir, std::vector<DirEntry>& out) const override;

private:
    [[nodiscard]] Result<std::string> assetPath(std::string_view rel) const;

    AAssetManager* manager_;
    std::string root_;
};

/// Random-access byte source over one APK asset (uses the APK file descriptor when the asset is stored
/// uncompressed, otherwise a mutex-protected AAsset stream).
[[nodiscard]] Result<std::shared_ptr<IByteSource>> openApkAssetByteSource(AAssetManager* manager,
                                                                        const std::string& assetPath);

} // namespace cypakyr

#endif // __ANDROID__
