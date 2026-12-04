#include "replayer.hpp"

#include "clock.hpp"
#include "log.hpp"
#include "replay_source.hpp"
#include "sys/can_writer.hpp"

#include <exception>
#include <map>
#include <memory>
#include <span>
#include <sstream>
#include <utility>

namespace canlog {
namespace {

std::string speed_text(double speed) {
    std::ostringstream out;
    out << speed;
    return out.str();
}

std::string map_text(const std::vector<ReplayMap>& map) {
    std::string out;
    for (const auto& m : map) {
        out += (out.empty() ? "" : ",") + m.from + ">" + m.to;
    }
    return out.empty() ? "-" : out;
}

}  // namespace

const char* replay_state_name(ReplayState state) {
    switch (state) {
        case ReplayState::playing:
            return "playing";
        case ReplayState::ended:
            return "ended";
        case ReplayState::stopped:
            return "stopped";
        case ReplayState::failed:
            return "failed";
    }
    return "failed";
}

Replayer::Replayer(std::vector<std::string> ports, std::uint32_t send_timeout_ms, LogQueue& markers)
    : ports_(std::move(ports)), send_timeout_(send_timeout_ms), markers_(&markers) {}

Replayer::~Replayer() {
    stop();
}

void Replayer::start(const std::filesystem::path& path, const ReplayStart& replay) {
    stop();
    {
        const std::lock_guard lock(mutex_);
        stop_ = false;
        started_ = true;
        status_ = ReplayStatus{.file = replay.file,
                               .loop = replay.loop,
                               .speed = replay.speed,
                               .map = replay.map,
                               .state = ReplayState::playing,
                               .error = {},
                               .progress = 0,
                               .loops = 0,
                               .sent = 0,
                               .failed = 0,
                               .skipped = 0};
    }
    thread_ = std::thread([this, path, replay] { run(path, replay); });
}

void Replayer::stop() {
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
}

std::optional<ReplayStatus> Replayer::status() const {
    const std::lock_guard lock(mutex_);
    return started_ ? std::optional(status_) : std::nullopt;
}

void Replayer::mark(const std::string& text) {
    markers_->push(Marker{realtime_ns(), text});
}

// False when stopped meanwhile.
bool Replayer::wait_until(std::chrono::steady_clock::time_point due) {
    std::unique_lock lock(mutex_);
    wake_.wait_until(lock, due, [this] { return stop_; });
    return !stop_;
}

void Replayer::run(const std::filesystem::path& path, const ReplayStart& replay) noexcept {
    try {
        play(path, replay);
    } catch (const std::exception& e) {
        {
            const std::lock_guard lock(mutex_);
            status_.state = ReplayState::failed;
            status_.error = e.what();
        }
        mark("replay_failed file=" + replay.file + " reason=" + e.what());
        log_line("replay of " + replay.file + " failed: " + e.what());
    }
}

// One pass over the file. False when stopped meanwhile.
bool Replayer::pass(const std::filesystem::path& path, const ReplayStart& replay, Pass& state) {
    LineReader reader(path);
    std::string line;
    while (reader.next(line)) {
        const ParsedLine parsed = parse_log_line(line);
        if (parsed.kind == LineKind::marker) {
            state.mapping->learn(file_marker_interfaces(line));
            continue;
        }
        const std::optional<std::string> port = parsed.kind == LineKind::frame
                                                    ? state.mapping->port_of(parsed.frame.interface)
                                                    : std::nullopt;
        if (!port) {
            const std::lock_guard lock(mutex_);
            ++status_.skipped;
            status_.map = state.mapping->map();
            continue;
        }
        if (!state.first_us) {
            state.first_us = parsed.frame.t_us;
            state.start = std::chrono::steady_clock::now();
        }
        const auto due = state.start + std::chrono::nanoseconds(replay_offset_ns(
                                           *state.first_us, parsed.frame.t_us, replay.speed));
        if (!wait_until(due)) {
            return false;
        }
        const bool sent = state.writers->at(*port)->send(
            parsed.frame.id, std::span(parsed.frame.data).first(parsed.frame.len), send_timeout_);
        const std::lock_guard lock(mutex_);
        ++(sent ? status_.sent : status_.failed);
        status_.progress = reader.progress();
        status_.map = state.mapping->map();
    }
    return true;
}

void Replayer::play(const std::filesystem::path& path, const ReplayStart& replay) {
    std::map<std::string, std::unique_ptr<CanWriter>> writers;
    for (const auto& port : ports_) {
        writers.emplace(port, std::make_unique<CanWriter>(port));
    }
    ReplayMapping mapping(replay.map, ports_);
    const auto counts = [this] {
        const std::lock_guard lock(mutex_);
        return " sent=" + std::to_string(status_.sent) +
               " failed=" + std::to_string(status_.failed) +
               " skipped=" + std::to_string(status_.skipped);
    };
    mark("replay_start file=" + replay.file + " speed=" + speed_text(replay.speed) +
         " loop=" + (replay.loop ? "1" : "0") + " map=" + map_text(replay.map));
    log_line("replay of " + replay.file + " started");
    for (std::uint64_t number = 1;; ++number) {
        Pass state{.writers = &writers, .mapping = &mapping, .first_us = {}, .start = {}};
        const bool done = pass(path, replay, state);
        const std::lock_guard lock(mutex_);
        if (!done || stop_) {
            status_.state = ReplayState::stopped;
            break;
        }
        status_.loops = number;
        status_.progress = 1;
        if (!replay.loop || !state.first_us) {
            status_.state = ReplayState::ended;
            break;
        }
        markers_->push(Marker{realtime_ns(), "replay_loop file=" + replay.file +
                                                 " pass=" + std::to_string(number + 1)});
    }
    bool ended = false;
    {
        const std::lock_guard lock(mutex_);
        ended = status_.state == ReplayState::ended;
    }
    mark(std::string(ended ? "replay_end" : "replay_stop") + " file=" + replay.file + counts());
    log_line("replay of " + replay.file + (ended ? " ended" : " stopped"));
}

}  // namespace canlog
