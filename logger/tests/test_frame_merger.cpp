// Frames of two ports merged into one stream in time order.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "frame_merger.hpp"

#include <cstdint>
#include <vector>

namespace {

using canlog::CanRecord;
using canlog::FrameMerger;

CanRecord frame(std::int64_t t, std::uint8_t port) {
    CanRecord r;
    r.t_ns = t;
    r.id = 0x18FEF100U + port;
    r.len = 8;
    r.port = port;
    return r;
}

std::vector<std::int64_t> times(const std::vector<CanRecord>& frames) {
    std::vector<std::int64_t> t;
    t.reserve(frames.size());
    for (const auto& f : frames) {
        t.push_back(f.t_ns);
    }
    return t;
}

}  // namespace

TEST_CASE("two ports interleave by time") {
    FrameMerger merger;
    const std::vector<CanRecord> a{frame(10, 0), frame(30, 0), frame(50, 0)};
    const std::vector<CanRecord> b{frame(20, 1), frame(40, 1)};
    merger.add(a, true);
    merger.add(b, true);
    std::vector<CanRecord> out;
    merger.take(100, out);
    CHECK(times(out) == std::vector<std::int64_t>{10, 20, 30, 40, 50});
    CHECK(out[1].port == 1);
    CHECK(merger.held() == 0);
}

TEST_CASE("frames after the cutoff wait for the next turn") {
    FrameMerger merger;
    const std::vector<CanRecord> a{frame(10, 0), frame(60, 0)};
    merger.add(a, true);
    std::vector<CanRecord> out;
    merger.take(50, out);
    CHECK(times(out) == std::vector<std::int64_t>{10});
    // Next turn: port B delivers a frame older than the held one.
    const std::vector<CanRecord> b{frame(55, 1)};
    merger.add(b, true);
    merger.take(100, out);
    CHECK(times(out) == std::vector<std::int64_t>{55, 60});
}

TEST_CASE("a socket read only up to its batch lowers the cutoff to its last frame") {
    FrameMerger merger;
    const std::vector<CanRecord> a{frame(10, 0), frame(20, 0)};  // more may wait in the socket
    const std::vector<CanRecord> b{frame(15, 1), frame(25, 1)};
    merger.add(a, false);
    merger.add(b, true);
    std::vector<CanRecord> out;
    merger.take(100, out);
    CHECK(times(out) == std::vector<std::int64_t>{10, 15, 20});
    // The limit holds for one turn only.
    merger.take(100, out);
    CHECK(times(out) == std::vector<std::int64_t>{25});
}

TEST_CASE("equal times keep the order in which they were added; flush gives the rest") {
    FrameMerger merger;
    const std::vector<CanRecord> a{frame(10, 0)};
    const std::vector<CanRecord> b{frame(10, 1), frame(500, 1)};
    merger.add(a, true);
    merger.add(b, true);
    std::vector<CanRecord> out;
    merger.take(10, out);
    REQUIRE(out.size() == 2);
    CHECK(out[0].port == 0);
    CHECK(out[1].port == 1);
    merger.flush(out);
    CHECK(times(out) == std::vector<std::int64_t>{500});
}
