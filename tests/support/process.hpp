// Child processes and files of an integration test.
#pragma once

#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace support {

inline std::string require_env(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        throw std::runtime_error(std::string(name) + " is not set: run this test through CI");
    }
    return value;
}

inline std::string read_file(const std::filesystem::path& file) {
    const std::ifstream in(file);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// Polls `done` until it holds; false when the timeout passes first.
inline bool wait_until(std::chrono::milliseconds timeout, const std::function<bool()>& done) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!done()) {
        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

// A unique directory under the system's temporary one, removed at the end.
class TempDir {
public:
    explicit TempDir(const std::string& prefix) {
        std::string pattern =
            (std::filesystem::temp_directory_path() / (prefix + "XXXXXX")).string();
        if (::mkdtemp(pattern.data()) == nullptr) {
            throw std::runtime_error("mkdtemp failed");
        }
        path_ = pattern;
    }
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    TempDir(TempDir&&) = delete;
    TempDir& operator=(TempDir&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const {
        return path_;
    }

private:
    std::filesystem::path path_;
};

// `program ARGS...` with stdout and stderr in `log`. Terminated (SIGTERM) by
// the destructor unless stopped earlier.
class Process {
public:
    Process(const std::string& program, const std::vector<std::string>& args,
            const std::filesystem::path& log) {
        std::vector<std::string> words{program};
        words.insert(words.end(), args.begin(), args.end());
        std::vector<char*> argv;
        argv.reserve(words.size() + 1);
        for (std::string& word : words) {
            argv.push_back(word.data());
        }
        argv.push_back(nullptr);
        // Or the child would write our buffered output a second time.
        if (std::fflush(nullptr) != 0) {
            throw std::runtime_error("fflush failed");
        }
        pid_ = ::fork();
        if (pid_ == 0) {
            if (std::freopen(log.c_str(), "w", stdout) == nullptr ||
                ::dup2(STDOUT_FILENO, STDERR_FILENO) < 0) {
                ::_exit(126);
            }
            ::execv(program.c_str(), argv.data());
            ::_exit(127);
        }
        if (pid_ < 0) {
            throw std::runtime_error("fork failed");
        }
    }
    // `program --config FILE`.
    Process(const std::string& program, const std::filesystem::path& config,
            const std::filesystem::path& log)
        : Process(program, std::vector<std::string>{"--config", config.string()}, log) {}
    ~Process() {
        if (pid_ > 0) {
            static_cast<void>(stop(SIGTERM));
        }
    }
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    Process(Process&&) = delete;
    Process& operator=(Process&&) = delete;

    // Sends the signal and waits for the end; returns the wait status.
    int stop(int signal) {
        int status = 0;
        ::kill(pid_, signal);
        ::waitpid(std::exchange(pid_, -1), &status, 0);
        return status;
    }

    // False once the process has ended by itself.
    [[nodiscard]] bool running() {
        if (pid_ > 0 && ::waitpid(pid_, nullptr, WNOHANG) == pid_) {
            pid_ = -1;
        }
        return pid_ > 0;
    }

private:
    pid_t pid_ = -1;
};

}  // namespace support
