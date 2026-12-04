// A socket that only sends on a CAN port (replay): it receives nothing, so
// that nothing piles up in it.
//
// Open it after the port is up: a socket that saw the port restart reports
// ENETDOWN once.
#pragma once

#include "sys/unique_fd.hpp"

#include <chrono>
#include <cstdint>
#include <span>
#include <string>

namespace canlog {

class CanWriter {
public:
    // Throws std::system_error.
    explicit CanWriter(const std::string& interface);

    // `id` with the SocketCAN flags. Waits up to `timeout` for room in the
    // transmit queue. False when the frame was not taken (no room, the port
    // down, bus-off): the caller counts it.
    bool send(std::uint32_t id, std::span<const std::uint8_t> data,
              std::chrono::milliseconds timeout);

private:
    UniqueFd fd_;
};

}  // namespace canlog
