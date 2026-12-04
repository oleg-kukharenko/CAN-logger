// One request window: the request port is up, able to transmit, and
// libj1939req (copied from an earlier project of the author) runs requests on it.
//
// What goes on the bus is limited twice. The library sends only a request
// of a whitelisted PGN and the transport answers it owes (CTS, end of
// message). The window checks every frame once more before the socket: only
// a request (PGN 59904) or a transport control frame (PGN 60416) from the
// logger's own address passes; anything else is refused and never sent.
#pragma once

#include "sys/request_socket.hpp"

#include <j1939req.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace canlog {

// The request outcomes, including port_error and cancelled.
enum class RequestOutcome : std::uint8_t {
    pending,     // still running
    ok,          // answered
    nack,        // the ECU refused
    timeout,     // no answer
    broken,      // a multi-frame answer stopped half-way
    busy,        // another request is running, or the previous one was too recent
    no_bitrate,  // the bitrate of the bus is not known yet
    bus_off,     // the controller of the request port went bus-off
    port_error,  // the request port did not start or did not take the frame
    cancelled,   // the logger is stopping
};

const char* request_outcome_name(RequestOutcome outcome);

class RequestWindow {
public:
    struct Settings {
        std::string interface;
        std::uint8_t source_address = 0;
        std::vector<std::uint32_t> pgns;  // that may be requested
        std::chrono::milliseconds send_timeout{};
        std::chrono::milliseconds confirm_timeout{};
        std::chrono::milliseconds tick{};
    };

    // The port must be up already. Throws std::system_error.
    explicit RequestWindow(const Settings& settings);

    struct Answer {
        RequestOutcome outcome = RequestOutcome::timeout;
        std::vector<std::uint8_t> payload;  // with ok
    };
    // Blocks until the request has an outcome (1.25 s without an answer).
    Answer request(std::uint32_t pgn, std::uint8_t destination, const std::atomic<bool>& cancel);

    // Waits until the frames handed to the controller are on the bus (or the
    // confirm timeout passes): call before the port goes down.
    void drain();

    // Frames of this window that reached the bus / were refused by the check.
    [[nodiscard]] unsigned frames_sent() const {
        return confirmed_;
    }
    [[nodiscard]] unsigned frames_unconfirmed() const {
        return written_ - confirmed_;
    }
    [[nodiscard]] unsigned frames_refused() const {
        return refused_;
    }

private:
    static int send_callback(void* self, std::uint32_t id, const std::uint8_t* data,
                             std::uint8_t length);
    int send(std::uint32_t id, const std::uint8_t* data, std::uint8_t length);
    // Reads the socket; false when the controller went bus-off.
    bool receive(std::uint64_t now_ns, bool feed);
    void wait(std::chrono::milliseconds time) const;

    Settings settings_;
    RequestSocket socket_;
    std::unique_ptr<req_ctx> request_;  // 2 KB, and the library keeps a pointer to it
    std::vector<RequestSocket::Frame> frames_;
    unsigned written_ = 0;
    unsigned confirmed_ = 0;
    unsigned refused_ = 0;
};

}  // namespace canlog
