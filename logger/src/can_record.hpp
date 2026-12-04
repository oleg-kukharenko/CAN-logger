// One frame as the kernel delivered it.
#pragma once

#include <array>
#include <cstdint>

namespace canlog {

struct CanRecord {
    std::int64_t t_ns = 0;  // receive time of the kernel, CLOCK_REALTIME
    std::uint32_t id = 0;   // SocketCAN identifier with the EFF, RTR and ERR flags
    std::uint8_t len = 0;   // 0..8
    std::array<std::uint8_t, 8> data{};
    std::uint8_t port = 0;  // which port received it: index into DeviceConfig::all_ports()
};

}  // namespace canlog
