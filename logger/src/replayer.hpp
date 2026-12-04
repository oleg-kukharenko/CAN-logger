// Replay: a recording of this logger played onto the replay ports of the
// mode with its original timing (or faster / slower), once or in a loop.
// Bench only: a vehicle recording may hold control messages; never on a
// vehicle bus.
//
// Markers:
//   replay_start file=NAME speed=1 loop=0 map=can-a>can-b
//   replay_loop file=NAME pass=2
//   replay_end file=NAME sent=N failed=N skipped=N
//   replay_stop file=NAME sent=N failed=N skipped=N
//   replay_failed file=NAME reason=TEXT
#pragma once

#include "canlog/config.hpp"
#include "log_queue.hpp"
#include "replay_source.hpp"
#include "sys/can_writer.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace canlog {

enum class ReplayState : std::uint8_t { playing, ended, stopped, failed };
const char* replay_state_name(ReplayState state);

struct ReplayStatus {
    std::string file;
    bool loop = false;
    double speed = 1;
    std::vector<ReplayMap> map;  // as applied so far
    ReplayState state = ReplayState::playing;
    std::string error;        // with failed
    double progress = 0;      // of the current pass, 0..1
    std::uint64_t loops = 0;  // passes completed
    std::uint64_t sent = 0;
    std::uint64_t failed = 0;   // not taken by the port in send_timeout_ms
    std::uint64_t skipped = 0;  // of interfaces not played, error frames, bad lines
};

class Replayer {
public:
    // `ports`: the replay ports of the mode, already up.
    Replayer(std::vector<std::string> ports, std::uint32_t send_timeout_ms, LogQueue& markers);
    // Stops a replay that runs.
    ~Replayer();
    Replayer(const Replayer&) = delete;
    Replayer& operator=(const Replayer&) = delete;
    Replayer(Replayer&&) = delete;
    Replayer& operator=(Replayer&&) = delete;

    [[nodiscard]] const std::vector<std::string>& ports() const {
        return ports_;
    }

    // Stops a replay that runs and starts this one. `path` is the file;
    // the map's targets must be ports of the replayer.
    void start(const std::filesystem::path& path, const ReplayStart& replay);
    void stop();
    [[nodiscard]] std::optional<ReplayStatus> status() const;

private:
    struct Pass {
        std::map<std::string, std::unique_ptr<CanWriter>>* writers = nullptr;
        ReplayMapping* mapping = nullptr;
        std::optional<std::int64_t> first_us;  // of the first frame sent in the pass
        std::chrono::steady_clock::time_point start;
    };
    void run(const std::filesystem::path& path, const ReplayStart& replay) noexcept;
    void play(const std::filesystem::path& path, const ReplayStart& replay);
    bool pass(const std::filesystem::path& path, const ReplayStart& replay, Pass& state);
    void mark(const std::string& text);
    bool wait_until(std::chrono::steady_clock::time_point due);

    std::vector<std::string> ports_;
    std::chrono::milliseconds send_timeout_;
    LogQueue* markers_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_ = false;     // guarded by mutex_
    bool started_ = false;  // guarded by mutex_: a replay has run
    ReplayStatus status_;   // guarded by mutex_
    std::thread thread_;
};

}  // namespace canlog
