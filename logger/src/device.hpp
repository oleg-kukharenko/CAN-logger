// The device in its current mode (canlog.yaml, device.modes): the parts the
// mode needs, made when the mode starts and ended when it ends.
//
//   record      a Receiver per port (own bitrate detection); their frames
//               merged in time order into the log queue and the live stream
//   requests    the Requester on its port, on the bitrate of its record port
//   generators  bus-gen + ecu-sim per bus (Generators)
//   replay      the Replayer on its ports
//   ack         ports up in normal mode, nothing else
//
// The mode at start comes from the settings; switch requests (POST /mode)
// come from any thread and are carried out by the receiving thread at its
// next turn: the parts of the old mode end, the ports of the new one come
// up one after another. A recording session belongs to a mode: a switch
// ends it ("stop reason=mode") and the new mode, if it records, begins one.
//
// Markers:
//   mode name=logger-2 scenario=emulator
#pragma once

#include "canlog/config.hpp"
#include "frame_merger.hpp"
#include "frame_ring.hpp"
#include "generators.hpp"
#include "log_queue.hpp"
#include "logger_view.hpp"
#include "pgn_set.hpp"
#include "receiver.hpp"
#include "record_switch.hpp"
#include "replayer.hpp"
#include "requester.hpp"
#include "sys/can_link.hpp"
#include "sys/wake_fd.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <vector>

namespace canlog {

class Device {
public:
    struct Parts {
        const Config* config = nullptr;
        LogQueue* queue = nullptr;
        FrameRing* ring = nullptr;
        const PgnSet* pgns = nullptr;
        const RecordSwitch* record_switch = nullptr;
        std::string boot_id;
        LinkFactory make_link;
    };

    explicit Device(Parts parts);
    // Ends the mode: its session, programs and ports.
    ~Device();
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    Device(Device&&) = delete;
    Device& operator=(Device&&) = delete;

    // --- the receiving thread -------------------------------------------

    // The mode of the settings, with the replay at boot if it has one.
    void start(std::int64_t now_ns);
    // Raised by a switch request.
    [[nodiscard]] int wake_fd() const {
        return wake_.fd();
    }
    // The sockets of the recording ports, for poll().
    [[nodiscard]] std::vector<int> receive_fds() const;
    // One turn: the switch asked for, the receivers, the generators.
    void step(std::int64_t now_ns);

    // --- any thread -------------------------------------------------------

    [[nodiscard]] std::string port_name(std::uint8_t port) const;
    // Validated here; carried out by the receiving thread.
    LoggerView::ModeSwitch request_switch(const std::string& mode,
                                          const std::optional<std::string>& scenario);
    void fill(Status& status, bool recording) const;
    // From the phone (POST /record): pushes the command when the mode records.
    void recording_changed(bool recording);
    std::optional<std::string> set_bitrate(const std::string& mode,
                                           const std::optional<std::string>& interface);
    LoggerView::CommandResult emulator_command(const std::optional<std::string>& bus,
                                               Generators::Target target,
                                               const std::string& command);
    LoggerView::ReplayResult start_replay(const ReplayStart& replay);
    void stop_replay();

    // The requester of the mode (nothing in a mode without requests), under
    // the lock of the parts.
    template <typename Work>
    auto with_requester(Work work) const {
        const std::shared_lock lock(parts_mutex_);
        return work(static_cast<const Requester*>(requester_.get()));
    }
    template <typename Work>
    auto with_requester(Work work) {
        const std::shared_lock lock(parts_mutex_);
        return work(requester_.get());
    }
    [[nodiscard]] bool has_request_port() const;
    [[nodiscard]] std::optional<std::string> request_interface() const;

private:
    void begin(const ModeConfig& mode, const std::string& scenario, std::int64_t now_ns);
    // `closing`: the logger ends; the session is ended by the writer ("request").
    void end(bool closing);
    void push_merged(std::int64_t cutoff_ns);
    void begin_receiver(const std::string& port);
    void begin_requests(const RequestRole& role);
    bool begin_transmitter(const PortRole& role);
    [[nodiscard]] std::uint8_t port_number(const std::string& interface) const;
    [[nodiscard]] std::optional<std::string> check_replay(const ReplayStart& replay) const;
    void mark(const std::string& text) const;

    Parts parts_;
    const Config& config_;
    std::vector<std::string> ports_;  // all ports of all modes: CanRecord::port
    WakeFd wake_;

    mutable std::mutex pending_mutex_;
    struct Pending {
        std::string mode;
        std::string scenario;
    };
    std::optional<Pending> pending_;  // guarded by pending_mutex_

    // The parts of the mode: changed by the receiving thread under a unique
    // lock, read by the others under a shared one.
    mutable std::shared_mutex parts_mutex_;
    const ModeConfig* mode_ = nullptr;
    std::string scenario_;
    bool switching_ = false;  // guarded by pending_mutex_
    std::vector<std::unique_ptr<CanLink>> record_links_;
    std::vector<std::unique_ptr<Receiver>> receivers_;
    std::unique_ptr<CanLink> request_link_;
    std::unique_ptr<Requester> requester_;
    std::vector<std::unique_ptr<CanLink>> transmit_links_;  // replay and ack
    std::unique_ptr<Replayer> replayer_;
    std::mutex replay_mutex_;  // one start or stop at a time
    Generators generators_;
    std::atomic<bool> session_{false};  // a recording session of this mode is open

    FrameMerger merger_;
    std::vector<CanRecord> merged_;
    std::vector<CanRecord> data_;
};

}  // namespace canlog
