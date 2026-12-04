// Reading a recording of this logger for replay: the candump lines of a log
// file (plain or compressed), the file marker that names the recorded
// interfaces, the time a frame is due, and which port plays which recorded
// interface.
#pragma once

#include "canlog/config.hpp"
#include "zstd_file.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace canlog {

struct ReplayFrame {
    std::int64_t t_us = 0;  // as recorded
    std::string interface;
    std::uint32_t id = 0;  // with the SocketCAN flags (EFF, RTR)
    std::uint8_t len = 0;
    std::array<std::uint8_t, 8> data{};
};

enum class LineKind : std::uint8_t {
    frame,
    marker,       // "# ..." and empty lines: nothing to send
    error_frame,  // recorded error frames are not sent
    malformed,
};

struct ParsedLine {
    LineKind kind = LineKind::malformed;
    ReplayFrame frame;  // with `frame`
};

// "(1795793400.123456) can-a 18FEF100#0102030405060708", "(…) can-a 123#R",
// "(…) can-a 123#R4", "(…) can-a 123#" (no data).
ParsedLine parse_log_line(std::string_view line);

// The interfaces a file marker names ("… canlog file … interfaces=can-a,can-b …"
// or, in older files, "interface=can-a"); empty for any other line.
std::vector<std::string> file_marker_interfaces(std::string_view line);

// When a frame recorded at `t_us` is due, after the start of the pass, at
// `speed` (2: twice as fast).
std::int64_t replay_offset_ns(std::int64_t first_us, std::int64_t t_us, double speed);

// Which replay port plays which recorded interface. With an explicit map,
// only the interfaces it names are played; without one, the recorded
// interfaces get the replay ports in order: first those the file marker
// names, then any other in order of appearance, while ports are left.
class ReplayMapping {
public:
    ReplayMapping(std::vector<ReplayMap> map, std::vector<std::string> ports);

    void learn(const std::vector<std::string>& recorded);
    // Nothing: the interface is not played (its frames are skipped).
    std::optional<std::string> port_of(const std::string& recorded);
    [[nodiscard]] const std::vector<ReplayMap>& map() const {
        return map_;
    }

private:
    std::vector<ReplayMap> map_;
    std::vector<std::string> ports_;
    bool fixed_;
};

// The lines of a log file, forward. A ".zst" file is read decompressed; a
// file that is gone is looked for compressed (FILE.zst).
class LineReader {
public:
    // Throws std::system_error / std::runtime_error when it cannot be read.
    explicit LineReader(const std::filesystem::path& asked);
    ~LineReader();
    LineReader(const LineReader&) = delete;
    LineReader& operator=(const LineReader&) = delete;
    LineReader(LineReader&&) = delete;
    LineReader& operator=(LineReader&&) = delete;

    // False at the end of the file.
    bool next(std::string& line);
    // Of the file read, 0..1.
    [[nodiscard]] double progress() const;

private:
    bool fill();

    std::unique_ptr<ZstdReader> zstd_;
    std::ifstream plain_;
    std::uint64_t size_ = 0;
    std::uint64_t offset_ = 0;  // read from the file so far
    std::string buffer_;
    std::size_t pos_ = 0;
    bool eof_ = false;
};

}  // namespace canlog
