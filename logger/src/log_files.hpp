// Names of the files in the log directory (the raw extension is a setting,
// storage.raw_extension; "dump" here):
//
//   20261127T153000_0012_001.dump             being written, or closed and not yet compressed
//   20261127T153000_0012_001.dump.zst         compressed
//   20261127T153000_0012_001.dump.zst.sha256  its digest, as sha256sum prints it
//
// Session and part order the files; the time in the name is that of the
// Pi's clock, which may have been wrong.
#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <regex>
#include <string>
#include <string_view>

namespace canlog {

inline constexpr std::string_view kZstSuffix = ".zst";
inline constexpr std::string_view kDigestSuffix = ".sha256";
inline constexpr std::string_view kTemporarySuffix = ".tmp";

enum class LogFileKind : std::uint8_t { log, zst, digest };

struct LogFileName {
    std::uint32_t session = 0;
    std::uint32_t part = 0;
    LogFileKind kind = LogFileKind::log;
    std::string base;  // the name of the raw file
};

// Order of recording: session, then part; the kind does not count.
[[nodiscard]] inline std::strong_ordering operator<=>(const LogFileName& a, const LogFileName& b) {
    if (const auto c = a.session <=> b.session; c != 0) {
        return c;
    }
    return a.part <=> b.part;
}
[[nodiscard]] inline bool operator==(const LogFileName& a, const LogFileName& b) {
    return (a <=> b) == 0;
}

// The one place that knows how log files are named.
class LogNaming {
public:
    // `extension`: letters and digits (the settings check it), without the dot.
    explicit LogNaming(const std::string& extension);

    // "20261127T153000_0012_001.dump".
    [[nodiscard]] std::string raw_name(const std::string& utc_stamp, std::uint32_t session,
                                       std::uint32_t part) const;
    // Nothing for a name of anything else.
    [[nodiscard]] std::optional<LogFileName> parse(std::string_view name) const;

private:
    std::string extension_;
    std::regex pattern_;
};

}  // namespace canlog
