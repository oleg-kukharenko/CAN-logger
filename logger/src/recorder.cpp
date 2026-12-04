#include "recorder.hpp"

#include "archiver.hpp"
#include "clock.hpp"
#include "device.hpp"
#include "event_feed.hpp"
#include "frame_ring.hpp"
#include "http_server.hpp"
#include "log.hpp"
#include "log_files.hpp"
#include "log_queue.hpp"
#include "log_writer.hpp"
#include "logger_view.hpp"
#include "pgn_set.hpp"
#include "record_switch.hpp"
#include "sys/boot.hpp"
#include "sys/clock_control.hpp"
#include "sys/file_io.hpp"
#include "time_keeper.hpp"
#include "writer_thread.hpp"

#include <poll.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace canlog {
namespace {

constexpr std::uint64_t kBytesPerMb = 1024ULL * 1024ULL;
constexpr auto kSelfTestRequestLimit = std::chrono::seconds(4);
constexpr auto kSelfTestPoll = std::chrono::milliseconds(50);
constexpr std::uint32_t kBitsPerKbit = 1000;

// The logger as the HTTP API sees it.
class RecorderView final : public LoggerView {
public:
    RecorderView(const Config& config, Device& device, const WriterThread& writer,
                 Archiver& archiver, RecordSwitch& record_switch, TimeKeeper& time_keeper,
                 const FrameRing& ring, const EventFeed& events)
        : config_(config),
          device_(device),
          ring_(ring),
          events_(events),
          time_keeper_(time_keeper),
          record_switch_(record_switch),
          writer_(writer),
          archiver_(archiver),
          started_ns_(monotonic_ns()) {}

    [[nodiscard]] Status status() const override {
        const std::int64_t now_ns = monotonic_ns();
        Status s;
        s.uptime_s = (now_ns - started_ns_) / kNsPerSecond;
        s.pi_ms = realtime_ns() / kNsPerMs;
        s.clock = time_keeper_.clock();
        const bool recording = record_switch_.recording();
        device_.fill(s, recording);
        s.file = writer_.file();
        s.disk = {archiver_.free_bytes(), disk_total(), archiver_.space_low()};
        device_.with_requester([&s](const Requester* requester) {
            if (requester != nullptr) {
                s.requests_busy = requester->busy();
                s.requests = requester->last_of_each_kind();
                s.last_request = requester->last();
            }
            return 0;
        });
        s.events = events_.last();
        s.state = state_of(s, recording);
        return s;
    }

    ModeSwitch switch_mode(const std::string& mode,
                           const std::optional<std::string>& scenario) override {
        return device_.request_switch(mode, scenario);
    }
    CommandResult emulator_command(const std::optional<std::string>& bus, Generators::Target target,
                                   const std::string& command) override {
        return device_.emulator_command(bus, target, command);
    }
    ReplayResult start_replay(const ReplayStart& replay) override {
        return device_.start_replay(replay);
    }
    void stop_replay() override {
        device_.stop_replay();
    }

    TimeKeeper::Report phone_time(std::int64_t phone_ms) override {
        return time_keeper_.phone_time(phone_ms);
    }

    bool set_recording(bool recording) override {
        record_switch_.set(recording, [this, recording] { device_.recording_changed(recording); });
        return record_switch_.recording();
    }

    [[nodiscard]] bool has_request_port() const override {
        return device_.has_request_port();
    }
    [[nodiscard]] bool knows_request(const std::string& kind) const override {
        return std::any_of(config_.requests.kinds.begin(), config_.requests.kinds.end(),
                           [&kind](const RequestKind& k) { return k.name == kind; });
    }
    Requester::Ticket submit_request(const std::string& kind,
                                     std::optional<std::uint8_t> destination) override {
        return device_.with_requester([&](Requester* requester) {
            return requester == nullptr ? Requester::Ticket{}
                                        : requester->submit(kind, destination);
        });
    }
    [[nodiscard]] std::optional<RequestResult> request(std::uint32_t id) const override {
        return device_.with_requester([id](const Requester* requester) {
            return requester == nullptr ? std::nullopt : requester->result(id);
        });
    }

    [[nodiscard]] std::vector<LogFileInfo> files() const override {
        return archiver_.list();
    }
    [[nodiscard]] std::optional<Download> open_file(const std::string& name,
                                                    bool decompressed) const override {
        const auto file = LogNaming(config_.storage.raw_extension).parse(name);
        if (!file || file->kind == LogFileKind::digest) {
            return std::nullopt;
        }
        const auto path = config_.storage.log_dir / name;
        if (!stat_file(path)) {
            return std::nullopt;
        }
        Download download;
        if (decompressed && file->kind == LogFileKind::zst) {
            download.decompressed = std::make_shared<ZstdReader>(open_for_reading(path), path);
            download.size = download.decompressed->size();
            return download;
        }
        download.fd = open_for_reading(path);
        download.size = file_size(download.fd.get(), path);
        return download;
    }

    std::optional<std::string> set_bitrate(const std::string& mode,
                                           const std::optional<std::string>& interface) override {
        return device_.set_bitrate(mode, interface);
    }

    [[nodiscard]] FrameRing::Page frames(std::uint64_t after, std::size_t limit) const override {
        return ring_.after(after, limit);
    }
    [[nodiscard]] std::size_t max_page_frames() const override {
        return config_.stream.max_page_frames;
    }
    [[nodiscard]] std::string port_name(std::uint8_t port) const override {
        return device_.port_name(port);
    }

    std::vector<SelfTestCheck> self_test() override;
    SelfTestCheck request_check();
    RemoveResult remove_file(const std::string& name) override {
        return archiver_.remove(name);
    }

private:
    // A mode without recording ports is off; the owner's stop comes next;
    // then the worst of the ports, then the disk.
    static LoggerState state_of(const Status& s, bool recording) {
        if (s.buses.empty()) {
            return LoggerState::off;
        }
        if (!recording) {
            return LoggerState::stopped;
        }
        LoggerState worst = LoggerState::recording;
        for (const LoggerState state :
             {LoggerState::port_down, LoggerState::detecting, LoggerState::bus_off,
              LoggerState::error_passive, LoggerState::bus_silent}) {
            if (std::any_of(s.buses.begin(), s.buses.end(),
                            [state](const BusStatus& b) { return b.state == state; })) {
                worst = state;
                break;
            }
        }
        if (worst == LoggerState::recording && s.disk.low) {
            return LoggerState::disk_low;
        }
        return worst;
    }

    [[nodiscard]] std::uint64_t disk_total() const {
        try {
            return total_bytes(config_.storage.log_dir);
        } catch (const std::system_error&) {
            return 0;
        }
    }

    const Config& config_;
    Device& device_;
    const FrameRing& ring_;
    const EventFeed& events_;
    TimeKeeper& time_keeper_;
    RecordSwitch& record_switch_;
    const WriterThread& writer_;
    Archiver& archiver_;
    std::int64_t started_ns_;
};

std::vector<SelfTestCheck> RecorderView::self_test() {
    std::vector<SelfTestCheck> checks;
    const Status s = status();
    const auto& can = config_.can;
    checks.push_back({"Mode", true, s.mode});

    for (const BusStatus& bus : s.buses) {
        const bool port_ok =
            bus.controller == CanState::error_active || bus.controller == CanState::error_warning;
        checks.push_back(
            {"Recording port " + bus.interface, port_ok,
             std::string("listen-only, controller ") + can_state_name(bus.controller)});
        checks.push_back({"Bitrate " + bus.interface, bus.bitrate != 0,
                          bus.bitrate == 0
                              ? "not found yet (mode " + bus.bitrate_mode + ")"
                              : std::to_string(bus.bitrate / kBitsPerKbit) + " kbit/s, " +
                                    (bus.bitrate_mode == "auto" ? "detected" : "fixed")});
        const bool traffic =
            bus.last_frame_age_ms &&
            *bus.last_frame_age_ms < static_cast<std::int64_t>(can.silent_timeout_ms);
        checks.push_back({"Traffic " + bus.interface, traffic,
                          traffic ? std::to_string(bus.frames_per_s) + " frames/s, " +
                                        std::to_string(bus.frames_recognized) + " of " +
                                        std::to_string(bus.frames_received) + " recognized"
                                  : "no frames for longer than " +
                                        std::to_string(can.silent_timeout_ms) + " ms"});
    }
    if (!s.buses.empty()) {
        checks.push_back({"Recording", s.file.has_value(),
                          s.file ? s.file->name + ", " + std::to_string(s.file->size / 1024) + " KB"
                                 : "stopped from the phone"});
    }
    for (const auto& generator : s.generators) {
        for (const auto& program : generator.programs) {
            checks.push_back({"Generator " + generator.bus + " " + program.program, program.running,
                              program.interface +
                                  (program.running ? ", running" : ", not running") +
                                  ", restarts " + std::to_string(program.restarts)});
        }
    }

    // A real write to the log directory, brought to the disk and removed.
    std::string disk_detail;
    bool disk_ok = false;
    try {
        const auto probe = config_.storage.log_dir / ".selftest";
        write_file_atomic(probe, "selftest\n");
        remove_file_synced(probe);
        disk_ok = !s.disk.low;
        disk_detail = "write ok, " + std::to_string(s.disk.free / kBytesPerMb) + " MB free";
    } catch (const std::system_error& e) {
        disk_detail = e.what();
    }
    checks.push_back({"Disk", disk_ok, disk_detail});

    checks.push_back({"Clock", s.clock != ClockSource::unset,
                      std::string("source ") + clock_source_name(s.clock)});

    if (s.request_port) {
        checks.push_back(request_check());
    }
    return checks;
}

// A request through the request port, to the ECU: the first kind of the
// settings, waited for up to kSelfTestRequestLimit.
SelfTestCheck RecorderView::request_check() {
    const std::string kind = config_.requests.kinds.front().name;
    const auto ticket = submit_request(kind, std::nullopt);
    if (!ticket.accepted) {
        return {"Request to the ECU", false,
                std::string("not sent: ") + request_outcome_name(ticket.refusal)};
    }
    const auto deadline = std::chrono::steady_clock::now() + kSelfTestRequestLimit;
    std::optional<RequestResult> result;
    while (std::chrono::steady_clock::now() < deadline) {
        result = request(ticket.id);
        if (result && result->outcome != RequestOutcome::pending) {
            break;
        }
        std::this_thread::sleep_for(kSelfTestPoll);
    }
    if (!result || result->outcome != RequestOutcome::ok) {
        return {"Request to the ECU", false,
                kind + ": " + (result ? request_outcome_name(result->outcome) : "no outcome")};
    }
    return {"Request to the ECU", true,
            kind + " = " + result->value.text +
                (result->value.unit.empty() ? "" : " " + result->value.unit) + " via " +
                device_.request_interface().value_or("-")};
}

}  // namespace

void record(const Config& config, const LinkFactory& make_link, const std::string& version,
            int stop_fd) {
    const auto& storage = config.storage;

    EventFeed events(config.http.status_events);
    events.add(realtime_ns(), "logger_start version=" + version);
    LogQueue queue(storage.queue_frames, &events);
    const std::string boot = boot_id();
    FrameRing ring(config.stream.buffer_frames);
    PgnSet pgns;
    try {
        pgns = PgnSet::load(config.stream.j1939_database);
    } catch (const std::runtime_error& e) {
        // The statistics lose "recognized"; the recording does not wait for it.
        log_line(std::string(e.what()) + ": frames will not be counted as recognized");
    }
    // Stopped from the phone in this boot: stays stopped.
    RecordSwitch record_switch(storage.state_dir, boot);
    if (!record_switch.recording()) {
        log_line("recording stopped from the app until the Pi reboots");
    }
    TimeKeeper time_keeper({.time = config.time,
                            .state_dir = storage.state_dir,
                            .boot_id = boot,
                            .set_clock = &set_realtime_ns},
                           queue);
    const LogNaming naming(storage.raw_extension);
    const LogWriter::Settings writer_settings{
        .naming = naming,
        .log_dir = storage.log_dir,
        .state_dir = storage.state_dir,
        .rotate_bytes = storage.rotate_size_mb * kBytesPerMb,
        .rotate_period_ns = storage.rotate_period_s * kNsPerSecond,
        .ports = all_ports(config.device),
        .interfaces = {},
        .version = version};
    // The archiver looks at the directory before the first session makes it.
    std::filesystem::create_directories(storage.log_dir);
    // Stopped after the writer (reverse order): its last rotation is seen.
    Archiver archiver({.archive = {.naming = naming,
                                   .log_dir = storage.log_dir,
                                   .zstd_level = storage.zstd_level,
                                   .min_free_bytes = storage.min_free_mb * kBytesPerMb,
                                   .free_bytes = {}},
                       .check_period = std::chrono::seconds(storage.space_check_period_s)},
                      queue, std::nullopt);
    // Sessions begin with the mode (Device).
    WriterThread writer_thread(writer_settings, std::nullopt, queue, archiver,
                               std::chrono::milliseconds(storage.sync_period_ms));

    {
        // Ended before the writer finishes: the mode's ports and programs go
        // down while the queue is still taken.
        Device device({.config = &config,
                       .queue = &queue,
                       .ring = &ring,
                       .pgns = &pgns,
                       .record_switch = &record_switch,
                       .boot_id = boot,
                       .make_link = make_link});
        device.start(monotonic_ns());

        // The very last: stopped before anything it looks at.
        RecorderView view(config, device, writer_thread, archiver, record_switch, time_keeper, ring,
                          events);
        const HttpServer http(
            {.bind = config.http.bind,
             .port = config.http.port,
             .token_file = config.http.token_file,
             .threads = config.http.threads,
             .read_timeout = std::chrono::milliseconds(config.http.read_timeout_ms),
             .write_timeout = std::chrono::milliseconds(config.http.write_timeout_ms),
             .max_body_bytes = config.http.max_body_bytes,
             .retry = std::chrono::milliseconds(config.http.retry_ms)},
            view);

        std::vector<pollfd> waits;
        for (;;) {
            waits.clear();
            waits.push_back({.fd = stop_fd, .events = POLLIN, .revents = 0});
            waits.push_back({.fd = writer_thread.failed_fd(), .events = POLLIN, .revents = 0});
            waits.push_back({.fd = device.wake_fd(), .events = POLLIN, .revents = 0});
            for (const int fd : device.receive_fds()) {
                waits.push_back({.fd = fd, .events = POLLIN, .revents = 0});
            }
            if (::poll(waits.data(), waits.size(), static_cast<int>(config.can.tick_ms)) < 0 &&
                errno != EINTR) {
                throw std::system_error(errno, std::generic_category(), "poll");
            }
            if (waits[0].revents != 0 || waits[1].revents != 0) {
                break;
            }
            device.step(monotonic_ns());
        }
    }
    writer_thread.finish();
    log_line("recording stopped");
}

}  // namespace canlog
