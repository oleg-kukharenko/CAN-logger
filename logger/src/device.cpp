#include "device.hpp"

#include "clock.hpp"
#include "log.hpp"
#include "sys/boot.hpp"
#include "sys/fifo.hpp"

#include <linux/can.h>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <utility>

namespace canlog {
namespace {

constexpr char kFirstPrintable = ' ';
constexpr char kLastPrintable = '~';
constexpr const char* kBitrateChoice = "bitrate-";  // + interface, in the state directory

bool printable(const std::string& text) {
    return std::all_of(text.begin(), text.end(),
                       [](char c) { return c >= kFirstPrintable && c <= kLastPrintable; });
}

std::vector<CanRecord> data_frames(const std::vector<CanRecord>& frames) {
    std::vector<CanRecord> data;
    std::copy_if(frames.begin(), frames.end(), std::back_inserter(data),
                 [](const CanRecord& f) { return (f.id & CAN_ERR_FLAG) == 0; });
    return data;
}

// The owner's stop comes first; then the worst of the port.
LoggerState state_of(const BusStatus& b, bool port_ok, bool silent, bool recording) {
    if (!recording) {
        return LoggerState::stopped;
    }
    if (!port_ok) {
        return LoggerState::port_down;
    }
    if (b.bitrate == 0) {
        return LoggerState::detecting;
    }
    if (b.controller == CanState::bus_off) {
        return LoggerState::bus_off;
    }
    if (b.controller == CanState::error_passive) {
        return LoggerState::error_passive;
    }
    if (silent) {
        return LoggerState::bus_silent;
    }
    return LoggerState::recording;
}

}  // namespace

Device::Device(Parts parts)
    : parts_(std::move(parts)),
      config_(*parts_.config),
      ports_(all_ports(config_.device)),
      generators_(config_.generators, config_.device, *parts_.queue, parts_.make_link) {}

Device::~Device() {
    try {
        const std::unique_lock lock(parts_mutex_);
        end(true);
    } catch (const std::exception& e) {
        log_line(std::string("ending the mode: ") + e.what());
    }
}

std::uint8_t Device::port_number(const std::string& interface) const {
    const auto it = std::find(ports_.begin(), ports_.end(), interface);
    return static_cast<std::uint8_t>(it - ports_.begin());
}

std::string Device::port_name(std::uint8_t port) const {
    return port < ports_.size() ? ports_[port] : "unknown";
}

void Device::mark(const std::string& text) const {
    parts_.queue->push(Marker{realtime_ns(), text});
}

void Device::start(std::int64_t now_ns) {
    const std::unique_lock lock(parts_mutex_);
    begin(*find_mode(config_.device, config_.device.mode), config_.generators.scenario, now_ns);
    if (!config_.replay.at_boot.empty() && replayer_) {
        const ReplayStart& replay = config_.replay.at_boot.front();
        if (const auto error = check_replay(replay)) {
            log_line("replay at boot not started: " + *error);
            mark("replay_failed file=" + replay.file + " reason=" + *error);
        } else {
            replayer_->start(config_.storage.log_dir / replay.file, replay);
        }
    }
}

// The ports come up one after another, in the order of the roles.
void Device::begin(const ModeConfig& mode, const std::string& scenario, std::int64_t now_ns) {
    mode_ = &mode;
    scenario_ = scenario;
    // The session first: the markers of the mode go into its file.
    if (!mode.record.empty() && parts_.record_switch->recording()) {
        parts_.queue->push(RecordCommand{
            .start = true, .t_ns = realtime_ns(), .reason = "mode", .interfaces = mode.record});
        session_ = true;
    }
    mark("mode name=" + mode.name + (mode.generators.empty() ? "" : " scenario=" + scenario));
    log_line("mode " + mode.name);
    for (const std::string& port : mode.record) {
        begin_receiver(port);
    }
    for (const RequestRole& role : mode.requests) {
        begin_requests(role);
    }
    generators_.start(mode.generators, scenario, now_ns);
    std::vector<std::string> replay_ports;
    for (const PortRole& role : mode.replay) {
        if (begin_transmitter(role)) {
            replay_ports.push_back(role.port);
        }
    }
    for (const PortRole& role : mode.ack) {
        begin_transmitter(role);
    }
    if (!mode.replay.empty()) {
        replayer_ =
            std::make_unique<Replayer>(replay_ports, config_.replay.send_timeout_ms, *parts_.queue);
    }
}

void Device::begin_receiver(const std::string& port) {
    try {
        record_links_.push_back(parts_.make_link(port));
        const BootValue choice(config_.storage.state_dir / (kBitrateChoice + port), parts_.boot_id);
        std::string bitrate = choice.get().value_or(Receiver::kAuto);
        if (!Receiver::valid_mode(config_.can, bitrate)) {
            bitrate = Receiver::kAuto;
        }
        receivers_.push_back(std::make_unique<Receiver>(
            config_.can, port, port_number(port), *parts_.queue, *record_links_.back(),
            *parts_.pgns, *parts_.record_switch, bitrate));
    } catch (const std::exception& e) {
        // A port that does not exist: the others still record.
        log_line("recording port " + port + ": " + e.what());
        mark("port_lost interface=" + port + " reason=missing");
        if (record_links_.size() > receivers_.size()) {
            record_links_.pop_back();
        }
    }
}

void Device::begin_requests(const RequestRole& role) {
    const auto receiver =
        std::find_if(receivers_.begin(), receivers_.end(),
                     [&role](const auto& r) { return r->interface() == role.record; });
    const Receiver* source = receiver == receivers_.end() ? nullptr : receiver->get();
    try {
        request_link_ = parts_.make_link(role.port);
        requester_ = std::make_unique<Requester>(
            Requester::Settings{.requests = config_.requests,
                                .interface = role.port,
                                .tick = std::chrono::milliseconds(config_.can.tick_ms)},
            *request_link_, *parts_.queue,
            [source] { return source == nullptr ? 0U : source->bitrate(); });
    } catch (const std::exception& e) {
        log_line("request port " + role.port + ": " + e.what());
        requester_.reset();
        request_link_.reset();
    }
}

// False when the port could not be brought up.
bool Device::begin_transmitter(const PortRole& role) {
    try {
        auto link = parts_.make_link(role.port);
        link->start_transmitter(role.bitrate, config_.device.restart_ms,
                                config_.device.tx_queue_len);
        transmit_links_.push_back(std::move(link));
        return true;
    } catch (const std::exception& e) {
        log_line(e.what());
        mark("port_lost interface=" + role.port + " reason=start_failed");
        return false;
    }
}

void Device::end(bool closing) {
    if (mode_ == nullptr) {
        return;
    }
    replayer_.reset();
    requester_.reset();
    request_link_.reset();
    receivers_.clear();  // each takes its port down
    record_links_.clear();
    push_merged(INT64_MAX);
    generators_.stop();
    for (const auto& link : transmit_links_) {
        try {
            link->stop();
        } catch (const CanLinkError& e) {
            log_line(e.what());
        }
    }
    transmit_links_.clear();
    if (session_.exchange(false) && !closing) {
        parts_.queue->push(RecordCommand{
            .start = false, .t_ns = realtime_ns(), .reason = "mode", .interfaces = {}});
    }
    mode_ = nullptr;
}

std::vector<int> Device::receive_fds() const {
    std::vector<int> fds;
    fds.reserve(receivers_.size());
    for (const auto& r : receivers_) {
        fds.push_back(r->fd());
    }
    return fds;
}

void Device::push_merged(std::int64_t cutoff_ns) {
    merger_.take(cutoff_ns, merged_);
    if (merged_.empty()) {
        return;
    }
    parts_.queue->push(merged_);
    if (parts_.record_switch->recording()) {
        data_ = data_frames(merged_);
        parts_.ring->push(data_);
    }
}

void Device::step(std::int64_t now_ns) {
    std::optional<Pending> pending;
    {
        const std::lock_guard lock(pending_mutex_);
        pending = std::exchange(pending_, std::nullopt);
    }
    if (pending) {
        wake_.clear();
        const std::unique_lock lock(parts_mutex_);
        end(false);
        begin(*find_mode(config_.device, pending->mode), pending->scenario, now_ns);
        const std::lock_guard done(pending_mutex_);
        switching_ = pending_.has_value();
    }
    // Every frame received before this moment is in a socket now.
    const std::int64_t cutoff_ns = realtime_ns();
    for (const auto& receiver : receivers_) {
        receiver->step(now_ns, merger_);
    }
    push_merged(cutoff_ns);
    generators_.poll(now_ns);
}

LoggerView::ModeSwitch Device::request_switch(const std::string& mode,
                                              const std::optional<std::string>& scenario) {
    const ModeConfig* target = find_mode(config_.device, mode);
    if (target == nullptr) {
        return {.switching = false, .error = "no mode " + mode};
    }
    std::string chosen;
    {
        const std::shared_lock lock(parts_mutex_);
        chosen = scenario.value_or(scenario_);
    }
    if (scenario) {
        const auto names = generators_.scenarios();
        if (std::find(names.begin(), names.end(), *scenario) == names.end()) {
            return {.switching = false, .error = "no scenario " + *scenario};
        }
    }
    {
        const std::shared_lock lock(parts_mutex_);
        const std::lock_guard pending(pending_mutex_);
        if (!pending_ && !switching_ && mode_ == target &&
            (target->generators.empty() || chosen == scenario_)) {
            return {.switching = false, .error = std::nullopt};
        }
    }
    {
        const std::lock_guard lock(pending_mutex_);
        pending_ = Pending{.mode = mode, .scenario = chosen};
        switching_ = true;
    }
    wake_.raise();
    return {.switching = true, .error = std::nullopt};
}

void Device::fill(Status& s, bool recording) const {
    const std::int64_t now_ns = monotonic_ns();
    for (const ModeConfig& m : config_.device.modes) {
        ModeInfo info{
            .name = m.name, .record = m.record, .request = {}, .generators = {}, .replay = {}};
        if (!m.requests.empty()) {
            info.request = m.requests.front().port;
        }
        for (const auto& g : m.generators) {
            info.generators.push_back(g.bus);
        }
        for (const auto& r : m.replay) {
            info.replay.push_back(r.port);
        }
        s.modes.push_back(std::move(info));
    }
    s.scenarios = generators_.scenarios();
    {
        const std::lock_guard lock(pending_mutex_);
        s.switching = switching_;
    }
    const std::shared_lock lock(parts_mutex_);
    s.mode = mode_ == nullptr ? config_.device.mode : mode_->name;
    s.scenario = generators_.scenario();
    s.generators = generators_.status();
    if (replayer_) {
        s.replay = replayer_->status();
    }
    for (std::size_t i = 0; i < receivers_.size(); ++i) {
        const Receiver& r = *receivers_[i];
        const Receiver::Bus bus = r.bus();
        BusStatus b;
        b.interface = r.interface();
        b.bitrate = bus.bitrate;
        b.bitrate_mode = bus.mode;
        b.bitrates = config_.can.bitrates;
        b.frames_received = bus.received;
        b.frames_recognized = bus.recognized;
        b.frames_per_s = bus.frames_per_s;
        if (bus.last_frame_mono_ns) {
            b.last_frame_age_ms = (now_ns - *bus.last_frame_mono_ns) / kNsPerMs;
        }
        try {
            b.controller = record_links_[i]->state();
        } catch (const CanLinkError&) {
            b.controller = CanState::stopped;  // restarted by the bitrate detection just now
        }
        b.rx_overruns = rx_overruns(b.interface);
        b.state = state_of(b, bus.port_ok, bus.silent, recording);
        s.buses.push_back(std::move(b));
    }
    if (requester_ && mode_ != nullptr && !mode_->requests.empty()) {
        s.request_port = RequestPortStatus{.interface = mode_->requests.front().port,
                                           .logger_tx = requester_->frames_sent()};
    }
}

void Device::recording_changed(bool recording) {
    const std::shared_lock lock(parts_mutex_);
    if (mode_ == nullptr || mode_->record.empty() || session_.exchange(recording) == recording) {
        return;
    }
    parts_.queue->push(RecordCommand{
        .start = recording, .t_ns = realtime_ns(), .reason = "app", .interfaces = mode_->record});
}

std::optional<std::string> Device::set_bitrate(const std::string& mode,
                                               const std::optional<std::string>& interface) {
    if (!Receiver::valid_mode(config_.can, mode)) {
        return "bitrate: \"auto\" or one of the logger's bitrates";
    }
    const std::shared_lock lock(parts_mutex_);
    std::vector<Receiver*> targets;
    for (const auto& r : receivers_) {
        if (!interface || r->interface() == *interface) {
            targets.push_back(r.get());
        }
    }
    if (interface && targets.empty()) {
        return "interface: " + *interface + " is not a recording port of the mode";
    }
    for (Receiver* r : targets) {
        const BootValue choice(config_.storage.state_dir / (kBitrateChoice + r->interface()),
                               parts_.boot_id);
        if (mode == Receiver::kAuto) {
            choice.clear();
        } else {
            choice.set(mode);
        }
        r->request_mode(mode);
    }
    return std::nullopt;
}

LoggerView::CommandResult Device::emulator_command(const std::optional<std::string>& bus,
                                                   Generators::Target target,
                                                   const std::string& command) {
    using Outcome = LoggerView::CommandOutcome;
    const auto buses = generators_.buses();
    if (buses.empty()) {
        return {Outcome::no_generator, "no generator runs in this mode"};
    }
    if (!bus && buses.size() > 1) {
        return {Outcome::no_generator, "more than one generator runs: name the bus"};
    }
    const std::string name = bus.value_or(buses.front());
    const auto fifo = generators_.fifo(name, target);
    if (!fifo) {
        return {Outcome::no_generator, "no generator runs on bus " + name};
    }
    if (command.empty() || command.size() > config_.generators.max_command_bytes ||
        !printable(command)) {
        return {Outcome::bad_command, "a command is one line of printable ASCII, at most " +
                                          std::to_string(config_.generators.max_command_bytes) +
                                          " bytes"};
    }
    const std::string failed = write_fifo_line(*fifo, command);
    if (!failed.empty()) {
        return {Outcome::not_running, failed};
    }
    mark("emulator bus=" + name + " target=" + (target == Generators::Target::bus ? "bus" : "ecu") +
         " cmd=" + command);
    return {Outcome::sent, {}};
}

std::optional<std::string> Device::check_replay(const ReplayStart& replay) const {
    const auto path = config_.storage.log_dir / replay.file;
    if (replay.file.empty() || replay.file.find('/') != std::string::npos ||
        (!std::filesystem::is_regular_file(path) &&
         !std::filesystem::is_regular_file(path.string() + ".zst"))) {
        return "no file " + replay.file;
    }
    if (replay.speed < config_.replay.min_speed || replay.speed > config_.replay.max_speed) {
        return "speed out of range";
    }
    for (const ReplayMap& m : replay.map) {
        const auto& ports = replayer_->ports();
        if (std::find(ports.begin(), ports.end(), m.to) == ports.end()) {
            return "map: " + m.to + " is not a replay port of the mode";
        }
    }
    return std::nullopt;
}

LoggerView::ReplayResult Device::start_replay(const ReplayStart& replay) {
    using Outcome = LoggerView::ReplayOutcome;
    const std::shared_lock lock(parts_mutex_);
    const std::lock_guard one(replay_mutex_);
    if (!replayer_) {
        return {Outcome::no_replay_port, "the mode has no replay ports"};
    }
    if (const auto error = check_replay(replay)) {
        return {error->starts_with("no file") ? Outcome::not_found : Outcome::bad_request, *error};
    }
    replayer_->start(config_.storage.log_dir / replay.file, replay);
    return {Outcome::started, {}};
}

void Device::stop_replay() {
    const std::shared_lock lock(parts_mutex_);
    const std::lock_guard one(replay_mutex_);
    if (replayer_) {
        replayer_->stop();
    }
}

bool Device::has_request_port() const {
    const std::shared_lock lock(parts_mutex_);
    return requester_ != nullptr;
}

std::optional<std::string> Device::request_interface() const {
    const std::shared_lock lock(parts_mutex_);
    if (mode_ == nullptr || mode_->requests.empty()) {
        return std::nullopt;
    }
    return mode_->requests.front().port;
}

}  // namespace canlog
