#include "request_window.hpp"

#include "clock.hpp"
#include "log.hpp"

#include <linux/can.h>
#include <linux/can/error.h>
#include <poll.h>

#include <algorithm>
#include <cerrno>
#include <span>
#include <system_error>

namespace canlog {
namespace {

std::uint64_t now_ns() {
    return static_cast<std::uint64_t>(monotonic_ns());
}

RequestOutcome outcome_of(req_result result) {
    switch (result) {
        case REQ_OK:
            return RequestOutcome::ok;
        case REQ_NACK:
            return RequestOutcome::nack;
        case REQ_NO_RESPONSE:
            return RequestOutcome::timeout;
        case REQ_BROKEN:
        case REQ_ABORTED:
        case REQ_SEQUENCE_ERROR:
            return RequestOutcome::broken;
        case REQ_ERR_BUSY:
        case REQ_ERR_TOO_SOON:
            return RequestOutcome::busy;
        default:
            // Disabled transmission, a PGN off the whitelist, a frame the
            // socket did not take: nothing was sent.
            return RequestOutcome::port_error;
    }
}

}  // namespace

const char* request_outcome_name(RequestOutcome outcome) {
    switch (outcome) {
        case RequestOutcome::pending:
            return "pending";
        case RequestOutcome::ok:
            return "ok";
        case RequestOutcome::nack:
            return "nack";
        case RequestOutcome::timeout:
            return "timeout";
        case RequestOutcome::broken:
            return "broken";
        case RequestOutcome::busy:
            return "busy";
        case RequestOutcome::no_bitrate:
            return "no_bitrate";
        case RequestOutcome::bus_off:
            return "bus_off";
        case RequestOutcome::port_error:
            return "port_error";
        case RequestOutcome::cancelled:
            return "cancelled";
    }
    return "port_error";
}

RequestWindow::RequestWindow(const Settings& settings)
    : settings_(settings), socket_(settings.interface), request_(std::make_unique<req_ctx>()) {
    req_config config;
    req_config_default(&config);
    config.tx_enabled = true;
    config.sa = settings_.source_address;
    config.whitelist_len = static_cast<std::uint8_t>(
        std::min<std::size_t>(settings_.pgns.size(), std::size(config.whitelist)));
    std::copy_n(settings_.pgns.begin(), config.whitelist_len, std::begin(config.whitelist));
    // A window lives for one request; how often requests may come is the
    // business of the Requester.
    config.min_interval_ns = 0;
    req_init(request_.get(), &config, &RequestWindow::send_callback, this);
}

int RequestWindow::send_callback(void* self, std::uint32_t id, const std::uint8_t* data,
                                 std::uint8_t length) {
    return static_cast<RequestWindow*>(self)->send(id, data, length);
}

int RequestWindow::send(std::uint32_t id, const std::uint8_t* data, std::uint8_t length) {
    const std::uint32_t pgn = req_id_pgn(id);
    if ((pgn != REQ_PGN_REQUEST && pgn != REQ_PGN_TP_CM) ||
        req_id_sa(id) != settings_.source_address) {
        ++refused_;
        log_line("request: frame not in the allowed set, not sent");
        return -1;
    }
    try {
        if (!socket_.send(id | CAN_EFF_FLAG, std::span(data, length), settings_.send_timeout)) {
            log_line("request: the controller did not take the frame in time");
            return -1;
        }
    } catch (const std::system_error& e) {
        log_line(e.what());
        return -1;
    }
    ++written_;
    return 0;
}

void RequestWindow::wait(std::chrono::milliseconds time) const {
    pollfd wait{.fd = socket_.fd(), .events = POLLIN, .revents = 0};
    if (::poll(&wait, 1, static_cast<int>(time.count())) < 0 && errno != EINTR) {
        throw std::system_error(errno, std::generic_category(), "poll");
    }
}

bool RequestWindow::receive(std::uint64_t now, bool feed) {
    frames_.clear();
    socket_.read(frames_);
    bool bus_on = true;
    for (const RequestSocket::Frame& frame : frames_) {
        const CanRecord& record = frame.record;
        if ((record.id & CAN_ERR_FLAG) != 0) {
            // Whatever came before it is still counted; nothing comes after.
            bus_on = bus_on && (record.id & CAN_ERR_BUSOFF) == 0;
            continue;
        }
        if (frame.own) {
            ++confirmed_;
            continue;
        }
        // J1939 is 29-bit data frames only.
        if (feed && (record.id & CAN_EFF_FLAG) != 0 && (record.id & CAN_RTR_FLAG) == 0) {
            req_on_frame(request_.get(), record.id & CAN_EFF_MASK, record.data.data(), record.len,
                         now);
        }
    }
    return bus_on;
}

RequestWindow::Answer RequestWindow::request(std::uint32_t pgn, std::uint8_t destination,
                                             const std::atomic<bool>& cancel) {
    const int started = req_start(request_.get(), pgn, destination, now_ns());
    if (started != REQ_PENDING) {
        return {outcome_of(static_cast<req_result>(started)), {}};
    }
    for (;;) {
        wait(settings_.tick);
        if (cancel.load()) {
            return {RequestOutcome::cancelled, {}};
        }
        const std::uint64_t now = now_ns();
        if (!receive(now, true)) {
            return {RequestOutcome::bus_off, {}};
        }
        req_on_tick(request_.get(), now);
        const std::uint8_t* payload = nullptr;
        std::size_t length = 0;
        const req_result result = req_take_result(request_.get(), &payload, &length);
        if (result == REQ_PENDING) {
            continue;
        }
        Answer answer{outcome_of(result), {}};
        if (result == REQ_OK) {
            const std::span bytes(payload, length);
            answer.payload.assign(bytes.begin(), bytes.end());
        }
        return answer;
    }
}

void RequestWindow::drain() {
    const auto deadline = std::chrono::steady_clock::now() + settings_.confirm_timeout;
    while (confirmed_ < written_) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0 || !receive(now_ns(), false)) {
            return;
        }
        if (confirmed_ < written_) {
            wait(std::min(left, settings_.tick));
        }
    }
}

}  // namespace canlog
