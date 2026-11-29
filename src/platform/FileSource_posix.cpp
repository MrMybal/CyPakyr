// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// POSIX positional file reads (pread) and read-only memory mapping (mmap). Linux, macOS, Android.
#if !defined(_WIN32)

#include "cypakyr/core/ByteSource.h"

#include <cerrno>
#include <cstring>
#include <algorithm>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cypakyr {
namespace {

class PosixFileSource final : public IByteSource {
public:
    PosixFileSource(int fd, std::uint64_t size, const Byte* view) : fd_(fd), size_(size), view_(view) {}

    ~PosixFileSource() override {
        if (view_ != nullptr) {
            ::munmap(const_cast<Byte*>(view_), static_cast<std::size_t>(size_));
        }
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }

    PosixFileSource(const PosixFileSource&) = delete;
    PosixFileSource& operator=(const PosixFileSource&) = delete;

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
            const ssize_t got = ::pread(fd_, dst.data() + done, count - done, static_cast<off_t>(offset + done));
            if (got < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return Status(ErrorCode::IoError, std::string("pread failed: ") + std::strerror(errno));
            }
            if (got == 0) {
                break;
            }
            done += static_cast<std::size_t>(got);
        }
        return done;
    }

    const Byte* mappedData() const noexcept override { return view_; }

private:
    int fd_;
    std::uint64_t size_;
    const Byte* view_;
};

} // namespace

Result<std::shared_ptr<IByteSource>> openFileByteSource(const std::filesystem::path& path, bool memoryMap) {
    int flags = O_RDONLY;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    const int fd = ::open(path.c_str(), flags);
    if (fd < 0) {
        if (errno == ENOENT || errno == ENOTDIR) {
            return Status(ErrorCode::NotFound, "file not found: " + path.string());
        }
        return Status(ErrorCode::IoError, std::string("open failed: ") + std::strerror(errno));
    }
    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        ::close(fd);
        return Status(ErrorCode::IoError, "not a regular file: " + path.string());
    }
    const auto size = static_cast<std::uint64_t>(st.st_size);
    const Byte* view = nullptr;
    if (memoryMap && size > 0) {
        void* p = ::mmap(nullptr, static_cast<std::size_t>(size), PROT_READ, MAP_PRIVATE, fd, 0);
        if (p != MAP_FAILED) {
            view = static_cast<const Byte*>(p);
        }
    }
    return std::shared_ptr<IByteSource>(std::make_shared<PosixFileSource>(fd, size, view));
}

} // namespace cypakyr

#endif // !_WIN32
