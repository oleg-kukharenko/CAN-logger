#include "sys/clock_control.hpp"

#include <cerrno>
#include <ctime>
#include <system_error>

namespace canlog {

std::string set_realtime_ns(std::int64_t ns) {
    constexpr std::int64_t kNsPerSecond = 1'000'000'000;
    timespec time{};
    time.tv_sec = static_cast<time_t>(ns / kNsPerSecond);
    time.tv_nsec = static_cast<long>(ns % kNsPerSecond);
    if (::clock_settime(CLOCK_REALTIME, &time) != 0) {
        return std::system_category().message(errno);
    }
    return {};
}

}  // namespace canlog
