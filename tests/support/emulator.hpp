// The bus emulator (bus-gen and ecu-sim of one bus of a scenario file) on the
// interface under test, with its control FIFOs in a temporary directory.
#pragma once

#include "support/process.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace support {

// The bus of the repository's scenario that the bench and the logger's tests use.
inline constexpr const char* kBenchBus = "B";

class Emulator {
public:
    // Bus B of the repository's scenario on CANLOG_TEST_CAN_IF.
    Emulator() : Emulator(kBenchBus, require_env("CANLOG_TEST_CAN_IF")) {}

    Emulator(std::string bus, std::string interface,
             const std::filesystem::path& config = EMU_DEFAULT_CONFIG)
        : bus_(std::move(bus)),
          interface_(std::move(interface)),
          dir_("canlog_emu_"),
          bus_gen_(EMU_BUS_GEN, arguments(config, bus_fifo()), dir_.path() / "bus-gen.log"),
          ecu_sim_(EMU_ECU_SIM, arguments(config, ecu_fifo()), dir_.path() / "ecu-sim.log") {
        for (const auto& fifo : {bus_fifo(), ecu_fifo()}) {
            if (!wait_until(std::chrono::seconds(5),
                            [&fifo] { return std::filesystem::is_fifo(fifo); })) {
                throw std::runtime_error(fifo.string() + " did not appear: the program failed");
            }
        }
    }

    [[nodiscard]] const std::string& bus() const {
        return bus_;
    }
    [[nodiscard]] const std::string& interface() const {
        return interface_;
    }
    void bus_command(const std::string& text) const {
        std::ofstream(bus_fifo()) << text << '\n';
    }
    void ecu_command(const std::string& text) const {
        std::ofstream(ecu_fifo()) << text << '\n';
    }

    [[nodiscard]] std::filesystem::path bus_fifo() const {
        return dir_.path() / "bus-gen.ctl";
    }
    [[nodiscard]] std::filesystem::path ecu_fifo() const {
        return dir_.path() / "ecu-sim.ctl";
    }

private:
    [[nodiscard]] std::vector<std::string> arguments(const std::filesystem::path& config,
                                                     const std::filesystem::path& fifo) const {
        return {"--config",    config.string(), "--bus",          bus_,
                "--interface", interface_,      "--control-fifo", fifo.string()};
    }

    std::string bus_;
    std::string interface_;
    TempDir dir_;
    Process bus_gen_;
    Process ecu_sim_;
};

}  // namespace support
