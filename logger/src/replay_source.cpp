#include "replay_source.hpp"

#include "sys/file_io.hpp"

#include <linux/can.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <span>

namespace canlog {
namespace {

constexpr std::int64_t kUsPerSecond = 1'000'000;
constexpr std::int64_t kNsPerUs = 1000;
constexpr std::size_t kMicrosDigits = 6;
constexpr std::size_t kStandardIdDigits = 3;
constexpr int kHex = 16;
constexpr std::size_t kChunk = std::size_t{64} * 1024;
constexpr std::string_view kZstExtension = ".zst";
constexpr std::string_view kFileMarker = " canlog file ";

template <typename T>
bool number(std::string_view text, T& out, int base = 10) {
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, out, base);
    return result.ec == std::errc() && result.ptr == end && !text.empty();
}

bool parse_time(std::string_view text, std::int64_t& t_us) {
    const std::size_t dot = text.find('.');
    std::int64_t seconds = 0;
    std::int64_t micros = 0;
    if (dot == std::string_view::npos || text.size() - dot - 1 != kMicrosDigits ||
        !number(text.substr(0, dot), seconds) || !number(text.substr(dot + 1), micros)) {
        return false;
    }
    t_us = seconds * kUsPerSecond + micros;
    return true;
}

bool parse_data(std::string_view hex, ReplayFrame& frame) {
    if (hex.size() % 2 != 0 || hex.size() / 2 > frame.data.size()) {
        return false;
    }
    frame.len = static_cast<std::uint8_t>(hex.size() / 2);
    for (std::size_t i = 0; i < frame.len; ++i) {
        if (!number(hex.substr(i * 2, 2), std::span(frame.data)[i], kHex)) {
            return false;
        }
    }
    return true;
}

std::vector<std::string> split(std::string_view list) {
    std::vector<std::string> out;
    while (!list.empty()) {
        const std::size_t comma = list.find(',');
        if (comma != 0) {
            out.emplace_back(list.substr(0, comma));
        }
        if (comma == std::string_view::npos) {
            break;
        }
        list.remove_prefix(comma + 1);
    }
    return out;
}

}  // namespace

ParsedLine parse_log_line(std::string_view line) {
    ParsedLine parsed;
    if (line.empty() || line.front() == '#') {
        parsed.kind = LineKind::marker;
        return parsed;
    }
    // (TIME) INTERFACE ID#DATA
    const std::size_t close = line.find(") ");
    if (line.front() != '(' || close == std::string_view::npos ||
        !parse_time(line.substr(1, close - 1), parsed.frame.t_us)) {
        return parsed;
    }
    std::string_view rest = line.substr(close + 2);
    const std::size_t space = rest.find(' ');
    if (space == 0 || space == std::string_view::npos) {
        return parsed;
    }
    parsed.frame.interface = std::string(rest.substr(0, space));
    rest = rest.substr(space + 1);
    const std::size_t hash = rest.find('#');
    if (hash == std::string_view::npos) {
        return parsed;
    }
    const std::string_view id_text = rest.substr(0, hash);
    std::string_view data = rest.substr(hash + 1);
    std::uint32_t id = 0;
    if (!number(id_text, id, kHex)) {
        return parsed;
    }
    if (id_text.size() == kStandardIdDigits) {
        if (id > CAN_SFF_MASK) {
            return parsed;
        }
    } else if ((id & CAN_ERR_FLAG) != 0) {
        parsed.kind = LineKind::error_frame;
        return parsed;
    } else if (id > CAN_EFF_MASK) {
        return parsed;
    } else {
        id |= CAN_EFF_FLAG;
    }
    if (!data.empty() && data.front() == 'R') {
        id |= CAN_RTR_FLAG;
        data.remove_prefix(1);
        std::uint8_t len = 0;
        if (data.size() > 1 ||
            (!data.empty() && (!number(data, len, kHex) || len > CAN_MAX_DLEN))) {
            return parsed;
        }
        parsed.frame.len = len;
    } else if (!parse_data(data, parsed.frame)) {
        return parsed;
    }
    parsed.frame.id = id;
    parsed.kind = LineKind::frame;
    return parsed;
}

std::vector<std::string> file_marker_interfaces(std::string_view line) {
    if (line.empty() || line.front() != '#' || line.find(kFileMarker) == std::string_view::npos) {
        return {};
    }
    for (const std::string_view key :
         {std::string_view(" interfaces="), std::string_view(" interface=")}) {
        const std::size_t at = line.find(key);
        if (at != std::string_view::npos) {
            std::string_view value = line.substr(at + key.size());
            value = value.substr(0, value.find(' '));
            return split(value);
        }
    }
    return {};
}

std::int64_t replay_offset_ns(std::int64_t first_us, std::int64_t t_us, double speed) {
    const auto offset_us = static_cast<double>(std::max<std::int64_t>(0, t_us - first_us));
    return std::llround(offset_us * static_cast<double>(kNsPerUs) / speed);
}

ReplayMapping::ReplayMapping(std::vector<ReplayMap> map, std::vector<std::string> ports)
    : map_(std::move(map)), ports_(std::move(ports)), fixed_(!map_.empty()) {}

void ReplayMapping::learn(const std::vector<std::string>& recorded) {
    for (const auto& name : recorded) {
        port_of(name);
    }
}

std::optional<std::string> ReplayMapping::port_of(const std::string& recorded) {
    const auto it = std::find_if(map_.begin(), map_.end(),
                                 [&recorded](const ReplayMap& m) { return m.from == recorded; });
    if (it != map_.end()) {
        return it->to;
    }
    if (fixed_ || map_.size() >= ports_.size()) {
        return std::nullopt;
    }
    map_.push_back({.from = recorded, .to = ports_[map_.size()]});
    return map_.back().to;
}

LineReader::LineReader(const std::filesystem::path& asked) {
    // The logger compresses a closed file at its own pace: NAME.dump may have
    // become NAME.dump.zst since it was named.
    std::filesystem::path file = asked;
    if (!std::filesystem::exists(file)) {
        file += std::string(kZstExtension);
    }
    const std::string name = file.filename().string();
    if (name.ends_with(kZstExtension)) {
        zstd_ = std::make_unique<ZstdReader>(open_for_reading(file), file);
        size_ = zstd_->size();
    } else {
        plain_.open(file, std::ios::binary);
        if (!plain_) {
            throw std::system_error(errno, std::generic_category(), file.string());
        }
        size_ = std::filesystem::file_size(file);
    }
}

LineReader::~LineReader() = default;

bool LineReader::fill() {
    if (eof_) {
        return false;
    }
    buffer_.erase(0, pos_);
    pos_ = 0;
    const std::size_t old = buffer_.size();
    buffer_.resize(old + kChunk);
    std::size_t got = 0;
    if (zstd_) {
        got = zstd_->read_at(offset_, std::as_writable_bytes(std::span(buffer_).subspan(old)));
    } else {
        plain_.read(&buffer_[old], static_cast<std::streamsize>(kChunk));
        got = static_cast<std::size_t>(plain_.gcount());
    }
    buffer_.resize(old + got);
    offset_ += got;
    eof_ = got == 0;
    return got > 0;
}

bool LineReader::next(std::string& line) {
    for (;;) {
        const std::size_t end = buffer_.find('\n', pos_);
        if (end != std::string::npos) {
            line.assign(buffer_, pos_, end - pos_);
            pos_ = end + 1;
            return true;
        }
        if (!fill()) {
            if (pos_ < buffer_.size()) {  // a last line without its newline
                line.assign(buffer_, pos_);
                pos_ = buffer_.size();
                return true;
            }
            return false;
        }
    }
}

double LineReader::progress() const {
    if (size_ == 0) {
        return 1;
    }
    const std::uint64_t done = offset_ - (buffer_.size() - pos_);
    return std::min(1.0, static_cast<double>(done) / static_cast<double>(size_));
}

}  // namespace canlog
