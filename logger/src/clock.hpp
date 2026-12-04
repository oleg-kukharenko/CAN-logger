// Time as the logger uses it: nanoseconds of the wall clock (file names,
// markers) and of the monotonic clock (periods and timeouts).
#pragma once

#include <chrono>
#include <cstdint>

namespace canlog {

struct LogTime {
    std::int64_t real_ns = 0;
    std::int64_t mono_ns = 0;
};

inline std::int64_t realtime_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

inline std::int64_t monotonic_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

inline LogTime log_time_now() {
    return {realtime_ns(), monotonic_ns()};
}

constexpr std::int64_t kNsPerMs = 1'000'000;
constexpr std::int64_t kNsPerSecond = 1'000'000'000;

}  // namespace canlog
