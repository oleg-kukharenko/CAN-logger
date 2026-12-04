#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "log_files.hpp"

#include <optional>
#include <string_view>

namespace {

using canlog::LogFileKind;

// The parser of the settings' extension.
const canlog::LogNaming kNaming("dump");

std::optional<canlog::LogFileName> parse_log_file_name(std::string_view name) {
    return kNaming.parse(name);
}

}  // namespace

TEST_CASE("the three kinds of names") {
    const auto log = parse_log_file_name("20261127T153000_0012_003.dump");
    REQUIRE(log);
    CHECK(log->session == 12);
    CHECK(log->part == 3);
    CHECK(log->kind == LogFileKind::log);
    CHECK(log->base == "20261127T153000_0012_003.dump");

    const auto zst = parse_log_file_name("20261127T153000_0012_003.dump.zst");
    REQUIRE(zst);
    CHECK(zst->kind == LogFileKind::zst);
    CHECK(zst->base == "20261127T153000_0012_003.dump");

    const auto digest = parse_log_file_name("20261127T153000_0012_003.dump.zst.sha256");
    REQUIRE(digest);
    CHECK(digest->kind == LogFileKind::digest);
    CHECK(digest->base == "20261127T153000_0012_003.dump");
}

TEST_CASE("anything else is not a log file") {
    for (const char* name : {"", "notes.txt", "20261127T153000_0012_003.dump.tmp",
                             "20261127T153000_0012_003.dump.zst.tmp", "20261127T153000_0012.dump",
                             "2026112T153000_0012_003.dump", "x20261127T153000_0012_003.dump",
                             "20261127T153000_0012_003.dump.gz"}) {
        CHECK_MESSAGE(!parse_log_file_name(name), name);
    }
}

TEST_CASE("session and part order the files, not the clock") {
    const auto early_clock = *parse_log_file_name("20200101T000000_0002_001.dump");
    const auto late_clock = *parse_log_file_name("20261127T153000_0001_009.dump");
    const auto next_part = *parse_log_file_name("20200101T000000_0002_002.dump.zst");
    CHECK(late_clock < early_clock);
    CHECK(early_clock < next_part);
    CHECK(*parse_log_file_name("20990101T000000_0002_001.dump.zst") == early_clock);
}

TEST_CASE("names are made with the extension of the settings; another extension is not ours") {
    CHECK(kNaming.raw_name("20261127T153000", 12, 3) == "20261127T153000_0012_003.dump");
    CHECK(kNaming.raw_name("20261127T153000", 12345, 1000) == "20261127T153000_12345_1000.dump");
    CHECK_FALSE(kNaming.parse("20261127T153000_0012_003.log"));
    CHECK(canlog::LogNaming("raw").parse("20261127T153000_0012_003.raw.zst"));
}
