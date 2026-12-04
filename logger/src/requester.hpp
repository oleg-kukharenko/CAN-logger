// Requests to the vehicle: engine hours, VIN, distance. Only on
// demand, one at a time, not more often than the settings allow.
//
// The request port is down except for the window of a request: it comes up
// able to transmit, on the bitrate the recording port has found, the request
// runs, the last frame leaves the controller, and the port goes down again.
// The recording port never transmits and is not involved.
//
// Every request leaves markers in the log:
//   request id=N kind=hours dst=0x00
//   request_result id=N result=ok pgn=65253 frames_sent=1 ms=3 unit=h value=12345.65
//   request_refused kind=hours reason=busy
// (value is the last key: a text value may hold spaces; without a value the
// ECU answered "not available").
#pragma once

#include "canlog/config.hpp"
#include "log_queue.hpp"
#include "request_value.hpp"
#include "request_window.hpp"
#include "sys/can_link.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace canlog {

struct RequestResult {
    std::uint32_t id = 0;
    std::string kind;
    std::uint8_t destination = 0;
    RequestOutcome outcome = RequestOutcome::pending;
    std::uint32_t pgn = 0;         // answered, or the last one tried
    RequestValue value;            // with ok
    unsigned frames_sent = 0;      // by the logger, confirmed on the bus
    std::int64_t t_ms = 0;         // wall clock: of the submission, then of the outcome
    std::int64_t duration_ms = 0;  // port up to outcome
};

class Requester {
public:
    struct Settings {
        RequestsConfig requests;
        std::string interface;
        std::chrono::milliseconds tick{};
    };
    // The bitrate of the bus, 0 while it is not known.
    using Bitrate = std::function<std::uint32_t()>;

    // Takes the request port down: it must not stay up from an earlier run.
    // Throws CanLinkError.
    Requester(Settings settings, CanLink& link, LogQueue& markers, Bitrate bitrate);
    // A request under way is cancelled; the port goes down.
    ~Requester();
    Requester(const Requester&) = delete;
    Requester& operator=(const Requester&) = delete;
    Requester(Requester&&) = delete;
    Requester& operator=(Requester&&) = delete;

    [[nodiscard]] bool knows(const std::string& kind) const;

    struct Ticket {
        bool accepted = false;
        std::uint32_t id = 0;                           // accepted
        RequestOutcome refusal = RequestOutcome::busy;  // not accepted: busy or no_bitrate
    };
    // Returns at once; the outcome comes through result(). `destination`
    // empty: the default of the settings. `kind` must be known.
    Ticket submit(const std::string& kind, std::optional<std::uint8_t> destination);

    // Of a request still in the history; outcome `pending` while it runs.
    [[nodiscard]] std::optional<RequestResult> result(std::uint32_t id) const;
    // The most recent request, if any.
    [[nodiscard]] std::optional<RequestResult> last() const;
    // The last finished request of each kind that has had one, in the order
    // of the settings.
    [[nodiscard]] std::vector<RequestResult> last_of_each_kind() const;
    // A request is waiting or running.
    [[nodiscard]] bool busy() const;
    // Frames the logger put on the bus since it started.
    [[nodiscard]] std::uint64_t frames_sent() const;

private:
    void run() noexcept;
    void execute(RequestResult& request);
    void store(const RequestResult& request);
    void mark(std::string text);
    [[nodiscard]] const RequestKind* find(const std::string& kind) const;

    Settings settings_;
    CanLink& link_;
    LogQueue& markers_;
    Bitrate bitrate_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<RequestResult> history_;    // guarded by mutex_; the newest last
    std::vector<RequestResult> finished_;  // guarded by mutex_; the last of each kind
    std::uint64_t frames_sent_ = 0;        // guarded by mutex_
    bool waiting_ = false;                 // the newest is not taken by the thread yet
    bool running_ = false;
    std::uint32_t last_id_ = 0;
    std::optional<std::chrono::steady_clock::time_point> last_start_;
    std::atomic<bool> stop_{false};
    std::thread thread_;  // the last member: starts when the rest is ready
};

}  // namespace canlog
