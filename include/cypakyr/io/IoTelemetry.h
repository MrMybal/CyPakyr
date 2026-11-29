// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#pragma once

#include "cypakyr/core/Types.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <vector>

namespace cypakyr {

struct IoTelemetrySnapshot {
    std::uint64_t submitted = 0;
    std::uint64_t completed = 0; ///< successful
    std::uint64_t failed = 0;
    std::uint64_t cancelled = 0;
    std::uint64_t bytesRead = 0;
    std::uint64_t bytesWritten = 0;
    std::size_t pending = 0;
    std::size_t inFlight = 0;
    std::array<std::uint64_t, kIoPriorityCount> completedByPriority{};
    double uptimeSeconds = 0.0;
    double busySeconds = 0.0;      ///< cumulated time workers spent executing requests
    double throughputMBps = 0.0;   ///< bytesRead / busySeconds (per-worker effective bandwidth)
    double latencyP50Ms = 0.0;     ///< submit -> completion, over the last `kLatencyWindow` requests
    double latencyP99Ms = 0.0;
    double latencyMaxMs = 0.0;
};

/// Thread-safe I/O counters and latency histogram (sliding window).
class IoTelemetry {
public:
    static constexpr std::size_t kLatencyWindow = 4096;

    IoTelemetry();

    void onSubmitted() noexcept;
    void onFinished(IoPriority priority, bool ok, bool cancelled, std::uint64_t bytesRead,
                    std::uint64_t bytesWritten, double latencyMs, double busySeconds) noexcept;
    [[nodiscard]] IoTelemetrySnapshot snapshot(std::size_t pending, std::size_t inFlight) const;
    void reset();

private:
    mutable std::mutex mutex_;
    std::chrono::steady_clock::time_point start_;
    IoTelemetrySnapshot counters_;
    std::vector<double> latencies_;
    std::size_t latencyCursor_ = 0;
};

} // namespace cypakyr
