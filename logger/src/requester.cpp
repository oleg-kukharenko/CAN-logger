#include "requester.hpp"

#include "clock.hpp"
#include "log.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <stdexcept>
#include <utility>
#include <vector>

namespace canlog {
namespace {

// "0x00".
std::string hex_byte(std::uint8_t value) {
    static constexpr std::string_view kDigits = "0123456789ABCDEF";
    return {'0', 'x', kDigits.at(value >> 4U), kDigits.at(value & 0x0FU)};
}

std::int64_t wall_ms() {
    return realtime_ns() / kNsPerMs;
}

// Takes the port down when the window ends, however it ends.
class PortDown {
public:
    explicit PortDown(CanLink& link) : link_(link) {}
    ~PortDown() {
        try {
            link_.stop();
        } catch (const std::exception& e) {
            log_line(e.what());
        }
    }
    PortDown(const PortDown&) = delete;
    PortDown& operator=(const PortDown&) = delete;
    PortDown(PortDown&&) = delete;
    PortDown& operator=(PortDown&&) = delete;

private:
    CanLink& link_;
};

// Outcomes after which the next PGN of the kind is not tried: the port is
// the problem, not the ECU.
bool is_final(RequestOutcome outcome) {
    return outcome == RequestOutcome::ok || outcome == RequestOutcome::bus_off ||
           outcome == RequestOutcome::port_error || outcome == RequestOutcome::cancelled;
}

std::string result_marker(const RequestResult& r) {
    std::string text =
        "request_result id=" + std::to_string(r.id) + " result=" + request_outcome_name(r.outcome) +
        " pgn=" + std::to_string(r.pgn) + " frames_sent=" + std::to_string(r.frames_sent) +
        " ms=" + std::to_string(r.duration_ms);
    if (r.outcome == RequestOutcome::ok && r.value.available) {
        if (!r.value.unit.empty()) {
            text += " unit=" + r.value.unit;
        }
        text += " value=" + r.value.text;
    }
    return text;
}

}  // namespace

Requester::Requester(Settings settings, CanLink& link, LogQueue& markers, Bitrate bitrate)
    : settings_(std::move(settings)), link_(link), markers_(markers), bitrate_(std::move(bitrate)) {
    link_.stop();
    thread_ = std::thread([this] { run(); });
}

Requester::~Requester() {
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_one();
    thread_.join();
}

const RequestKind* Requester::find(const std::string& kind) const {
    const auto& kinds = settings_.requests.kinds;
    const auto found = std::find_if(kinds.begin(), kinds.end(),
                                    [&kind](const RequestKind& k) { return k.name == kind; });
    return found == kinds.end() ? nullptr : &*found;
}

bool Requester::knows(const std::string& kind) const {
    return find(kind) != nullptr;
}

Requester::Ticket Requester::submit(const std::string& kind,
                                    std::optional<std::uint8_t> destination) {
    if (!knows(kind)) {
        throw std::invalid_argument("unknown request kind: " + kind);
    }
    const auto now = std::chrono::steady_clock::now();
    const std::chrono::milliseconds min_interval(settings_.requests.min_interval_ms);
    Ticket ticket;
    RequestResult request;
    {
        const std::lock_guard lock(mutex_);
        if (waiting_ || running_ || (last_start_ && now - *last_start_ < min_interval)) {
            ticket.refusal = RequestOutcome::busy;
        } else if (bitrate_() == 0) {
            ticket.refusal = RequestOutcome::no_bitrate;
        } else {
            request.id = ++last_id_;
            request.kind = kind;
            request.destination = destination.value_or(settings_.requests.default_destination);
            request.t_ms = wall_ms();
            history_.push_back(request);
            while (history_.size() > settings_.requests.history) {
                history_.pop_front();
            }
            waiting_ = true;
            last_start_ = now;
            ticket.accepted = true;
            ticket.id = request.id;
        }
    }
    if (ticket.accepted) {
        mark("request id=" + std::to_string(request.id) + " kind=" + kind +
             " dst=" + hex_byte(request.destination));
        wake_.notify_one();
    } else {
        mark("request_refused kind=" + kind + " reason=" + request_outcome_name(ticket.refusal));
    }
    return ticket;
}

std::optional<RequestResult> Requester::result(std::uint32_t id) const {
    const std::lock_guard lock(mutex_);
    const auto found = std::find_if(history_.begin(), history_.end(),
                                    [id](const RequestResult& r) { return r.id == id; });
    return found == history_.end() ? std::nullopt : std::optional(*found);
}

std::optional<RequestResult> Requester::last() const {
    const std::lock_guard lock(mutex_);
    return history_.empty() ? std::nullopt : std::optional(history_.back());
}

std::vector<RequestResult> Requester::last_of_each_kind() const {
    const std::lock_guard lock(mutex_);
    std::vector<RequestResult> result;
    for (const RequestKind& kind : settings_.requests.kinds) {
        const auto found =
            std::find_if(finished_.begin(), finished_.end(),
                         [&kind](const RequestResult& r) { return r.kind == kind.name; });
        if (found != finished_.end()) {
            result.push_back(*found);
        }
    }
    return result;
}

bool Requester::busy() const {
    const std::lock_guard lock(mutex_);
    return waiting_ || running_;
}

std::uint64_t Requester::frames_sent() const {
    const std::lock_guard lock(mutex_);
    return frames_sent_;
}

void Requester::store(const RequestResult& request) {
    const std::lock_guard lock(mutex_);
    frames_sent_ += request.frames_sent;
    const auto same_kind =
        std::find_if(finished_.begin(), finished_.end(),
                     [&request](const RequestResult& r) { return r.kind == request.kind; });
    if (same_kind != finished_.end()) {
        *same_kind = request;
    } else {
        finished_.push_back(request);
    }
    const auto found =
        std::find_if(history_.begin(), history_.end(),
                     [&request](const RequestResult& r) { return r.id == request.id; });
    if (found != history_.end()) {
        *found = request;
    }
}

void Requester::run() noexcept {
    std::unique_lock lock(mutex_);
    for (;;) {
        wake_.wait(lock, [this] { return stop_ || waiting_; });
        if (stop_) {
            return;
        }
        waiting_ = false;
        running_ = true;
        RequestResult request = history_.back();
        lock.unlock();

        const auto started = std::chrono::steady_clock::now();
        try {
            execute(request);
        } catch (const std::exception& e) {
            // The port did not start, or the socket failed.
            log_line(std::string("request: ") + e.what());
            request.outcome = RequestOutcome::port_error;
        }
        request.duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  std::chrono::steady_clock::now() - started)
                                  .count();
        request.t_ms = wall_ms();
        mark(result_marker(request));
        log_line("request " + request.kind + ": " + request_outcome_name(request.outcome));
        store(request);

        lock.lock();
        running_ = false;
    }
}

void Requester::execute(RequestResult& request) {
    const RequestKind* kind = find(request.kind);
    const std::uint32_t bitrate = bitrate_();
    if (kind == nullptr || bitrate == 0) {
        request.outcome = RequestOutcome::no_bitrate;
        return;
    }
    std::vector<std::uint32_t> pgns;
    pgns.reserve(kind->pgns.size());
    for (const RequestPgn& pgn : kind->pgns) {
        pgns.push_back(pgn.pgn);
    }

    const PortDown port_down(link_);
    link_.start(bitrate, CanMode::Normal);
    // After the port is up: see request_socket.hpp.
    RequestWindow window(
        {.interface = settings_.interface,
         .source_address = settings_.requests.source_address,
         .pgns = std::move(pgns),
         .send_timeout = std::chrono::milliseconds(settings_.requests.send_timeout_ms),
         .confirm_timeout = std::chrono::milliseconds(settings_.requests.confirm_timeout_ms),
         .tick = settings_.tick});
    for (const RequestPgn& pgn : kind->pgns) {
        request.pgn = pgn.pgn;
        const RequestWindow::Answer answer = window.request(pgn.pgn, request.destination, stop_);
        request.outcome = answer.outcome;
        if (answer.outcome == RequestOutcome::ok) {
            request.value = decode_request_value(pgn, answer.payload);
        }
        if (is_final(answer.outcome)) {
            break;
        }
    }
    window.drain();
    request.frames_sent = window.frames_sent();
    if (window.frames_unconfirmed() > 0) {
        log_line("request: frames not sent to the bus: " +
                 std::to_string(window.frames_unconfirmed()));
    }
    // No acknowledgement on the bus ends in bus-off, seen as a timeout.
    if (request.outcome != RequestOutcome::ok && link_.state() == CanState::bus_off) {
        request.outcome = RequestOutcome::bus_off;
    }
}

void Requester::mark(std::string text) {
    markers_.push(Marker{realtime_ns(), std::move(text)});
}

}  // namespace canlog
