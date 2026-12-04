#include "log_writer.hpp"

#include "log_files.hpp"
#include "log_format.hpp"
#include "sys/file_io.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <ctime>
#include <fstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace canlog {
namespace {

std::string joined(const std::vector<std::string>& names) {
    std::string out;
    for (const auto& name : names) {
        out += (out.empty() ? "" : ",") + name;
    }
    return out;
}

// Names inside state_dir.
constexpr std::string_view kSessionFile = "session";  // number of the last session
constexpr std::string_view kOpenFile = "open";  // the file being written; absent after a clean stop

std::string read_line(const std::filesystem::path& file) {
    std::ifstream in(file);
    std::string line;
    std::getline(in, line);
    return line;
}

std::uint32_t to_number(std::string_view text) {
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.begin(), text.end(), value);
    return error == std::errc() && end == text.end() ? value : 0;
}

// The highest session among the log files: the number goes on from there
// even when the state file is lost.
std::uint32_t last_session_of_files(const LogNaming& naming, const std::filesystem::path& log_dir) {
    std::uint32_t last = 0;
    for (const auto& entry : std::filesystem::directory_iterator(log_dir)) {
        if (const auto file = naming.parse(entry.path().filename().string())) {
            last = std::max(last, file->session);
        }
    }
    return last;
}

// "20261127T153000", UTC.
std::string utc_stamp(std::int64_t real_ns) {
    const auto seconds = static_cast<std::time_t>(real_ns / kNsPerSecond);
    std::tm parts{};
    if (::gmtime_r(&seconds, &parts) == nullptr) {
        throw std::runtime_error("time out of calendar range");
    }
    std::array<char, 32> text{};
    const std::size_t length = std::strftime(text.data(), text.size(), "%Y%m%dT%H%M%S", &parts);
    return {text.data(), length};
}

}  // namespace

LogWriter::LogWriter(Settings settings, LogTime now) : settings_(std::move(settings)) {
    std::filesystem::create_directories(settings_.log_dir);
    std::filesystem::create_directories(settings_.state_dir);

    const auto session_file = settings_.state_dir / kSessionFile;
    session_ = std::max(to_number(read_line(session_file)),
                        last_session_of_files(settings_.naming, settings_.log_dir)) +
               1;
    write_file_atomic(session_file, std::to_string(session_) + "\n");

    const std::string cut_off = read_line(settings_.state_dir / kOpenFile);
    open_part(now);
    marker(now.real_ns, cut_off.empty() ? "start" : "resumed previous=" + cut_off);
}

void LogWriter::open_part(LogTime now) {
    ++part_;
    file_name_ = settings_.naming.raw_name(utc_stamp(now.real_ns), session_, part_);
    file_ = create_log_file(settings_.log_dir / file_name_);
    file_size_ = 0;
    opened_mono_ns_ = now.mono_ns;
    opened_real_ns_ = now.real_ns;
    write_file_atomic(settings_.state_dir / kOpenFile, file_name_ + "\n");
    marker(now.real_ns,
           "file session=" + std::to_string(session_) + " part=" + std::to_string(part_) +
               " interfaces=" + joined(settings_.interfaces) + " version=" + settings_.version);
}

void LogWriter::close_part() {
    sync();
    file_.reset();
}

void LogWriter::frame(const CanRecord& record, std::int64_t mono_ns) {
    if (file_size_ >= settings_.rotate_bytes ||
        mono_ns - opened_mono_ns_ >= settings_.rotate_period_ns) {
        // The new file is named after the frame that opens it.
        close_part();
        open_part({record.t_ns, mono_ns});
    }
    const std::size_t before = buffer_.size();
    static const std::string kUnknown = "unknown";
    append_frame_line(
        buffer_, record.port < settings_.ports.size() ? settings_.ports[record.port] : kUnknown,
        record);
    file_size_ += buffer_.size() - before;
}

void LogWriter::marker(std::int64_t real_ns, std::string_view text) {
    const std::size_t before = buffer_.size();
    append_marker_line(buffer_, real_ns, text);
    file_size_ += buffer_.size() - before;
}

void LogWriter::flush() {
    if (buffer_.empty()) {
        return;
    }
    write_all(file_.get(), buffer_, settings_.log_dir / file_name_);
    buffer_.clear();
    unsynced_ = true;
}

void LogWriter::sync() {
    flush();
    if (unsynced_) {
        sync_data(file_.get(), settings_.log_dir / file_name_);
        unsynced_ = false;
    }
}

void LogWriter::stop(std::int64_t real_ns, std::string_view reason) {
    std::string text = "stop reason=";
    text.append(reason);
    marker(real_ns, text);
    close_part();
    remove_file_synced(settings_.state_dir / kOpenFile);
}

}  // namespace canlog
