// The log files of one recording session.
//
// A session is one run of the logger; its number grows by one with every
// start and survives restarts (state_dir). A session is a chain of files,
// "<UTC start>_<session>_<part>.<raw extension>": a new part begins when the open file
// reaches the size limit or has been open for the rotation period. Session
// and part order the files even when the clock of the Pi was wrong or was
// set in between.
//
// Every file starts with a "file" marker. The first file of a session then
// says how the previous session ended: "start" after a clean stop, "resumed
// previous=FILE" when it was cut off (power loss, crash) while writing FILE.
//
// Not thread-safe: one thread writes.
#pragma once

#include "can_record.hpp"
#include "clock.hpp"
#include "log_files.hpp"
#include "sys/unique_fd.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace canlog {

class LogWriter {
public:
    struct Settings {
        LogNaming naming;
        std::filesystem::path log_dir;
        std::filesystem::path state_dir;
        std::uint64_t rotate_bytes = 0;
        std::int64_t rotate_period_ns = 0;
        std::vector<std::string> ports;       // names of the ports by CanRecord::port
        std::vector<std::string> interfaces;  // the ports this session records (file marker)
        std::string version;                  // of the logger, for the "file" marker
    };

    // Starts a session and opens its first file. Creates the directories.
    // Throws std::system_error, as every method that touches the disk.
    LogWriter(Settings settings, LogTime now);

    // Lines go to a buffer; flush() hands it to the kernel, sync() also
    // waits until the data is on the disk.
    void frame(const CanRecord& record, std::int64_t mono_ns);
    void marker(std::int64_t real_ns, std::string_view text);
    void flush();
    void sync();

    // Ends the session cleanly: "stop" marker, data on the disk, file closed.
    void stop(std::int64_t real_ns, std::string_view reason);

    [[nodiscard]] std::uint32_t session() const {
        return session_;
    }
    [[nodiscard]] const std::string& file_name() const {
        return file_name_;
    }
    [[nodiscard]] std::uint64_t file_size() const {
        return file_size_;
    }
    // Wall clock of the open file's start.
    [[nodiscard]] std::int64_t file_started_ns() const {
        return opened_real_ns_;
    }

private:
    void open_part(LogTime now);
    void close_part();

    Settings settings_;
    std::uint32_t session_ = 0;
    std::uint32_t part_ = 0;
    UniqueFd file_;
    std::string file_name_;
    std::uint64_t file_size_ = 0;  // including the buffer
    std::int64_t opened_mono_ns_ = 0;
    std::int64_t opened_real_ns_ = 0;
    std::string buffer_;
    bool unsynced_ = false;
};

}  // namespace canlog
