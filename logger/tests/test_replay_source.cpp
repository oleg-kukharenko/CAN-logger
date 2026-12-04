// Reading a recording for replay: lines, the file marker, timing, mapping,
// plain and compressed files.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "replay_source.hpp"
#include "support/process.hpp"
#include "zstd_file.hpp"

#include <linux/can.h>

#include <atomic>
#include <fstream>
#include <string>
#include <vector>

namespace {

using canlog::LineKind;
using canlog::parse_log_line;
using canlog::ReplayMap;
using canlog::ReplayMapping;

}  // namespace

TEST_CASE("frame lines: extended, standard, remote, empty data") {
    auto p = parse_log_line("(1795793400.123456) hat0 18FEF100#0102030405060708");
    REQUIRE(p.kind == LineKind::frame);
    CHECK(p.frame.t_us == 1795793400123456);
    CHECK(p.frame.interface == "hat0");
    CHECK(p.frame.id == (0x18FEF100U | CAN_EFF_FLAG));
    CHECK(p.frame.len == 8);
    CHECK(p.frame.data[7] == 8);

    p = parse_log_line("(1795793400.000001) hat1 7DF#0201");
    REQUIRE(p.kind == LineKind::frame);
    CHECK(p.frame.id == 0x7DFU);
    CHECK(p.frame.len == 2);

    p = parse_log_line("(1795793400.000001) hat1 123#R4");
    REQUIRE(p.kind == LineKind::frame);
    CHECK(p.frame.id == (0x123U | CAN_RTR_FLAG));
    CHECK(p.frame.len == 4);

    p = parse_log_line("(1795793400.000001) hat1 00000123#");
    REQUIRE(p.kind == LineKind::frame);
    CHECK(p.frame.id == (0x123U | CAN_EFF_FLAG));
    CHECK(p.frame.len == 0);
}

TEST_CASE("markers, error frames and broken lines are not sent") {
    CHECK(parse_log_line("# (1795793400.000000) canlog start").kind == LineKind::marker);
    CHECK(parse_log_line("").kind == LineKind::marker);
    CHECK(parse_log_line("(1795793400.000000) hat0 20000004#0000000000000000").kind ==
          LineKind::error_frame);
    for (const char* bad :
         {"(1795793400.000000) hat0", "(1795793400.0) hat0 123#00", "1795793400.000000 hat0 123#00",
          "(1795793400.000000) hat0 800#00", "(1795793400.000000) hat0 123#0", "(x) hat0 123#00",
          "(1795793400.000000) hat0 123#000102030405060708", "(1795793400.000000) hat0 123#R9"}) {
        INFO(bad);
        CHECK(parse_log_line(bad).kind == LineKind::malformed);
    }
}

TEST_CASE("the file marker names the recorded interfaces, old and new form") {
    CHECK(canlog::file_marker_interfaces(
              "# (1.000000) canlog file session=3 part=1 interfaces=hat0,hat1 version=0.1.0") ==
          std::vector<std::string>{"hat0", "hat1"});
    CHECK(canlog::file_marker_interfaces(
              "# (1.000000) canlog file session=3 part=1 interface=hat0 version=0.1.0") ==
          std::vector<std::string>{"hat0"});
    CHECK(canlog::file_marker_interfaces("# (1.000000) canlog start").empty());
    CHECK(canlog::file_marker_interfaces("(1.000000) hat0 123#00").empty());
}

TEST_CASE("timing: the offset from the first frame, divided by the speed") {
    CHECK(canlog::replay_offset_ns(1'000'000, 1'000'000, 1) == 0);
    CHECK(canlog::replay_offset_ns(1'000'000, 1'020'000, 1) == 20'000'000);
    CHECK(canlog::replay_offset_ns(1'000'000, 1'020'000, 2) == 10'000'000);
    CHECK(canlog::replay_offset_ns(1'000'000, 1'020'000, 0.5) == 40'000'000);
    // A frame stamped earlier than the first (clock set back) is due at once.
    CHECK(canlog::replay_offset_ns(1'000'000, 900'000, 1) == 0);
}

TEST_CASE("mapping: by order of the file marker, then of appearance, while ports last") {
    ReplayMapping mapping({}, {"hat1", "hat0"});
    mapping.learn({"hat0"});
    CHECK(mapping.port_of("hat0") == "hat1");
    CHECK(mapping.port_of("can9") == "hat0");
    CHECK_FALSE(mapping.port_of("can8").has_value());
    CHECK(mapping.map().size() == 2);
}

TEST_CASE("mapping: an explicit map plays only what it names") {
    ReplayMapping mapping({ReplayMap{.from = "hat1", .to = "hat0"}}, {"hat0", "hat1"});
    mapping.learn({"hat0", "hat1"});
    CHECK(mapping.port_of("hat1") == "hat0");
    CHECK_FALSE(mapping.port_of("hat0").has_value());
}

TEST_CASE("lines of a plain and of a compressed file, with progress") {
    const support::TempDir dir("canlog_replay_src_");
    const auto plain = dir.path() / "a.dump";
    std::string text;
    for (int n = 0; n < 5000; ++n) {
        text += "(1795793400." + std::string(6 - std::to_string(n).size(), '0') +
                std::to_string(n) + ") hat0 18FEF100#0102030405060708\n";
    }
    text += "# (1795793401.000000) canlog stop reason=request";  // no newline at the end
    std::ofstream(plain) << text;
    const std::atomic<bool> cancel{false};
    REQUIRE(canlog::compress_file(plain, dir.path() / "a.dump.zst", 3, cancel));

    for (const char* name : {"a.dump", "a.dump.zst"}) {
        INFO(name);
        canlog::LineReader reader(dir.path() / name);
        CHECK(reader.progress() == 0.0);
        std::string line;
        int lines = 0;
        std::string last;
        while (reader.next(line)) {
            ++lines;
            last = line;
            if (lines == 2500) {
                CHECK(reader.progress() > 0.3);
                CHECK(reader.progress() < 0.7);
            }
        }
        CHECK(lines == 5001);
        CHECK(last == "# (1795793401.000000) canlog stop reason=request");
        CHECK(reader.progress() == 1.0);
    }
}
