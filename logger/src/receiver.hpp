// The receiving side of one recording port: its socket, its own bitrate
// detection, silence of its bus, its statistics. Frames that pass go to a
// FrameMerger, which puts the frames of all ports in time order.
//
// Stopped from the phone, the port is still watched (bitrate, silence), but
// no frame is counted: the phone sees no data.
//
// Markers (each names its interface):
//   bitrate bps=BITRATE interface=can-a
//   bitrate_mode mode=auto interface=can-a
//   bus_silent interface=can-a / bus_active interface=can-a
//   port_lost interface=can-a reason=down / port_restored interface=can-a
//   lost frames=N where=socket interface=can-a
//   lost frames=N where=controller interface=can-a  (receive buffers of the
//     controller full; checked with the port, every can.port_check_ms)
#pragma once

#include "bitrate_detector.hpp"
#include "can_record.hpp"
#include "canlog/config.hpp"
#include "frame_merger.hpp"
#include "log_queue.hpp"
#include "overrun_watch.hpp"
#include "pgn_set.hpp"
#include "record_switch.hpp"
#include "sys/can_link.hpp"
#include "sys/can_socket.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace canlog {

class Receiver {
public:
    // `mode`: "auto" (the bitrates of the settings are tried) or one of them.
    // `port` numbers the frames (CanRecord::port). Starts the port.
    Receiver(const CanConfig& can, std::string interface, std::uint8_t port, LogQueue& queue,
             CanLink& link, const PgnSet& pgns, const RecordSwitch& record_switch,
             const std::string& mode);
    // Takes the port down.
    ~Receiver();
    Receiver(const Receiver&) = delete;
    Receiver& operator=(const Receiver&) = delete;
    Receiver(Receiver&&) = delete;
    Receiver& operator=(Receiver&&) = delete;

    static constexpr const char* kAuto = "auto";

    // The bitrates a mode may name: "auto" or one of the settings.
    [[nodiscard]] static bool valid_mode(const CanConfig& can, const std::string& mode);

    // From another thread (the HTTP API): the receiver takes it at its next turn.
    void request_mode(const std::string& mode);

    [[nodiscard]] int fd() const {
        return socket_.fd();
    }
    [[nodiscard]] const std::string& interface() const {
        return interface_;
    }
    // 0 until found; any thread.
    [[nodiscard]] std::uint32_t bitrate() const {
        return found_bitrate_.load();
    }
    [[nodiscard]] CanLink& link() {
        return *link_;
    }

    // One turn: the port, what the socket holds, the timeouts. The frames
    // that pass go to `merger`.
    void step(std::int64_t now_ns, FrameMerger& merger);

    struct Bus {
        std::string mode = kAuto;
        std::uint64_t received = 0;    // data frames since the receiver started
        std::uint64_t recognized = 0;  // of those, PGNs of the J1939 database
        std::uint32_t bitrate = 0;
        std::uint32_t frames_per_s = 0;  // data frames of the last whole second
        std::optional<std::int64_t> last_frame_mono_ns;
        bool silent = false;
        bool port_ok = true;  // up and listen-only, as the logger set it
    };
    [[nodiscard]] Bus bus() const;

private:
    void start_detector(const std::string& mode);
    void start_port(const std::string& mode);
    void lose_port(const std::string& reason);
    void check_port(std::int64_t now_ns);
    template <typename Work>
    void guarded(Work work);
    BitrateDetector& detector();
    void apply_pending_mode();
    void detect(std::int64_t now_ns);
    [[nodiscard]] bool plausible(const CanRecord& frame) const;
    void announce_bitrate(std::int64_t now_ns);
    void report_socket_loss();
    void report_controller_loss();
    void watch_bus(std::int64_t now_ns, bool traffic);
    void mark(const std::string& text);
    void count(std::int64_t now_ns, bool traffic);

    CanConfig can_;
    std::string interface_;
    std::uint8_t port_;
    const RecordSwitch* record_switch_;
    CanLink* link_;
    LogQueue* queue_;
    std::atomic<std::uint32_t> found_bitrate_{0};  // for the requester and the status
    const PgnSet* pgns_;
    CanSocket socket_;
    std::optional<BitrateDetector> detector_;
    std::int64_t silent_timeout_ns_;
    std::int64_t port_check_ns_;
    std::int64_t next_port_check_ns_ = 0;
    std::string mode_ = kAuto;         // the bitrate mode the port is (to be) started in
    bool port_ok_ = true;              // until a start or a check says otherwise
    bool previous_plausible_ = false;  // of the frames fed to the detector
    std::vector<CanRecord> frames_;
    std::uint32_t bitrate_ = 0;
    bool silent_ = false;
    std::int64_t last_frame_ns_ = 0;
    std::uint64_t reported_dropped_ = 0;
    OverrunWatch overruns_;
    std::uint32_t second_frames_ = 0;
    std::int64_t second_start_ns_ = 0;
    mutable std::mutex bus_mutex_;
    Bus bus_;                                  // guarded by bus_mutex_
    std::optional<std::string> pending_mode_;  // guarded by bus_mutex_
};

}  // namespace canlog
