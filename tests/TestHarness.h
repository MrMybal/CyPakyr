// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Tiny dependency-free test harness (one executable per suite, registered with CTest).
#pragma once

#include "cypakyr/CyPakyr.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <random>
#include <string>
#include <system_error>

namespace cypakyr::test {

struct TestContext {
    int passed = 0;
    int failed = 0;

    void check(bool cond, const char* expr, const char* file, int line) {
        if (cond) {
            ++passed;
        } else {
            ++failed;
            std::cerr << "[FAIL] " << file << ":" << line << " -> " << expr << "\n";
        }
    }

    int summary(const char* suiteName) const {
        std::cout << "[" << suiteName << "] passed=" << passed << " failed=" << failed << "\n";
        return failed == 0 ? 0 : 1;
    }
};

/// The executor the suites give their I/O queues, as a host does (Cyngine gives its task pool's background
/// threads; its copy of this header gives exactly that). Here: a ThreadIoExecutor owned by the suite's main.
/// Eight threads: the largest number of reads a suite asks to run at the same time.
struct TestIo {
    TestIo() { current() = this; }
    ~TestIo() { current() = nullptr; }
    TestIo(const TestIo&) = delete;
    TestIo& operator=(const TestIo&) = delete;

    [[nodiscard]] static TestIo*& current() noexcept {
        static TestIo* instance = nullptr;
        return instance;
    }

    ThreadIoExecutor io{8};
};

/// The executor of the running suite (a TestIo must live in main).
[[nodiscard]] inline IIoExecutor& executor() noexcept { return TestIo::current()->io; }

/// Self-deleting temporary directory (unique per test run).
class TempDir {
public:
    explicit TempDir(const std::string& tag) {
        std::random_device rd;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() /
                ("cypakyr_" + tag + "_" + std::to_string(stamp) + "_" + std::to_string(rd()));
        std::filesystem::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    void writeFile(const std::string& rel, const std::string& content) const {
        std::u8string u8;
        for (char c : rel) {
            u8.push_back(static_cast<char8_t>(c));
        }
        const auto full = path_ / std::filesystem::path(u8);
        std::filesystem::create_directories(full.parent_path());
        std::FILE* f = nullptr;
#if defined(_WIN32)
        _wfopen_s(&f, full.c_str(), L"wb");
#else
        f = std::fopen(full.c_str(), "wb");
#endif
        if (f != nullptr) {
            std::fwrite(content.data(), 1, content.size(), f);
            std::fclose(f);
        }
    }

private:
    std::filesystem::path path_;
};

inline std::string toString(const ByteBuffer& b) { return std::string(b.begin(), b.end()); }

inline ByteBuffer toBytes(std::string_view s) { return ByteBuffer(s.begin(), s.end()); }

} // namespace cypakyr::test

#define CHECK(expr) ctx.check(static_cast<bool>(expr), #expr, __FILE__, __LINE__)
#define CHECK_EQ(a, b) ctx.check((a) == (b), #a " == " #b, __FILE__, __LINE__)
