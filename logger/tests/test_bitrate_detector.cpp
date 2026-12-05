// Bitrate detection against a port that only remembers what was asked of it.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "bitrate_detector.hpp"
#include "clock.hpp"

#include <cstdint>
#include <vector>

namespace {

using canlog::BitrateDetector;
using canlog::CanMode;
using canlog::kNsPerMs;

class FakeLink final : public canlog::CanLink {
public:
    void start(std::uint32_t bitrate, CanMode mode) override {
        if (fail_on != 0 && bitrate == fail_on) {
            throw canlog::CanLinkError("no such bitrate");
        }
        started.push_back(bitrate);
        all_listen_only = all_listen_only && mode == CanMode::ListenOnly;
    }
    void start_transmitter(std::uint32_t /*bitrate*/, std::uint32_t /*restart_ms*/,
                           std::uint32_t /*tx_queue_len*/) override {
        all_listen_only = false;
    }
    void stop() override {}
    [[nodiscard]] canlog::CanState state() const override {
        return canlog::CanState::error_active;
    }
    [[nodiscard]] canlog::PortSetting setting() const override {
        return {.up = !started.empty(), .mode = CanMode::ListenOnly};
    }
    [[nodiscard]] std::uint64_t rx_overruns() const override {
        return 0;
    }

    std::vector<std::uint32_t> started;
    bool all_listen_only = true;
    std::uint32_t fail_on = 0;
};

const BitrateDetector::Settings kSettings{{250000, 500000}, 1000, 10};
const canlog::CanRecord kFrame{0, 0x98FEF100U, 8, {}};

void feed(BitrateDetector& detector, int frames, std::int64_t at_ms) {
    for (int i = 0; i < frames; ++i) {
        detector.on_frame(kFrame, at_ms * kNsPerMs);
    }
}

}  // namespace

TEST_CASE("the port starts listen-only on the first bitrate") {
    FakeLink link;
    const BitrateDetector detector(kSettings, link);
    CHECK(link.started == std::vector<std::uint32_t>{250000});
    CHECK(link.all_listen_only);
    CHECK(detector.bitrate() == 0);
}

TEST_CASE("enough frames in a row settle the bitrate") {
    FakeLink link;
    BitrateDetector detector(kSettings, link);
    detector.on_tick(0);
    feed(detector, 9, 10);
    CHECK(detector.bitrate() == 0);
    feed(detector, 1, 11);
    CHECK(detector.bitrate() == 250000);
    // Found: nothing restarts the port any more.
    detector.on_tick(5000 * kNsPerMs);
    CHECK(link.started.size() == 1);
}

TEST_CASE("a window without frames moves to the other bitrate, and back") {
    FakeLink link;
    BitrateDetector detector(kSettings, link);
    detector.on_tick(0);
    detector.on_tick(999 * kNsPerMs);
    CHECK(link.started.size() == 1);
    detector.on_tick(1000 * kNsPerMs);
    CHECK(link.started == std::vector<std::uint32_t>{250000, 500000});
    feed(detector, 10, 1100);
    CHECK(detector.bitrate() == 500000);
}

TEST_CASE("two detectors at once: each port finds its own bitrate") {
    FakeLink a;
    FakeLink b;
    BitrateDetector on_a(kSettings, a);
    BitrateDetector on_b(kSettings, b);
    on_a.on_tick(0);
    on_b.on_tick(0);
    on_b.on_tick(1000 * kNsPerMs);  // bus B: nothing at 250 kbit/s, on to 500
    feed(on_a, 10, 1000);
    feed(on_b, 10, 1100);
    CHECK(on_a.bitrate() == 250000);
    CHECK(on_b.bitrate() == 500000);
    CHECK(a.started == std::vector<std::uint32_t>{250000});
}

TEST_CASE("a silent bus does not hold up another one") {
    FakeLink silent;
    FakeLink busy;
    BitrateDetector on_silent(kSettings, silent);
    BitrateDetector on_busy(kSettings, busy);
    for (std::int64_t ms = 0; ms <= 3000; ms += 10) {
        on_silent.on_tick(ms * kNsPerMs);
        on_busy.on_tick(ms * kNsPerMs);
        if (ms == 50) {
            feed(on_busy, 10, ms);
        }
    }
    CHECK(on_busy.bitrate() == 250000);
    CHECK(on_silent.bitrate() == 0);
    CHECK(silent.started.size() == 4);
}

TEST_CASE("more than two bitrates are tried in turn") {
    FakeLink link;
    BitrateDetector detector({{125000, 250000, 500000}, 1000, 10}, link);
    for (std::int64_t ms = 0; ms <= 3000; ms += 10) {
        detector.on_tick(ms * kNsPerMs);
    }
    CHECK(link.started == std::vector<std::uint32_t>{125000, 250000, 500000, 125000});
}

TEST_CASE("a silent bus keeps the cycle going, always listen-only") {
    FakeLink link;
    BitrateDetector detector(kSettings, link);
    for (std::int64_t ms = 0; ms <= 4000; ms += 10) {
        detector.on_tick(ms * kNsPerMs);
    }
    CHECK(link.started == std::vector<std::uint32_t>{250000, 500000, 250000, 500000, 250000});
    CHECK(link.all_listen_only);
    CHECK(detector.bitrate() == 0);
}

TEST_CASE("a bus error breaks the run of frames") {
    FakeLink link;
    BitrateDetector detector(kSettings, link);
    detector.on_tick(0);
    feed(detector, 9, 10);
    detector.on_bus_error();
    feed(detector, 9, 20);
    CHECK(detector.bitrate() == 0);
    feed(detector, 1, 30);
    CHECK(detector.bitrate() == 250000);
}

TEST_CASE("frames keep the port on the bitrate while the run is too short") {
    FakeLink link;
    BitrateDetector detector({{250000, 500000}, 1000, 200}, link);
    detector.on_tick(0);
    feed(detector, 50, 500);
    detector.on_tick(1000 * kNsPerMs);  // frames in the window: no switch
    CHECK(link.started.size() == 1);
    detector.on_tick(2000 * kNsPerMs);  // an empty window: switch
    CHECK(link.started.size() == 2);
}

TEST_CASE("a single bitrate is taken without detection") {
    FakeLink link;
    const BitrateDetector detector({{500000}, 1000, 10}, link);
    CHECK(link.started == std::vector<std::uint32_t>{500000});
    CHECK(link.all_listen_only);
    CHECK(detector.bitrate() == 500000);
}

TEST_CASE("a port that cannot be started is an error, at start and on a switch") {
    {
        FakeLink link;
        link.fail_on = 250000;
        CHECK_THROWS_AS(BitrateDetector(kSettings, link), canlog::CanLinkError);
    }
    FakeLink link;
    link.fail_on = 500000;
    BitrateDetector detector(kSettings, link);  // and the failed one above left no trace
    detector.on_tick(0);
    CHECK_THROWS_AS(detector.on_tick(1000 * kNsPerMs), canlog::CanLinkError);
}
