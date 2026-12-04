// The text of the log: frame lines must be exactly what `candump -l` writes.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "log_format.hpp"

#include "clock.hpp"

#include <linux/can.h>
#include <linux/can/error.h>

#include <cstdint>
#include <string>

namespace {

using canlog::CanRecord;

std::string line(const CanRecord& record) {
    std::string out;
    canlog::append_frame_line(out, "hat0", record);
    return out;
}

constexpr std::int64_t kTime = 1'795'793'400'123'456'789;

}  // namespace

TEST_CASE("extended frame") {
    const CanRecord record{
        kTime, 0x18FEE500U | CAN_EFF_FLAG, 8, {0x81, 0xC4, 0x03, 0x00, 0xFF, 0xFF, 0xFF, 0xFF}};
    CHECK(line(record) == "(1795793400.123456) hat0 18FEE500#81C40300FFFFFFFF\n");
}

TEST_CASE("an extended identifier that fits 11 bits keeps 8 digits") {
    const CanRecord record{kTime, 0x123U | CAN_EFF_FLAG, 1, {0xAB}};
    CHECK(line(record) == "(1795793400.123456) hat0 00000123#AB\n");
}

TEST_CASE("standard frame, short and empty") {
    CHECK(line({kTime, 0x7DF, 3, {0x02, 0x01, 0x0C}}) == "(1795793400.123456) hat0 7DF#02010C\n");
    CHECK(line({kTime, 0x001, 0, {}}) == "(1795793400.123456) hat0 001#\n");
}

TEST_CASE("remote frames") {
    CHECK(line({kTime, 0x123U | CAN_RTR_FLAG, 0, {}}) == "(1795793400.123456) hat0 123#R\n");
    CHECK(line({kTime, 0x18FEE500U | CAN_EFF_FLAG | CAN_RTR_FLAG, 8, {}}) ==
          "(1795793400.123456) hat0 18FEE500#R8\n");
}

TEST_CASE("error frame keeps its flag and class bits") {
    const CanRecord record{kTime, CAN_ERR_FLAG | CAN_ERR_CRTL, 8, {0x00, CAN_ERR_CRTL_RX_OVERFLOW}};
    CHECK(line(record) == "(1795793400.123456) hat0 20000004#0001000000000000\n");
}

TEST_CASE("time: padded seconds, microseconds cut, not rounded") {
    CHECK(line({999'999'999, 0x1, 0, {}}) == "(0000000000.999999) hat0 001#\n");
    CHECK(line({5 * canlog::kNsPerSecond + 1'000, 0x1, 0, {}}) ==
          "(0000000005.000001) hat0 001#\n");
}

TEST_CASE("a length beyond 8 is cut to the data there is") {
    const CanRecord record{kTime, 0x1, 15, {1, 2, 3, 4, 5, 6, 7, 8}};
    CHECK(line(record) == "(1795793400.123456) hat0 001#0102030405060708\n");
}

TEST_CASE("marker line is a comment for readers of candump logs") {
    std::string out;
    canlog::append_marker_line(out, kTime, "bitrate bps=250000");
    CHECK(out == "# (1795793400.123456) canlog bitrate bps=250000\n");
    CHECK(out.front() != '(');
}

TEST_CASE("lines are appended") {
    std::string out = "x\n";
    canlog::append_frame_line(out, "can9", {kTime, 0x1, 0, {}});
    canlog::append_marker_line(out, kTime, "stop reason=request");
    CHECK(out ==
          "x\n(1795793400.123456) can9 001#\n# (1795793400.123456) canlog stop reason=request\n");
}
