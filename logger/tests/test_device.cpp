// The device and its modes, on ports that only remember what was asked:
// which ports come up and go down on a switch, in which order, what the
// status says, what a switch request is refused for.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "device.hpp"
#include "support/fake_link.hpp"
#include "support/process.hpp"

#include <poll.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <variant>
#include <vector>

namespace {

using canlog::Device;
using canlog::LoggerView;
using std::chrono::milliseconds;

std::filesystem::path idle_program(const std::filesystem::path& dir, const std::string& name) {
    const auto path = dir / name;
    std::ofstream(path) << "#!/bin/sh\nexec sleep 60\n";
    std::filesystem::permissions(path, std::filesystem::perms::owner_all);
    return path;
}

struct Fixture {
    support::TempDir dir{"canlog_device_"};
    support::PortLog ports;
    canlog::Config config = make_config();
    canlog::LogQueue queue{1000};
    canlog::FrameRing ring{100};
    canlog::PgnSet pgns;
    canlog::RecordSwitch record_switch{dir.path() / "state", "boot"};
    Device device{{.config = &config,
                   .queue = &queue,
                   .ring = &ring,
                   .pgns = &pgns,
                   .record_switch = &record_switch,
                   .boot_id = "boot",
                   .make_link = support::fake_links(ports)}};

    [[nodiscard]] canlog::Config make_config() const {
        canlog::Config c = canlog::Config::load(CANLOG_DEFAULT_CONFIG);
        c.storage.log_dir = dir.path() / "logs";
        c.storage.state_dir = dir.path() / "state";
        c.generators.bus_gen = idle_program(dir.path(), "bus-gen");
        c.generators.ecu_sim = idle_program(dir.path(), "ecu-sim");
        c.generators.scenario_dir = dir.path() / "scenarios";
        c.generators.run_dir = dir.path() / "run";
        std::filesystem::create_directories(c.generators.scenario_dir);
        std::ofstream(c.generators.scenario_dir / "emulator.yaml") << "";
        std::ofstream(c.generators.scenario_dir / "other.yaml") << "";
        c.device.mode = "gen";
        c.device.modes = {
            {.name = "gen",
             .record = {},
             .requests = {},
             .generators = {{.bus = "B", .bus_gen = "p0", .ecu_sim = "p1", .bitrate = 250000}},
             .replay = {},
             .ack = {{.port = "p2", .bitrate = 250000}}},
            {.name = "ack",
             .record = {},
             .requests = {},
             .generators = {},
             .replay = {},
             .ack = {{.port = "p3", .bitrate = 500000}}}};
        return c;
    }

    // The markers pushed so far.
    std::vector<std::string> markers() {
        canlog::LogQueue::Batch batch;
        queue.pop(batch, milliseconds(10));
        std::vector<std::string> texts;
        for (const auto& item : batch.items) {
            if (const auto* marker = std::get_if<canlog::Marker>(&item)) {
                texts.push_back(marker->text);
            }
        }
        return texts;
    }

    bool woken() const {
        pollfd wait{.fd = device.wake_fd(), .events = POLLIN, .revents = 0};
        return ::poll(&wait, 1, 0) == 1;
    }
};

bool has(const std::vector<std::string>& texts, const std::string& start) {
    return std::any_of(texts.begin(), texts.end(),
                       [&start](const std::string& t) { return t.starts_with(start); });
}

}  // namespace

TEST_CASE("the boot mode: generator ports, then the acknowledging port; status of the mode") {
    Fixture f;
    f.device.start(0);
    CHECK(f.ports.lines() == std::vector<std::string>{"p0 up 250000 restart 100 txq 100",
                                                      "p1 up 250000 restart 100 txq 100",
                                                      "p2 up 250000 restart 100 txq 100"});
    canlog::Status s;
    f.device.fill(s, true);
    CHECK(s.mode == "gen");
    REQUIRE(s.modes.size() == 2);
    CHECK(s.modes[0].generators == std::vector<std::string>{"B"});
    CHECK_FALSE(s.modes[1].request.has_value());
    CHECK(s.scenario == "emulator");
    CHECK(s.scenarios == std::vector<std::string>{"emulator", "other"});
    CHECK(s.buses.empty());
    CHECK_FALSE(s.request_port.has_value());
    CHECK_FALSE(s.replay.has_value());
    REQUIRE(s.generators.size() == 1);
    CHECK(s.generators[0].programs.at(1).interface == "p1");
    CHECK_FALSE(f.device.has_request_port());
    const auto markers = f.markers();
    CHECK(has(markers, "mode name=gen scenario=emulator"));
    CHECK(has(markers, "generator_start bus=B program=bus-gen interface=p0"));
}

TEST_CASE(
    "a switch: refused for what does not exist, nothing for the same, else done at the next step") {
    Fixture f;
    f.device.start(0);
    CHECK(f.device.request_switch("field", std::nullopt).error == "no mode field");
    CHECK(f.device.request_switch("gen", std::string("none")).error == "no scenario none");
    CHECK_FALSE(f.woken());
    auto same = f.device.request_switch("gen", std::nullopt);
    CHECK_FALSE(same.error.has_value());
    CHECK_FALSE(same.switching);

    // Another scenario is a switch, too.
    auto other = f.device.request_switch("gen", std::string("other"));
    CHECK(other.switching);
    CHECK(f.woken());
    canlog::Status s;
    f.device.fill(s, true);
    CHECK(s.switching);
    f.ports.clear();
    f.device.step(1'000'000);
    CHECK_FALSE(f.woken());
    // Down in the order they came up, then up again.
    CHECK(f.ports.lines() == std::vector<std::string>{"p0 down", "p1 down", "p2 down",
                                                      "p0 up 250000 restart 100 txq 100",
                                                      "p1 up 250000 restart 100 txq 100",
                                                      "p2 up 250000 restart 100 txq 100"});
    canlog::Status after;
    f.device.fill(after, true);
    CHECK_FALSE(after.switching);
    CHECK(after.scenario == "other");

    f.ports.clear();
    CHECK(f.device.request_switch("ack", std::nullopt).switching);
    f.device.step(2'000'000);
    CHECK(f.ports.lines() == std::vector<std::string>{"p0 down", "p1 down", "p2 down",
                                                      "p3 up 500000 restart 100 txq 100"});
    canlog::Status ack;
    f.device.fill(ack, true);
    CHECK(ack.mode == "ack");
    CHECK(ack.generators.empty());
    CHECK_FALSE(ack.scenario.has_value());
    CHECK(has(f.markers(), "mode name=ack"));
}

TEST_CASE("a port that cannot come up does not stop the mode") {
    Fixture f;
    f.ports.fail("p2");
    f.device.start(0);
    canlog::Status s;
    f.device.fill(s, true);
    CHECK(s.generators.size() == 1);
    CHECK(has(f.markers(), "port_lost interface=p2 reason=start_failed"));
}

TEST_CASE("generator commands: the bus must run a generator; bad lines; a FIFO nobody reads") {
    using Outcome = LoggerView::CommandOutcome;
    Fixture f;
    f.device.start(0);
    CHECK(f.device.emulator_command(std::string("A"), canlog::Generators::Target::bus, "engine off")
              .outcome == Outcome::no_generator);
    CHECK(f.device.emulator_command(std::nullopt, canlog::Generators::Target::bus, "bad\tline")
              .outcome == Outcome::bad_command);
    CHECK(f.device
              .emulator_command(std::nullopt, canlog::Generators::Target::bus, std::string(65, 'x'))
              .outcome == Outcome::bad_command);
    // The fake programs make no FIFO.
    CHECK(f.device.emulator_command(std::string("B"), canlog::Generators::Target::ecu, "mute")
              .outcome == Outcome::not_running);
    REQUIRE(f.device.request_switch("ack", std::nullopt).switching);
    f.device.step(1'000'000);
    CHECK(f.device.emulator_command(std::nullopt, canlog::Generators::Target::bus, "engine off")
              .outcome == Outcome::no_generator);
}

TEST_CASE("replay and bitrates need the ports of the mode") {
    Fixture f;
    f.device.start(0);
    CHECK(f.device.start_replay({.file = "a.dump", .loop = false, .speed = 1, .map = {}}).outcome ==
          LoggerView::ReplayOutcome::no_replay_port);
    CHECK(f.device.set_bitrate("auto", std::string("p0")).has_value());
    CHECK(f.device.set_bitrate("123", std::nullopt).has_value());
    CHECK_FALSE(f.device.set_bitrate("auto", std::nullopt).has_value());  // no port: nothing to do
}
