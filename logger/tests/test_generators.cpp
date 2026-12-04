// The generators of a mode: ports up one after another, programs started
// with their bus, port and FIFO, started again when they end, stopped with
// the ports.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "generators.hpp"
#include "log_queue.hpp"
#include "support/fake_link.hpp"
#include "support/process.hpp"

#include <sys/stat.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using canlog::GeneratorRole;
using canlog::Generators;
using std::chrono::milliseconds;

constexpr std::int64_t kMs = 1'000'000;

// A program that writes its arguments and then runs until stopped, or ends
// at once when its argument list names the bus "Q".
std::filesystem::path fake_program(const std::filesystem::path& dir, const std::string& name) {
    const auto path = dir / name;
    std::ofstream(path) << "#!/bin/sh\n"
                           "echo \"$0 $*\"\n"
                           "case \"$*\" in *\"--bus Q \"*) exit 3 ;; esac\n"
                           "exec sleep 60\n";
    std::filesystem::permissions(path, std::filesystem::perms::owner_all);
    return path;
}

struct Fixture {
    support::TempDir dir{"canlog_gen_"};
    support::PortLog ports;
    canlog::LogQueue queue{100};
    canlog::GeneratorsConfig settings{.bus_gen = fake_program(dir.path(), "bus-gen"),
                                      .ecu_sim = fake_program(dir.path(), "ecu-sim"),
                                      .scenario_dir = dir.path() / "scenarios",
                                      .scenario = "emulator",
                                      .run_dir = dir.path() / "run",
                                      .restart_delay_ms = 100,
                                      .stop_timeout_ms = 1000,
                                      .max_command_bytes = 64};
    canlog::DeviceConfig device{.mode = {}, .modes = {}, .restart_ms = 100, .tx_queue_len = 50};
    Generators generators{settings, device, queue, support::fake_links(ports)};

    [[nodiscard]] std::string output(const std::string& base) const {
        return support::read_file(settings.run_dir / (base + ".log"));
    }
};

const std::vector<GeneratorRole> kTwoBuses{
    {.bus = "A", .bus_gen = "p0", .ecu_sim = "p1", .bitrate = 250000},
    {.bus = "B", .bus_gen = "p2", .ecu_sim = "p3", .bitrate = 500000}};

}  // namespace

TEST_CASE("ports up one after another, programs with their bus, port and FIFO") {
    Fixture f;
    f.generators.start(kTwoBuses, "emulator", 0);
    CHECK(f.ports.lines() == std::vector<std::string>{"p0 up 250000 restart 100 txq 50",
                                                      "p1 up 250000 restart 100 txq 50",
                                                      "p2 up 500000 restart 100 txq 50",
                                                      "p3 up 500000 restart 100 txq 50"});
    REQUIRE(support::wait_until(milliseconds(3000), [&f] {
        return f.output("B-ecu-sim").find("--bus") != std::string::npos;
    }));
    const auto run = f.settings.run_dir.string();
    CHECK(f.output("A-bus-gen")
              .find("--config " + (f.settings.scenario_dir / "emulator.yaml").string() +
                    " --bus A --interface p0 --control-fifo " + run + "/A-bus-gen.ctl") !=
          std::string::npos);
    CHECK(f.output("B-ecu-sim")
              .find("--bus B --interface p3 --control-fifo " + run + "/B-ecu-sim.ctl") !=
          std::string::npos);
    const auto status = f.generators.status();
    REQUIRE(status.size() == 2);
    CHECK(status[1].bus == "B");
    CHECK(status[1].bitrate == 500000);
    CHECK(status[1].programs.at(0).program == "bus-gen");
    CHECK(status[1].programs.at(0).interface == "p2");
    CHECK(status[1].programs.at(0).running);
    CHECK(f.generators.scenario() == "emulator");
    CHECK(f.generators.buses() == std::vector<std::string>{"A", "B"});
    CHECK(f.generators.fifo("B", Generators::Target::ecu) == f.settings.run_dir / "B-ecu-sim.ctl");
    CHECK_FALSE(f.generators.fifo("C", Generators::Target::bus).has_value());

    f.ports.clear();
    f.generators.stop();
    CHECK(f.ports.lines() == std::vector<std::string>{"p0 down", "p1 down", "p2 down", "p3 down"});
    CHECK(f.generators.status().empty());
    CHECK_FALSE(f.generators.scenario().has_value());
}

TEST_CASE("a program that ends is started again after the delay, and counted") {
    Fixture f;
    f.generators.start({{.bus = "Q", .bus_gen = "p0", .ecu_sim = "p1", .bitrate = 250000}},
                       "emulator", 0);
    std::int64_t now = 0;
    REQUIRE(support::wait_until(milliseconds(3000), [&] {
        f.generators.poll(now += 10 * kMs);
        return f.generators.status().at(0).programs.at(0).restarts >= 2;
    }));
    CHECK_FALSE(f.generators.status().at(0).programs.at(0).running);
    // The port is not brought up again for each start.
    const auto lines = f.ports.lines();
    CHECK(std::count(lines.begin(), lines.end(), "p0 up 250000 restart 100 txq 50") == 1);
}

TEST_CASE("a port that fails: its program waits, the port is tried again") {
    Fixture f;
    f.ports.fail("p1");
    f.generators.start({{.bus = "A", .bus_gen = "p0", .ecu_sim = "p1", .bitrate = 250000}},
                       "emulator", 0);
    auto status = f.generators.status().at(0);
    CHECK(status.programs.at(0).running);
    CHECK_FALSE(status.programs.at(1).running);
    f.ports.heal();
    f.generators.poll(50 * kMs);  // before the delay
    CHECK_FALSE(f.generators.status().at(0).programs.at(1).running);
    f.generators.poll(200 * kMs);
    CHECK(f.generators.status().at(0).programs.at(1).running);
}

TEST_CASE("scenarios are the YAML files of the directory") {
    const Fixture f;
    std::filesystem::create_directories(f.settings.scenario_dir);
    std::ofstream(f.settings.scenario_dir / "b.yaml") << "";
    std::ofstream(f.settings.scenario_dir / "a.yaml") << "";
    std::ofstream(f.settings.scenario_dir / "notes.txt") << "";
    CHECK(f.generators.scenarios() == std::vector<std::string>{"a", "b"});
    CHECK(f.generators.scenario_file("a") == f.settings.scenario_dir / "a.yaml");
}
