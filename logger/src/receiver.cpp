#include "receiver.hpp"

#include "clock.hpp"
#include "log.hpp"

#include <linux/can.h>
#include <linux/can/error.h>

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <utility>

namespace canlog {
namespace {

constexpr std::uint32_t kBytesPerKb = 1024;

bool is_error_frame(const CanRecord& record) {
    return (record.id & CAN_ERR_FLAG) != 0;
}

// What a controller reports on the wrong bitrate.
bool is_bus_error(const CanRecord& record) {
    return (record.id & (CAN_ERR_PROT | CAN_ERR_BUSERROR)) != 0;
}

}  // namespace

Receiver::Receiver(const CanConfig& can, std::string interface, std::uint8_t port, LogQueue& queue,
                   CanLink& link, const PgnSet& pgns, const RecordSwitch& record_switch,
                   const std::string& mode)
    : can_(can),
      interface_(std::move(interface)),
      port_(port),
      record_switch_(&record_switch),
      link_(&link),
      queue_(&queue),
      pgns_(&pgns),
      socket_(interface_, can.receive_buffer_kb * kBytesPerKb),
      silent_timeout_ns_(std::int64_t{can.silent_timeout_ms} * kNsPerMs),
      port_check_ns_(std::int64_t{can.port_check_ms} * kNsPerMs) {
    log_line("port " + interface_ + ": receive buffer " +
             std::to_string(socket_.receive_buffer() / kBytesPerKb) + " KB");
    start_port(mode);
}

Receiver::~Receiver() {
    try {
        link_->stop();
    } catch (const std::exception& e) {
        log_line(e.what());
    }
}

bool Receiver::valid_mode(const CanConfig& can, const std::string& mode) {
    return mode == kAuto ||
           std::any_of(can.bitrates.begin(), can.bitrates.end(),
                       [&mode](std::uint32_t b) { return std::to_string(b) == mode; });
}

void Receiver::request_mode(const std::string& mode) {
    const std::lock_guard lock(bus_mutex_);
    pending_mode_ = mode;
}

Receiver::Bus Receiver::bus() const {
    const std::lock_guard lock(bus_mutex_);
    return bus_;
}

void Receiver::step(std::int64_t now_ns, FrameMerger& merger) {
    apply_pending_mode();
    check_port(now_ns);
    frames_.clear();
    const bool complete = socket_.read(frames_) < CanSocket::kBatch;
    for (CanRecord& frame : frames_) {
        frame.port = port_;
    }
    guarded([this, now_ns] { detect(now_ns); });
    if (!port_ok_) {
        frames_.clear();  // of a port that is not as the logger set it
    }
    const bool traffic = std::any_of(frames_.begin(), frames_.end(),
                                     [](const CanRecord& f) { return !is_error_frame(f); });
    merger.add(frames_, complete);
    report_socket_loss();
    guarded([this, now_ns, traffic] { watch_bus(now_ns, traffic); });
    count(now_ns, traffic);
}

// The port, listen-only, on the bitrate(s) of the mode: the detector starts
// it. Throws CanLinkError, the detector is then gone.
void Receiver::start_detector(const std::string& mode) {
    mode_ = mode;
    bitrate_ = 0;
    previous_plausible_ = false;
    found_bitrate_.store(0);
    {
        const std::lock_guard lock(bus_mutex_);
        bus_.mode = mode;
        bus_.bitrate = 0;
    }
    detector_.reset();
    std::vector<std::uint32_t> bitrates = can_.bitrates;
    if (mode != kAuto) {
        bitrates = {static_cast<std::uint32_t>(std::stoul(mode))};
    }
    detector_.emplace(
        BitrateDetector::Settings{
            .bitrates = bitrates, .window_ms = can_.detect_window_ms, .frames = can_.detect_frames},
        *link_);
}

// Starts the port; when it fails the port counts as lost and is tried again
// at every check.
void Receiver::start_port(const std::string& mode) {
    try {
        start_detector(mode);
    } catch (const CanLinkError& e) {
        detector_.reset();
        if (port_ok_) {
            log_line(e.what());
        }
        lose_port("start_failed");
        return;
    }
    overruns_.reset(link_->rx_overruns());
    if (!std::exchange(port_ok_, true)) {
        mark("port_restored interface=" + interface_);
        log_line("port " + interface_ + " up again, listen-only");
    }
}

// Recorded once per loss; the frames that pass meanwhile are not seen.
void Receiver::lose_port(const std::string& reason) {
    detector_.reset();
    if (std::exchange(port_ok_, false)) {
        mark("port_lost interface=" + interface_ + " reason=" + reason);
        log_line("port " + interface_ + " lost (" + reason + "), bringing it up every " +
                 std::to_string(can_.port_check_ms) + " ms");
    }
}

// Someone else may take the port down or bring it up able to transmit: the
// logger puts it back as it was.
void Receiver::check_port(std::int64_t now_ns) {
    if (now_ns < next_port_check_ns_) {
        return;
    }
    next_port_check_ns_ = now_ns + port_check_ns_;
    if (!port_ok_) {
        start_port(mode_);
        return;
    }
    std::string reason;
    try {
        const PortSetting setting = link_->setting();
        if (!setting.up) {
            reason = "down";
        } else if (setting.mode != CanMode::ListenOnly) {
            reason = "not_listen_only";
        }
    } catch (const CanLinkError&) {
        reason = "gone";
    }
    if (!reason.empty()) {
        lose_port(reason);
        start_port(mode_);
        return;
    }
    report_controller_loss();
}

// The controller's own losses: the kernel counts them, no frame tells.
void Receiver::report_controller_loss() {
    const std::uint64_t lost = overruns_.grew(link_->rx_overruns());
    if (lost != 0) {
        mark("lost frames=" + std::to_string(lost) + " where=controller interface=" + interface_);
    }
}

// The detector restarts the port as it goes; a restart that fails is a lost
// port, not the end of the recording.
template <typename Work>
void Receiver::guarded(Work work) {
    if (!port_ok_) {
        return;
    }
    try {
        work();
    } catch (const CanLinkError& e) {
        log_line(e.what());
        lose_port("restart_failed");
    }
}

// Made in the constructor and replaced, never left empty while the port is ok.
BitrateDetector& Receiver::detector() {
    if (!detector_) {
        throw std::logic_error("Receiver: no bitrate detector");
    }
    return *detector_;
}

void Receiver::apply_pending_mode() {
    std::optional<std::string> mode;
    {
        const std::lock_guard lock(bus_mutex_);
        mode = std::exchange(pending_mode_, std::nullopt);
    }
    if (mode) {
        mark("bitrate_mode mode=" + *mode + " interface=" + interface_);
        log_line("port " + interface_ + " bitrate: " + *mode);
        start_port(*mode);
    }
}

// Until the bitrate is found, frames only feed the detector: nothing
// received on a wrong bitrate gets into the log, the live stream or the
// counters (bench test I2: "no frame before detection"). The frames after
// the one that settled the bitrate are kept.
void Receiver::detect(std::int64_t now_ns) {
    if (bitrate_ != 0) {
        return;
    }
    std::size_t first_kept = frames_.size();
    for (std::size_t i = 0; i < frames_.size() && first_kept == frames_.size(); ++i) {
        const CanRecord& frame = frames_[i];
        if (is_error_frame(frame)) {
            if (is_bus_error(frame)) {
                detector().on_bus_error();
            }
        } else if (!plausible(frame)) {
            // A frame J1939 does not send: a sign of a wrong bitrate.
            detector().on_bus_error();
            previous_plausible_ = false;
        } else if (std::exchange(previous_plausible_, true)) {
            // Only after another plausible frame: a lone one among the
            // garbage of a wrong bitrate must not keep the detector on it.
            detector().on_frame(frame, now_ns);
        }
        if (detector().bitrate() != 0) {
            first_kept = i + 1;
        }
    }
    frames_.erase(frames_.begin(), frames_.begin() + static_cast<std::ptrdiff_t>(first_kept));
    announce_bitrate(now_ns);
}

// On a wrong bitrate the MCP2515 driver in listen-only passes on damaged
// frames, without error frames (bench, 01.12). A J1939 frame: 29-bit data,
// EDP 0, 8 bytes (a request, PGN 59904, has 3).
bool Receiver::plausible(const CanRecord& frame) const {
    if (!can_.detect_j1939_only) {
        return true;
    }
    constexpr std::uint32_t kEdp = 1U << 25U;
    constexpr std::uint32_t kPfShift = 16;
    constexpr std::uint32_t kPfRequest = 0xEA;
    constexpr std::uint8_t kRequestLength = 3;
    const bool extended_data = (frame.id & CAN_EFF_FLAG) != 0 && (frame.id & CAN_RTR_FLAG) == 0;
    const bool request = ((frame.id >> kPfShift) & 0xFFU) == kPfRequest;
    return extended_data && (frame.id & kEdp) == 0 &&
           (frame.len == CAN_MAX_DLEN || (request && frame.len == kRequestLength));
}

// Once: the marker goes before the first frame kept.
void Receiver::announce_bitrate(std::int64_t now_ns) {
    if (bitrate_ != 0) {
        return;
    }
    bitrate_ = detector().bitrate();
    if (bitrate_ != 0) {
        found_bitrate_.store(bitrate_);
        mark("bitrate bps=" + std::to_string(bitrate_) + " interface=" + interface_);
        log_line("port " + interface_ + ": bus bitrate " + std::to_string(bitrate_) + " bit/s");
        last_frame_ns_ = now_ns;
    }
}

void Receiver::report_socket_loss() {
    if (socket_.dropped() == reported_dropped_) {
        return;
    }
    const std::uint64_t lost =
        socket_.dropped() - std::exchange(reported_dropped_, socket_.dropped());
    mark("lost frames=" + std::to_string(lost) + " where=socket interface=" + interface_);
    log_line("port " + interface_ + ": receive overrun, frames lost " + std::to_string(lost));
}

void Receiver::watch_bus(std::int64_t now_ns, bool traffic) {
    if (bitrate_ == 0) {
        detector().on_tick(now_ns);
        announce_bitrate(now_ns);
    } else if (traffic) {
        last_frame_ns_ = now_ns;
        if (std::exchange(silent_, false)) {
            mark("bus_active interface=" + interface_);
            log_line("port " + interface_ + ": bus active");
        }
    } else if (!silent_ && now_ns - last_frame_ns_ >= silent_timeout_ns_) {
        silent_ = true;
        mark("bus_silent interface=" + interface_);
        log_line("port " + interface_ + ": bus silent");
    }
}

void Receiver::mark(const std::string& text) {
    queue_->push(Marker{realtime_ns(), text});
}

// For the status: frames per second over whole seconds; nothing while
// recording is stopped.
void Receiver::count(std::int64_t now_ns, bool traffic) {
    std::uint64_t data = 0;
    std::uint64_t recognized = 0;
    if (record_switch_->recording()) {
        for (const CanRecord& frame : frames_) {
            if (!is_error_frame(frame)) {
                ++data;
                recognized += pgns_->recognizes(frame.id) ? 1U : 0U;
            }
        }
    }
    second_frames_ += static_cast<std::uint32_t>(data);
    const std::lock_guard lock(bus_mutex_);
    bus_.received += data;
    bus_.recognized += recognized;
    if (now_ns - second_start_ns_ >= kNsPerSecond) {
        bus_.frames_per_s = second_frames_;
        second_frames_ = 0;
        second_start_ns_ = now_ns;
    }
    if (traffic) {
        bus_.last_frame_mono_ns = now_ns;
    }
    bus_.bitrate = bitrate_;
    bus_.silent = silent_;
    bus_.port_ok = port_ok_;
}

}  // namespace canlog
