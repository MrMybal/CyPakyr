// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Win32 positional file reads (ReadFile + OVERLAPPED offsets) and read-only memory mapping.
#if defined(_WIN32)

#include "cypakyr/core/ByteSource.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstring>

namespace cypakyr {
namespace {

std::string lastErrorText(const char* what) {
    return std::string(what) + " (Win32 error " + std::to_string(::GetLastError()) + ")";
}

class Win32FileSource final : public IByteSource {
public:
    Win32FileSource(HANDLE file, std::uint64_t size, HANDLE mapping, const Byte* view)
        : file_(file), size_(size), mapping_(mapping), view_(view) {}

    ~Win32FileSource() override {
        if (view_ != nullptr) {
            ::UnmapViewOfFile(view_);
        }
        if (mapping_ != nullptr) {
            ::CloseHandle(mapping_);
        }
        if (file_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(file_);
        }
    }

    Win32FileSource(const Win32FileSource&) = delete;
    Win32FileSource& operator=(const Win32FileSource&) = delete;

    std::uint64_t size() const noexcept override { return size_; }

    Result<std::size_t> readAt(std::uint64_t offset, MutableByteSpan dst) const override {
        if (offset > size_) {
            return Status(ErrorCode::InvalidArgument, "read offset beyond end of file");
        }
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(dst.size(), size_ - offset));
        if (count == 0) {
            return std::size_t{0};
        }
        if (view_ != nullptr) {
            std::memcpy(dst.data(), view_ + offset, count);
            return count;
        }
        std::size_t done = 0;
        while (done < count) {
            const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(count - done, 1u << 30));
            OVERLAPPED ov{};
            const std::uint64_t at = offset + done;
            ov.Offset = static_cast<DWORD>(at & 0xFFFFFFFFull);
            ov.OffsetHigh = static_cast<DWORD>(at >> 32);
            DWORD got = 0;
            if (!::ReadFile(file_, dst.data() + done, chunk, &got, &ov)) {
                if (::GetLastError() == ERROR_HANDLE_EOF) {
                    break;
                }
                return Status(ErrorCode::IoError, lastErrorText("ReadFile failed"));
            }
            if (got == 0) {
                break;
            }
            done += got;
        }
        return done;
    }

    const Byte* mappedData() const noexcept override { return view_; }

private:
    HANDLE file_;
    std::uint64_t size_;
    HANDLE mapping_;
    const Byte* view_;
};

} // namespace

Result<std::shared_ptr<IByteSource>> openFileByteSource(const std::filesystem::path& path, bool memoryMap) {
    HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return Status(ErrorCode::NotFound, "file not found: " + path.string());
        }
        return Status(ErrorCode::IoError, "CreateFileW failed (Win32 error " + std::to_string(err) + ")");
    }
    LARGE_INTEGER li{};
    if (!::GetFileSizeEx(file, &li)) {
        ::CloseHandle(file);
        return Status(ErrorCode::IoError, lastErrorText("GetFileSizeEx failed"));
    }
    const auto size = static_cast<std::uint64_t>(li.QuadPart);
    HANDLE mapping = nullptr;
    const Byte* view = nullptr;
    if (memoryMap && size > 0) {
        mapping = ::CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (mapping != nullptr) {
            view = static_cast<const Byte*>(::MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
            if (view == nullptr) {
                ::CloseHandle(mapping);
                mapping = nullptr;
            }
        }
    }
    return std::shared_ptr<IByteSource>(std::make_shared<Win32FileSource>(file, size, mapping, view));
}

} // namespace cypakyr

#endif // _WIN32
