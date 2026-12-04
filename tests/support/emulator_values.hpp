// What the ECU of a bus answers, read from the emulator's own scenario
// (config/emulator.yaml; bus B unless another is named): tests compare with
// these, so the values live in one place. Link emu_config.
#pragma once

#include "emu_config.h"
#include "support/emulator.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace support {

struct EmulatorValues {
    std::string vin;  // as configured
    double engine_hours = 0;
    double odometer_km = 0;
    double distance_km = 0;

    // HOURS (65253), bytes 1-4: 0.05 h per bit, little-endian.
    [[nodiscard]] std::array<std::uint8_t, 4> hours_raw() const {
        const auto raw = static_cast<std::uint32_t>(std::llround(engine_hours / 0.05));
        return {static_cast<std::uint8_t>(raw), static_cast<std::uint8_t>(raw >> 8U),
                static_cast<std::uint8_t>(raw >> 16U), static_cast<std::uint8_t>(raw >> 24U)};
    }
    // As the logger shows it: two decimals.
    [[nodiscard]] std::string hours_text() const {
        std::array<char, 32> text{};
        const int length = std::snprintf(text.data(), text.size(), "%.2f", engine_hours);
        if (length <= 0 || static_cast<std::size_t>(length) >= text.size()) {
            throw std::runtime_error("engine hours do not print");
        }
        return text.data();
    }
    // On the bus a VIN ends with the J1939 delimiter.
    [[nodiscard]] std::string vin_on_bus() const {
        return vin + "*";
    }
};

inline EmulatorValues emulator_values(const std::string& bus_name = kBenchBus) {
    emu_config config{};
    std::array<char, 256> error{};
    if (emu_config_load(EMU_DEFAULT_CONFIG, &config, error.data(), error.size()) != 0) {
        throw std::runtime_error(std::string("emulator settings: ") + error.data());
    }
    const emu_bus_config* bus = emu_config_bus(&config, bus_name.c_str());
    if (bus == nullptr) {
        throw std::runtime_error("emulator settings: no bus " + bus_name);
    }
    return {bus->ecu_sim.vin, bus->ecu_sim.engine_hours, bus->bus_gen.odometer_km,
            bus->ecu_sim.distance_km};
}

}  // namespace support
