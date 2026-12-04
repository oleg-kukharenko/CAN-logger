#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "record_switch.hpp"
#include "support/process.hpp"

#include <vector>

namespace {

const std::string kBoot = "11111111-2222-3333-4444-555555555555";
const std::string kNextBoot = "66666666-7777-8888-9999-000000000000";

}  // namespace

TEST_CASE("records by default; a stop is kept across restarts of the logger") {
    const support::TempDir dir("canlog_switch_");
    {
        canlog::RecordSwitch first(dir.path() / "state", kBoot);
        CHECK(first.recording());
        int changes = 0;
        CHECK(first.set(false, [&changes] { ++changes; }));
        CHECK_FALSE(first.set(false, [&changes] { ++changes; }));
        CHECK(changes == 1);
        CHECK_FALSE(first.recording());
    }
    const canlog::RecordSwitch restarted(dir.path() / "state", kBoot);
    CHECK_FALSE(restarted.recording());
}

TEST_CASE("a reboot starts the recording again") {
    const support::TempDir dir("canlog_switch_");
    canlog::RecordSwitch(dir.path(), kBoot).set(false, [] {});
    CHECK(canlog::RecordSwitch(dir.path(), kNextBoot).recording());
}

TEST_CASE("a start removes the stop") {
    const support::TempDir dir("canlog_switch_");
    canlog::RecordSwitch s(dir.path(), kBoot);
    s.set(false, [] {});
    std::vector<bool> seen;
    CHECK(s.set(true, [&] { seen.push_back(s.recording()); }));
    CHECK(seen == std::vector<bool>{true});
    CHECK(canlog::RecordSwitch(dir.path(), kBoot).recording());
    CHECK_FALSE(std::filesystem::exists(dir.path() / "record"));
}
