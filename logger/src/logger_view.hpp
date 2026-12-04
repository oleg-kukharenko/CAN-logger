// What the logger shows and does for the phone: the HTTP API
// talks to this, never to the parts of the logger themselves, so that it can
// be tested without a CAN bus.
//
// Every method may be called from any thread.
#pragma once

#include "archive.hpp"
#include "event_feed.hpp"
#include "frame_ring.hpp"
#include "generators.hpp"
#include "replayer.hpp"
#include "requester.hpp"
#include "sys/can_link.hpp"
#include "time_keeper.hpp"
#include "zstd_file.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace canlog {

// The states the logger knows so far.
enum class LoggerState : std::uint8_t {
    detecting,      // the bitrate is being found
    stopped,        // the recording was stopped from the phone
    recording,      // all is well
    bus_silent,     // no frames for longer than silent_timeout_ms
    bus_off,        // of the recording port's controller
    error_passive,  // of the recording port's controller
    disk_low,       // free space below the limit even after removals
    port_down,      // the record port is down or not listen-only, and not yet restored
    off,            // the mode records nothing (generators, replay)
};

const char* logger_state_name(LoggerState state);

// One recording port.
struct BusStatus {
    std::string interface;
    LoggerState state = LoggerState::detecting;  // of this port alone
    std::string bitrate_mode = "auto";           // or the fixed bitrate
    std::vector<std::uint32_t> bitrates;         // that may be fixed (POST /bitrate)
    std::uint64_t frames_received = 0;           // data frames since the logger started
    std::uint64_t frames_recognized = 0;         // of those, PGNs of the J1939 database
    std::uint32_t bitrate = 0;                   // 0: not known yet
    std::uint32_t frames_per_s = 0;
    std::optional<std::int64_t> last_frame_age_ms;  // nothing before the first frame
    CanState controller = CanState::stopped;
    std::uint64_t rx_overruns = 0;  // frames the controller lost (rx_over_errors)
};

struct RequestPortStatus {
    std::string interface;
    std::uint64_t logger_tx = 0;  // frames the logger sent through it
};

// A mode as the app shows it.
struct ModeInfo {
    std::string name;
    std::vector<std::string> record;
    std::optional<std::string> request;
    std::vector<std::string> generators;  // buses
    std::vector<std::string> replay;      // ports
};

struct FileStatus {
    std::string name;
    std::uint64_t size = 0;
    std::int64_t since_ms = 0;  // wall clock of the file's start
};

struct DiskStatus {
    std::uint64_t free = 0;
    std::uint64_t total = 0;
    bool low = false;
};

struct Status {
    LoggerState state = LoggerState::detecting;
    std::int64_t uptime_s = 0;  // of the logger
    std::int64_t pi_ms = 0;
    ClockSource clock = ClockSource::unset;
    std::string mode;
    std::vector<ModeInfo> modes;
    bool switching = false;
    std::optional<std::string> scenario;  // of the generators running
    std::vector<std::string> scenarios;
    std::vector<BusStatus> buses;
    std::optional<RequestPortStatus> request_port;
    std::vector<Generators::BusStatus> generators;
    std::optional<ReplayStatus> replay;
    std::optional<FileStatus> file;
    DiskStatus disk;
    bool requests_busy = false;
    std::vector<RequestResult> requests;  // the last of each kind
    std::optional<RequestResult> last_request;
    std::vector<EventFeed::Event> events;  // oldest first
};

// A file opened for download: its size when it was opened (a file being
// written grows; the download gets what there was). A compressed file asked
// for decompressed is read through `decompressed` instead of `fd`.
struct Download {
    UniqueFd fd;
    std::uint64_t size = 0;
    std::shared_ptr<ZstdReader> decompressed;
};

// One check of POST /selftest.
struct SelfTestCheck {
    std::string name;
    bool ok = false;
    std::string detail;
};

class LoggerView {
public:
    LoggerView() = default;
    virtual ~LoggerView() = default;
    LoggerView(const LoggerView&) = delete;
    LoggerView& operator=(const LoggerView&) = delete;
    LoggerView(LoggerView&&) = delete;
    LoggerView& operator=(LoggerView&&) = delete;

    [[nodiscard]] virtual Status status() const = 0;

    // POST /record. Returns whether it records now.
    virtual bool set_recording(bool recording) = 0;
    // POST /time.
    virtual TimeKeeper::Report phone_time(std::int64_t phone_ms) = 0;
    // POST /bitrate: "auto" or one of the bitrates of the settings, for one
    // recording port or (nothing) for all of them; an error text otherwise.
    virtual std::optional<std::string> set_bitrate(const std::string& mode,
                                                   const std::optional<std::string>& interface) = 0;
    // GET /frames.
    [[nodiscard]] virtual FrameRing::Page frames(std::uint64_t after, std::size_t limit) const = 0;
    [[nodiscard]] virtual std::size_t max_page_frames() const = 0;
    // The name of a port by CanRecord::port (as in the files).
    [[nodiscard]] virtual std::string port_name(std::uint8_t port) const = 0;
    // POST /selftest: blocks for a few seconds (it asks the ECU).
    virtual std::vector<SelfTestCheck> self_test() = 0;

    // POST /mode: an error text (unknown mode or scenario), or whether a
    // switch was started (false: already so).
    struct ModeSwitch {
        bool switching = false;
        std::optional<std::string> error;
    };
    virtual ModeSwitch switch_mode(const std::string& mode,
                                   const std::optional<std::string>& scenario) = 0;

    // POST /emulator.
    enum class CommandOutcome : std::uint8_t { sent, no_generator, bad_command, not_running };
    struct CommandResult {
        CommandOutcome outcome = CommandOutcome::bad_command;
        std::string message;
    };
    virtual CommandResult emulator_command(const std::optional<std::string>& bus,
                                           Generators::Target target,
                                           const std::string& command) = 0;

    // POST /replay, POST /replay/stop.
    enum class ReplayOutcome : std::uint8_t { started, no_replay_port, not_found, bad_request };
    struct ReplayResult {
        ReplayOutcome outcome = ReplayOutcome::bad_request;
        std::string message;
    };
    virtual ReplayResult start_replay(const ReplayStart& replay) = 0;
    virtual void stop_replay() = 0;

    // POST /request: false when the mode makes no requests.
    [[nodiscard]] virtual bool has_request_port() const = 0;
    [[nodiscard]] virtual bool knows_request(const std::string& kind) const = 0;
    virtual Requester::Ticket submit_request(const std::string& kind,
                                             std::optional<std::uint8_t> destination) = 0;
    [[nodiscard]] virtual std::optional<RequestResult> request(std::uint32_t id) const = 0;

    [[nodiscard]] virtual std::vector<LogFileInfo> files() const = 0;
    // Nothing for a name that is not a log file of the directory. Throws
    // std::runtime_error when a compressed file cannot be decompressed.
    [[nodiscard]] virtual std::optional<Download> open_file(const std::string& name,
                                                            bool decompressed) const = 0;
    virtual RemoveResult remove_file(const std::string& name) = 0;
};

}  // namespace canlog
