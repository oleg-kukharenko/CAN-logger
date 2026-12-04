#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "clock.hpp"
#include "support/process.hpp"
#include "time_keeper.hpp"

#include <chrono>
#include <fstream>
#include <string>
#include <variant>
#include <vector>

namespace {

using canlog::ClockSource;
using std::chrono::milliseconds;

constexpr std::int64_t kEarliest = 1735689600000;  // 2025-01-01
constexpr std::uint32_t kThreshold = 2000;

// A TimeKeeper with its own files; the clock is never really set.
class Stand {
public:
    explicit Stand(std::string set_failure = "") : failure_(std::move(set_failure)) {
        reset();
    }

    void reset(const std::string& boot = "boot-1") {
        keeper_ = std::make_unique<canlog::TimeKeeper>(
            canlog::TimeKeeper::Settings{
                .time = {.set_threshold_ms = kThreshold,
                         .earliest_ms = kEarliest,
                         .ntp_synchronized_file = dir_.path() / "synchronized",
                         .rtc_hctosys_file = dir_.path() / "hctosys"},
                .state_dir = dir_.path() / "state",
                .boot_id = boot,
                .set_clock =
                    [this](std::int64_t ns) {
                        set_.push_back(ns);
                        return failure_;
                    }},
            queue_);
    }

    canlog::TimeKeeper& keeper() {
        return *keeper_;
    }
    void ntp_synchronized() const {
        std::ofstream(dir_.path() / "synchronized") << "";
    }
    void rtc_set_the_clock() const {
        std::ofstream(dir_.path() / "hctosys") << "1\n";
    }
    [[nodiscard]] const std::vector<std::int64_t>& set() const {
        return set_;
    }
    std::vector<std::string> markers() {
        canlog::LogQueue::Batch batch;
        queue_.pop(batch, milliseconds(0));
        std::vector<std::string> texts;
        texts.reserve(batch.items.size());
        for (const auto& item : batch.items) {
            texts.push_back(std::get<canlog::Marker>(item).text);
        }
        return texts;
    }

private:
    support::TempDir dir_{"canlog_time_"};
    canlog::LogQueue queue_{16};
    std::string failure_;
    std::vector<std::int64_t> set_;
    std::unique_ptr<canlog::TimeKeeper> keeper_;
};

std::int64_t now_ms() {
    return canlog::realtime_ns() / canlog::kNsPerMs;
}

}  // namespace

TEST_CASE("the source of the clock: NTP, then a phone in this boot, then the RTC") {
    Stand stand;
    CHECK(stand.keeper().clock() == ClockSource::unset);
    stand.rtc_set_the_clock();
    CHECK(stand.keeper().clock() == ClockSource::rtc);
    stand.ntp_synchronized();
    CHECK(stand.keeper().clock() == ClockSource::ntp);
    CHECK(std::string(canlog::clock_source_name(ClockSource::ntp)) == "ntp");
}

TEST_CASE("a clock that is set is never changed: only the marker") {
    Stand stand;
    stand.ntp_synchronized();
    const auto report = stand.keeper().phone_time(now_ms() + 3'600'000);
    CHECK(report.accepted);
    CHECK(report.clock == ClockSource::ntp);
    CHECK(report.offset_ms >= 3'599'000);
    CHECK(stand.set().empty());
    const auto markers = stand.markers();
    REQUIRE(markers.size() == 1);
    CHECK(markers[0].starts_with("time phone_ms="));
    CHECK(markers[0].ends_with(" clock=ntp"));
}

TEST_CASE("an unset clock close to the phone's is left alone") {
    Stand stand;
    const auto report = stand.keeper().phone_time(now_ms() + 500);
    CHECK(report.clock == ClockSource::unset);
    CHECK(stand.set().empty());
    CHECK(stand.markers().size() == 1);
}

TEST_CASE("an unset clock far from the phone's is set, and stays 'phone' in this boot") {
    Stand stand;
    const std::int64_t phone = now_ms() + 86'400'000;
    const auto report = stand.keeper().phone_time(phone);
    CHECK(report.accepted);
    CHECK(report.clock == ClockSource::phone);
    REQUIRE(stand.set().size() == 1);
    CHECK(stand.set()[0] == phone * canlog::kNsPerMs);
    const auto markers = stand.markers();
    REQUIRE(markers.size() == 2);
    CHECK(markers[0].ends_with(" clock=unset"));
    CHECK(markers[1].starts_with("clock_set source=phone offset_ms="));

    // A restart of the logger: still set by the phone. A reboot: not.
    stand.reset("boot-1");
    CHECK(stand.keeper().clock() == ClockSource::phone);
    stand.keeper().phone_time(phone + 1'000'000);
    CHECK(stand.set().size() == 1);
    stand.reset("boot-2");
    CHECK(stand.keeper().clock() == ClockSource::unset);
}

TEST_CASE("without the right to set the clock: said in the log, the source stays unset") {
    Stand stand("Operation not permitted");
    const auto report = stand.keeper().phone_time(now_ms() - 86'400'000);
    CHECK(report.clock == ClockSource::unset);
    CHECK(stand.set().size() == 1);
    const auto markers = stand.markers();
    REQUIRE(markers.size() == 2);
    CHECK(markers[1] == "clock_not_set reason=Operation not permitted");
    CHECK(stand.keeper().clock() == ClockSource::unset);
}

TEST_CASE("a phone time before earliest_ms is not believed") {
    Stand stand;
    const auto report = stand.keeper().phone_time(kEarliest - 1);
    CHECK_FALSE(report.accepted);
    CHECK(stand.set().empty());
    CHECK(stand.markers() ==
          std::vector<std::string>{"time_refused phone_ms=" + std::to_string(kEarliest - 1)});
}
