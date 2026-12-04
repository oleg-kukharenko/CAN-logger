// The Pi's clock and the phone's.
//
// The phone sends its time at every connection (POST /time). The logger
// marks both clocks in the log:
//   time phone_ms=P pi_ms=Q offset_ms=P-Q clock=SOURCE
// and, when its own clock is not set (no NTP, no RTC, not set by a phone in
// this boot) and the two differ more than set_threshold_ms, sets it from the
// phone:
//   clock_set source=phone offset_ms=D        or   clock_not_set reason=TEXT
// Times already written are never changed: the offset is in the marker.
#pragma once

#include "canlog/config.hpp"
#include "log_queue.hpp"
#include "sys/boot.hpp"

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace canlog {

enum class ClockSource : std::uint8_t { unset, rtc, phone, ntp };

const char* clock_source_name(ClockSource source);

class TimeKeeper {
public:
    struct Settings {
        TimeConfig time;
        std::filesystem::path state_dir;
        std::string boot_id;
        // Sets CLOCK_REALTIME; returns what failed, empty on success.
        std::function<std::string(std::int64_t ns)> set_clock;
    };

    TimeKeeper(Settings settings, LogQueue& markers);

    [[nodiscard]] ClockSource clock() const;

    struct Report {
        bool accepted = false;       // false: the phone's time is before earliest_ms
        std::int64_t pi_ms = 0;      // after a setting, the new time
        std::int64_t offset_ms = 0;  // phone minus Pi, before any setting
        ClockSource clock = ClockSource::unset;
    };
    Report phone_time(std::int64_t phone_ms);

private:
    void mark(std::string text);

    Settings settings_;
    LogQueue& markers_;
    BootMark set_by_phone_;
    std::mutex mutex_;
};

}  // namespace canlog
