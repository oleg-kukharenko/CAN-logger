#include "time_keeper.hpp"

#include "clock.hpp"
#include "log.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <utility>

namespace canlog {
namespace {

std::int64_t wall_ms() {
    return realtime_ns() / kNsPerMs;
}

bool file_says_one(const std::filesystem::path& file) {
    std::ifstream in(file);
    int value = 0;
    in >> value;
    return in && value == 1;
}

}  // namespace

const char* clock_source_name(ClockSource source) {
    switch (source) {
        case ClockSource::unset:
            return "unset";
        case ClockSource::rtc:
            return "rtc";
        case ClockSource::phone:
            return "phone";
        case ClockSource::ntp:
            return "ntp";
    }
    return "unset";
}

TimeKeeper::TimeKeeper(Settings settings, LogQueue& markers)
    : settings_(std::move(settings)),
      markers_(markers),
      set_by_phone_(settings_.state_dir / "clock", "phone", settings_.boot_id) {}

ClockSource TimeKeeper::clock() const {
    if (std::filesystem::exists(settings_.time.ntp_synchronized_file)) {
        return ClockSource::ntp;
    }
    if (set_by_phone_.present()) {
        return ClockSource::phone;
    }
    if (file_says_one(settings_.time.rtc_hctosys_file)) {
        return ClockSource::rtc;
    }
    return ClockSource::unset;
}

TimeKeeper::Report TimeKeeper::phone_time(std::int64_t phone_ms) {
    const std::lock_guard lock(mutex_);
    Report report;
    report.pi_ms = wall_ms();
    report.offset_ms = phone_ms - report.pi_ms;
    report.clock = clock();
    if (phone_ms < settings_.time.earliest_ms) {
        mark("time_refused phone_ms=" + std::to_string(phone_ms));
        return report;
    }
    report.accepted = true;
    mark("time phone_ms=" + std::to_string(phone_ms) + " pi_ms=" + std::to_string(report.pi_ms) +
         " offset_ms=" + std::to_string(report.offset_ms) +
         " clock=" + clock_source_name(report.clock));
    if (report.clock != ClockSource::unset ||
        std::llabs(report.offset_ms) <= static_cast<long long>(settings_.time.set_threshold_ms)) {
        return report;
    }
    const std::string failed = settings_.set_clock(phone_ms * kNsPerMs);
    if (!failed.empty()) {
        mark("clock_not_set reason=" + failed);
        log_line("Pi clock not set from the phone: " + failed);
        return report;
    }
    set_by_phone_.set();
    report.pi_ms = wall_ms();
    report.clock = ClockSource::phone;
    mark("clock_set source=phone offset_ms=" + std::to_string(report.offset_ms));
    log_line("Pi clock set from the phone, offset " + std::to_string(report.offset_ms) + " ms");
    return report;
}

void TimeKeeper::mark(std::string text) {
    markers_.push(Marker{realtime_ns(), std::move(text)});
}

}  // namespace canlog
