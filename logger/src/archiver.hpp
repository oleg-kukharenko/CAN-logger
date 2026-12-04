// The thread that runs the Archive: at start (what earlier runs left), after
// every rotation and every check period. It runs in the idle classes of the
// scheduler and of the disk; the receiver and the writer always come first.
//
// What it does to the log goes in as markers:
//   removed file=NAME reason=space      a compressed file removed for space
//   space_low free_mb=N                 still short of space after removals;
//                                       repeated in every new file while it lasts
//   space_ok free_mb=N                  enough space again
// A failure (a broken file, no space even for the compressed copy) is logged
// and tried again at the next check: the recording goes on regardless.
#pragma once

#include "archive.hpp"
#include "log_files.hpp"
#include "log_queue.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace canlog {

class Archiver {
public:
    struct Settings {
        Archive::Settings archive;
        std::chrono::nanoseconds check_period{};
    };

    // `open_file`: the file the writer has open now; nothing while the
    // recording is stopped.
    Archiver(Settings settings, LogQueue& markers, const std::optional<std::string>& open_file);
    // Stops at once: a compression under way is abandoned and done again by
    // the next run.
    ~Archiver();
    Archiver(const Archiver&) = delete;
    Archiver& operator=(const Archiver&) = delete;
    Archiver(Archiver&&) = delete;
    Archiver& operator=(Archiver&&) = delete;

    // The writer went on to a new file: the previous one is closed.
    void file_opened(const std::string& name);
    // The recording stopped: `name` is closed and nothing is open.
    void file_closed(const std::string& name);

    [[nodiscard]] bool space_low() const {
        return space_low_.load();
    }
    // As of the last check.
    [[nodiscard]] std::uint64_t free_bytes() const;

    // For the HTTP API; see Archive.
    [[nodiscard]] std::vector<LogFileInfo> list() const;
    RemoveResult remove(const std::string& name);

private:
    void run() noexcept;
    void work();
    void report(const Archive::Space& space);
    void mark(std::string text);

    Archive archive_;
    LogQueue& markers_;
    std::chrono::nanoseconds check_period_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    LogFileName open_;  // guarded by mutex_
    bool rotated_ = false;
    bool tidied_ = false;
    std::string last_error_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> space_low_{false};
    // Guarded by mutex_: a 64-bit atomic needs libatomic on armv7.
    std::uint64_t free_bytes_ = 0;
    std::thread thread_;  // the last member: starts when the rest is ready
};

}  // namespace canlog
