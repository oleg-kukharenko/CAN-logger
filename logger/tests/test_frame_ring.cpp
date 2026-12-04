#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "frame_ring.hpp"
#include "pgn_set.hpp"

#include <linux/can.h>

#include <cstdint>
#include <vector>

namespace {

std::vector<canlog::CanRecord> frames(std::uint32_t first, std::uint32_t count) {
    std::vector<canlog::CanRecord> result(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        result[i].id = first + i;
    }
    return result;
}

}  // namespace

TEST_CASE("a reader gets every frame once, in order, page by page") {
    canlog::FrameRing ring(100);
    ring.push(frames(1, 10));
    auto page = ring.after(0, 4);  // a new reader: the newest four
    REQUIRE(page.frames.size() == 4);
    CHECK(page.frames.front().id == 7);
    CHECK(page.next == 10);
    CHECK(page.dropped == 0);
    CHECK(ring.after(page.next, 4).frames.empty());

    ring.push(frames(11, 6));
    page = ring.after(10, 4);
    REQUIRE(page.frames.size() == 4);
    CHECK(page.frames.front().id == 11);
    CHECK(page.next == 14);
    page = ring.after(page.next, 4);
    REQUIRE(page.frames.size() == 2);
    CHECK(page.frames.back().id == 16);
    CHECK(page.next == 16);
}

TEST_CASE("a slow reader is told how many frames it missed") {
    canlog::FrameRing ring(5);
    ring.push(frames(1, 3));
    const auto first = ring.after(0, 10);
    CHECK(first.next == 3);
    ring.push(frames(4, 10));  // the ring keeps 9..13
    const auto page = ring.after(first.next, 10);
    CHECK(page.dropped == 5);  // 4..8
    REQUIRE(page.frames.size() == 5);
    CHECK(page.frames.front().id == 9);
    CHECK(page.next == 13);
}

TEST_CASE("an empty ring, and a number from before a restart") {
    canlog::FrameRing ring(5);
    CHECK(ring.after(0, 10).frames.empty());
    CHECK(ring.after(0, 10).next == 0);
    ring.push(frames(1, 2));
    const auto page = ring.after(1000, 10);
    CHECK(page.frames.size() == 2);
    CHECK(page.next == 2);
}

TEST_CASE("PGNs: PDU1 without the destination, PDU2 whole; only extended data frames") {
    CHECK(canlog::PgnSet::pgn_of(0x18EA00F9) == 59904);  // request, to 0x00
    CHECK(canlog::PgnSet::pgn_of(0x18EAFFF9) == 59904);
    CHECK(canlog::PgnSet::pgn_of(0x0CF00400) == 61444);  // EEC1
    CHECK(canlog::PgnSet::pgn_of(0x18FEE500) == 65253);  // HOURS
    const auto set = canlog::PgnSet::load(CANLOG_J1939_DATABASE);
    CHECK(set.size() > 10);
    CHECK(set.recognizes(0x18FEE500U | CAN_EFF_FLAG));
    CHECK(set.recognizes(0x0CF00400U | CAN_EFF_FLAG));
    CHECK_FALSE(set.recognizes(0x18FF00F0U | CAN_EFF_FLAG));  // proprietary test frame
    CHECK_FALSE(set.recognizes(0x18FEE500U));                 // no EFF flag
    CHECK_FALSE(set.recognizes(0x18FEE500U | CAN_EFF_FLAG | CAN_RTR_FLAG));
    CHECK_THROWS(canlog::PgnSet::load("/nonexistent/j1939.yaml"));
}
