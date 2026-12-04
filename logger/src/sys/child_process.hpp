// A program the logger starts and watches (the bench generators): its output
// is appended to a file, and it gets SIGTERM when the logger dies, however it
// dies.
#pragma once

#include <sys/types.h>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace canlog {

class ChildProcess {
public:
    // argv[0] is a full path; nothing goes through a shell. Throws
    // std::system_error when the process cannot be made (a program that
    // cannot be run ends at once with status 127).
    ChildProcess(const std::vector<std::string>& argv, const std::filesystem::path& output);
    // Kills it (SIGKILL) if it still runs: call stop() first for a clean end.
    ~ChildProcess();
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;
    ChildProcess(ChildProcess&&) = delete;
    ChildProcess& operator=(ChildProcess&&) = delete;

    // Nothing while it runs; how it ended once it has (it is then reaped).
    std::optional<std::string> poll();
    [[nodiscard]] bool running() const {
        return !ended_;
    }

    // SIGTERM, then SIGKILL after `grace`; returns how it ended.
    std::string stop(std::chrono::milliseconds grace);

    [[nodiscard]] pid_t pid() const {
        return pid_;
    }

private:
    pid_t pid_ = -1;
    bool ended_ = false;
    std::string how_;
};

}  // namespace canlog
