#include "log_files.hpp"

#include <string>

namespace canlog {
namespace {

// At most nine digits (the pattern): fits.
std::uint32_t to_number(const std::string& text) {
    return static_cast<std::uint32_t>(std::stoul(text));
}

constexpr std::size_t kSessionWidth = 4;
constexpr std::size_t kPartWidth = 3;

std::string padded(std::uint32_t value, std::size_t width) {
    std::string text = std::to_string(value);
    if (text.size() < width) {
        text.insert(0, width - text.size(), '0');
    }
    return text;
}

}  // namespace

LogNaming::LogNaming(const std::string& extension)
    : extension_(extension),
      pattern_(R"((\d{8}T\d{6}_(\d{1,9})_(\d{1,9})\.)" + extension + R"()(\.zst(\.sha256)?)?)") {}

std::string LogNaming::raw_name(const std::string& utc_stamp, std::uint32_t session,
                                std::uint32_t part) const {
    return utc_stamp + "_" + padded(session, kSessionWidth) + "_" + padded(part, kPartWidth) + "." +
           extension_;
}

std::optional<LogFileName> LogNaming::parse(std::string_view name) const {
    std::match_results<std::string_view::const_iterator> match;
    if (!std::regex_match(name.begin(), name.end(), match, pattern_)) {
        return std::nullopt;
    }
    LogFileName file;
    file.base = match[1].str();
    file.session = to_number(match[2].str());
    file.part = to_number(match[3].str());
    if (match[5].matched) {
        file.kind = LogFileKind::digest;
    } else if (match[4].matched) {
        file.kind = LogFileKind::zst;
    }
    return file;
}

}  // namespace canlog
