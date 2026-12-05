// Control of a CAN port: bitrate, mode, up and down.
//
// A real controller is driven through netlink (libsocketcan) and needs
// CAP_NET_ADMIN. A virtual interface (vcan) has neither a bitrate nor a
// mode: it only has to be up. Which of the two an interface is, the kernel
// tells (make_can_link).
#pragma once

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>

namespace canlog {

class CanLinkError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

enum class CanMode : std::uint8_t {
    ListenOnly,  // no acknowledgement, no error frames, no transmission
    Normal,
};

// Error state of the controller (ISO 11898-1), as the driver reports it.
enum class CanState : std::uint8_t {
    error_active,
    error_warning,
    error_passive,
    bus_off,
    stopped,  // the port is down
};

const char* can_state_name(CanState state);

// What the port is right now, whoever set it: the logger, or someone else
// (a profile restart takes the ports down and may bring them up its own way).
struct PortSetting {
    bool up = false;
    CanMode mode = CanMode::Normal;  // meaningful when up
};

class CanLink {
public:
    CanLink() = default;
    virtual ~CanLink() = default;
    CanLink(const CanLink&) = delete;
    CanLink& operator=(const CanLink&) = delete;
    CanLink(CanLink&&) = delete;
    CanLink& operator=(CanLink&&) = delete;

    // Restarts the port with this bitrate and mode. The port goes up only
    // when the controller has confirmed the mode; after a CanLinkError it is
    // down.
    virtual void start(std::uint32_t bitrate, CanMode mode) = 0;
    // A port that transmits for a long time (generators, replay, ack):
    // normal mode, recovery from bus-off after `restart_ms` (0: never), a
    // transmit queue of `tx_queue_len` frames.
    virtual void start_transmitter(std::uint32_t bitrate, std::uint32_t restart_ms,
                                   std::uint32_t tx_queue_len) = 0;
    virtual void stop() = 0;
    // A virtual interface is always error-active.
    [[nodiscard]] virtual CanState state() const = 0;
    // A virtual interface is listen-only when up: it acknowledges nothing.
    // Throws CanLinkError when the interface cannot be read (it is gone).
    [[nodiscard]] virtual PortSetting setting() const = 0;
    // Frames the controller lost because its receive buffers were full, since
    // the interface was made (statistics/rx_over_errors); 0 when not counted.
    [[nodiscard]] virtual std::uint64_t rx_overruns() const = 0;
};

// Frames the controller lost because its receive buffers were full
// (statistics/rx_over_errors); 0 when the kernel does not count them.
std::uint64_t rx_overruns(const std::string& interface);

// Throws CanLinkError when the interface does not exist.
std::unique_ptr<CanLink> make_can_link(const std::string& interface);

}  // namespace canlog
