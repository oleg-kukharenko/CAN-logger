// The socket of one request window on the request port: sends the frames of
// the request and receives everything on the bus, its own frames included.
//
// Its own frames come back (CAN_RAW_RECV_OWN_MSGS) once the controller has
// put them on the bus: that is how the window knows that the last frame has
// left before the port goes down, and how many frames were really sent.
//
// Open it after the port is up: a socket that saw the port restart reports
// ENETDOWN once (a frame sent right after a restart of the port would be lost).
#pragma once

#include "can_record.hpp"
#include "sys/unique_fd.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace canlog {

class RequestSocket {
public:
    // Throws std::system_error.
    explicit RequestSocket(const std::string& interface);

    [[nodiscard]] int fd() const {
        return fd_.get();
    }

    // `id` with the SocketCAN flags (CAN_EFF_FLAG). Waits up to `timeout` for
    // room in the controller's queue; false when there was none. Throws
    // std::system_error for anything else.
    bool send(std::uint32_t id, std::span<const std::uint8_t> data,
              std::chrono::milliseconds timeout);

    struct Frame {
        CanRecord record;
        bool own = false;  // sent through this socket and now on the bus
    };
    // Appends what is waiting; never blocks.
    void read(std::vector<Frame>& out);

private:
    UniqueFd fd_;
    std::string interface_;
};

}  // namespace canlog
