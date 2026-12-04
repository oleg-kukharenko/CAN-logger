// The thread that owns the log files: takes frames, markers and record
// commands from the queue in order, writes them, brings them to the disk,
// and tells the archiver which file is open.
//
// A record command "stop" ends the session ("stop reason=app") and closes
// its file; until "start", frames and markers are not written. "start"
// begins a new session. A failure of the disk ends the thread and raises
// failed_fd(); finish() rethrows it.
#pragma once

#include "archiver.hpp"
#include "log_queue.hpp"
#include "log_writer.hpp"
#include "logger_view.hpp"
#include "sys/wake_fd.hpp"

#include <chrono>
#include <exception>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace canlog {

class WriterThread {
public:
    // `writer`: the session already begun, nothing when the recording is
    // stopped; `settings` make the sessions that "start" begins.
    WriterThread(LogWriter::Settings settings, std::optional<LogWriter> writer, LogQueue& queue,
                 Archiver& archiver, std::chrono::nanoseconds sync_period);
    // Without finish() (the receiver failed): the session is still ended.
    ~WriterThread();
    WriterThread(const WriterThread&) = delete;
    WriterThread& operator=(const WriterThread&) = delete;
    WriterThread(WriterThread&&) = delete;
    WriterThread& operator=(WriterThread&&) = delete;

    [[nodiscard]] int failed_fd() const {
        return failed_.fd();
    }

    // The open file as of the last batch written; nothing while stopped.
    [[nodiscard]] std::optional<FileStatus> file() const;

    // Writes what is left in the queue and ends the session.
    void finish();

private:
    void join();
    void run() noexcept;
    void write_until_closed();
    void apply(const RecordCommand& command, std::int64_t mono_ns);
    void publish_file();
    // The archiver learns of every file opened, once.
    void tell_archiver();

    LogWriter::Settings settings_;
    std::optional<LogWriter> writer_;  // nothing while stopped
    LogQueue& queue_;
    Archiver& archiver_;
    std::chrono::nanoseconds sync_period_;
    std::string told_;  // the open file the archiver knows of; empty: none
    mutable std::mutex file_mutex_;
    std::optional<FileStatus> file_;  // guarded by file_mutex_
    WakeFd failed_;
    std::exception_ptr error_;
    std::thread thread_;  // the last member: starts when the rest is ready
};

}  // namespace canlog
