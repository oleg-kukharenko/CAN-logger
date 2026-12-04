// The bench generators of a mode: for each bus, bus-gen (the vehicle
// traffic) and ecu-sim (the ECU that answers and acknowledges) on their
// ports. The logger brings the ports up (it has CAP_NET_ADMIN, the programs
// do not), one after another, starts the programs and starts them again
// when they end. Bench only: never on a vehicle bus.
//
// Markers:
//   generator_start bus=B program=bus-gen interface=can-b scenario=emulator
//   generator_end bus=B program=bus-gen how=exit status 1
//   generator_port_failed bus=B interface=can-b
#pragma once

#include "canlog/config.hpp"
#include "log_queue.hpp"
#include "sys/can_link.hpp"
#include "sys/child_process.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace canlog {

using LinkFactory = std::function<std::unique_ptr<CanLink>(const std::string& interface)>;

class Generators {
public:
    enum class Target : std::uint8_t { bus, ecu };  // bus-gen, ecu-sim

    struct ProgramStatus {
        std::string program;  // bus-gen, ecu-sim
        std::string interface;
        bool running = false;
        std::uint32_t restarts = 0;
    };
    struct BusStatus {
        std::string bus;
        std::uint32_t bitrate = 0;
        std::vector<ProgramStatus> programs;
    };

    Generators(GeneratorsConfig settings, const DeviceConfig& device, LogQueue& markers,
               LinkFactory make_link);
    ~Generators();
    Generators(const Generators&) = delete;
    Generators& operator=(const Generators&) = delete;
    Generators(Generators&&) = delete;
    Generators& operator=(Generators&&) = delete;

    // The scenario file of a name (scenario_dir/NAME.yaml).
    [[nodiscard]] std::filesystem::path scenario_file(const std::string& scenario) const;
    // The names of the scenario files there.
    [[nodiscard]] std::vector<std::string> scenarios() const;

    // Ends what runs, then brings the ports of `roles` up one after another
    // and starts the programs. A port that fails is tried again by poll().
    void start(const std::vector<GeneratorRole>& roles, const std::string& scenario,
               std::int64_t now_ns);
    // The programs end (SIGTERM, then SIGKILL), the ports go down.
    void stop();
    // Programs that ended are started again after restart_delay_ms.
    void poll(std::int64_t now_ns);

    [[nodiscard]] std::vector<BusStatus> status() const;
    // The scenario of the generators running; nothing when none run.
    [[nodiscard]] std::optional<std::string> scenario() const;
    // The control FIFO of a program; nothing when no generator plays `bus`.
    [[nodiscard]] std::optional<std::filesystem::path> fifo(const std::string& bus,
                                                            Target target) const;
    [[nodiscard]] std::vector<std::string> buses() const;

private:
    struct Program {
        std::string bus;
        std::string name;  // bus-gen, ecu-sim
        std::filesystem::path path;
        std::string interface;
        std::uint32_t bitrate = 0;
        std::filesystem::path fifo;
        std::filesystem::path output;
        std::unique_ptr<CanLink> link;
        bool port_up = false;
        std::unique_ptr<ChildProcess> process;
        std::int64_t start_at_ns = 0;  // when not running: start then
        std::uint32_t restarts = 0;
    };

    void run(Program& p, std::int64_t now_ns);
    void mark(const std::string& text);

    GeneratorsConfig settings_;
    std::uint32_t restart_ms_;
    std::uint32_t tx_queue_len_;
    LogQueue* markers_;
    LinkFactory make_link_;
    mutable std::mutex mutex_;
    std::vector<Program> programs_;        // guarded by mutex_
    std::optional<std::string> scenario_;  // guarded by mutex_
};

}  // namespace canlog
