// The Requester on a virtual CAN bus against the bench ECU (ecu-sim), with
// the requests of the repository's settings: every request outcome that a
// virtual bus can produce, the markers, and what the logger puts on the bus.
//
// The interface comes from the environment (CANLOG_TEST_CAN_IF); the CI gate
// creates it. Labelled "vcan" in CTest.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "canlog/config.hpp"
#include "log_queue.hpp"
#include "requester.hpp"
#include "support/can_bus.hpp"
#include "support/emulator.hpp"
#include "support/emulator_values.hpp"
#include "support/process.hpp"
#include "sys/can_link.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace {

using canlog::Requester;
using canlog::RequestOutcome;
using canlog::RequestResult;
using std::chrono::milliseconds;
using support::Bus;
using support::Frame;

constexpr std::uint32_t kBitrate = 250000;
constexpr std::uint8_t kEcu = 0x00;
constexpr std::uint8_t kEveryone = 0xFF;
constexpr std::uint32_t kPgnUnknown = 65262;  // ecu-sim answers NACK
constexpr std::uint32_t kPgnRequest = 0xEA00;
constexpr std::uint32_t kPgnTransportControl = 0xEC00;

// What the bench ECU answers: the values of config/emulator.yaml.
const support::EmulatorValues kValues = support::emulator_values();

const support::Emulator& emulator() {
    static const support::Emulator instance;
    return instance;
}

// One Requester with what it needs around it.
class Stand {
public:
    explicit Stand(canlog::RequestsConfig requests = defaults())
        : requests_(std::move(requests)),
          link_(canlog::make_can_link(emulator().interface())),
          requester_(std::make_unique<Requester>(
              Requester::Settings{requests_, emulator().interface(), milliseconds(10)}, *link_,
              queue_, [this] { return bitrate_.load(); })) {}

    static canlog::RequestsConfig defaults() {
        return canlog::Config::load(CANLOG_DEFAULT_CONFIG).requests;
    }

    Requester& requester() {
        return *requester_;
    }
    void forget_bitrate() {
        bitrate_ = 0;
    }
    void destroy_requester() {
        requester_.reset();
    }

    // Submits and waits for the outcome.
    RequestResult run(const std::string& kind, std::optional<std::uint8_t> destination = {}) {
        const auto ticket = requester_->submit(kind, destination);
        REQUIRE(ticket.accepted);
        RequestResult result;
        REQUIRE(support::wait_until(milliseconds(8000), [&] {
            result = requester_->result(ticket.id).value();
            return result.outcome != RequestOutcome::pending;
        }));
        return result;
    }

    // The markers pushed so far.
    std::vector<std::string> markers() {
        canlog::LogQueue::Batch batch;
        queue_.pop(batch, milliseconds(200));
        std::vector<std::string> texts;
        texts.reserve(batch.items.size());
        for (const auto& item : batch.items) {
            texts.push_back(std::get<canlog::Marker>(item).text);
        }
        return texts;
    }

private:
    canlog::RequestsConfig requests_;
    canlog::LogQueue queue_{16};
    std::unique_ptr<canlog::CanLink> link_;
    std::atomic<std::uint32_t> bitrate_{kBitrate};
    std::unique_ptr<Requester> requester_;
};

// Frames the logger (source 0xF9 of the settings) put on the bus.
std::vector<Frame> from_logger(const std::vector<Frame>& frames) {
    const std::uint8_t logger = Stand::defaults().source_address;
    std::vector<Frame> own;
    std::copy_if(frames.begin(), frames.end(), std::back_inserter(own),
                 [logger](const Frame& f) { return (f.id & 0xFFU) == logger; });
    return own;
}

std::uint32_t pgn_of(const Frame& frame) {
    return (frame.id >> 8U) & 0xFF00U;  // PDU1: the destination is not part of the PGN
}

canlog::RequestKind kind_of(const std::string& name, const std::vector<std::uint32_t>& pgns) {
    canlog::RequestKind kind;
    kind.name = name;
    for (const std::uint32_t pgn : pgns) {
        canlog::RequestPgn how;
        how.pgn = pgn;
        how.kind = canlog::ValueKind::number;
        how.bytes = 4;
        how.scale_units = 5;
        how.scale_decimals = 2;
        how.unit = "h";
        kind.pgns.push_back(how);
    }
    return kind;
}

void ecu(const std::string& command) {
    emulator().ecu_command(command);
    std::this_thread::sleep_for(milliseconds(100));
}

}  // namespace

TEST_CASE("engine hours: one request frame, one answer, markers in the log") {
    const Bus bus(emulator().interface());
    Stand stand;
    const RequestResult result = stand.run("hours");
    CHECK(result.outcome == RequestOutcome::ok);
    CHECK(result.kind == "hours");
    CHECK(result.destination == kEcu);
    CHECK(result.pgn == 65253);
    CHECK(result.value.available);
    CHECK(result.value.text == kValues.hours_text());
    CHECK(result.value.unit == "h");
    CHECK(result.frames_sent == 1);
    CHECK(result.duration_ms < 500);
    CHECK(result.t_ms > 0);

    const auto markers = stand.markers();
    REQUIRE(markers.size() == 2);
    CHECK(markers[0] == "request id=1 kind=hours dst=0x00");
    CHECK(markers[1] == "request_result id=1 result=ok pgn=65253 frames_sent=1 ms=" +
                            std::to_string(result.duration_ms) +
                            " unit=h value=" + kValues.hours_text());

    const auto sent = from_logger(bus.collect(milliseconds(200)));
    REQUIRE(sent.size() == 1);
    CHECK(sent[0].id == 0x18EA00F9);
    CHECK(sent[0].dlc == 3);
    CHECK(sent[0].data[0] == 0xE5);
    CHECK(sent[0].data[1] == 0xFE);
    CHECK(sent[0].data[2] == 0x00);
    CHECK(stand.requester().last().value().id == result.id);
}

TEST_CASE("VIN from the ECU: RTS/CTS, three frames of the logger, all of them allowed") {
    const Bus bus(emulator().interface());
    Stand stand;
    const RequestResult result = stand.run("vin", kEcu);
    CHECK(result.outcome == RequestOutcome::ok);
    CHECK(result.value.text == kValues.vin);
    CHECK(result.value.unit.empty());
    // The request, clear to send, end of message.
    CHECK(result.frames_sent == 3);

    const auto sent = from_logger(bus.collect(milliseconds(200)));
    REQUIRE(sent.size() == 3);
    CHECK(pgn_of(sent[0]) == kPgnRequest);
    CHECK(pgn_of(sent[1]) == kPgnTransportControl);
    CHECK(sent[1].data[0] == 0x11);
    CHECK(pgn_of(sent[2]) == kPgnTransportControl);
    CHECK(sent[2].data[0] == 0x13);
    CHECK(stand.markers().at(1).ends_with(
        " frames_sent=3 ms=" + std::to_string(result.duration_ms) + " value=" + kValues.vin));
}

TEST_CASE("VIN from everyone: a broadcast request, the answer through BAM") {
    const Bus bus(emulator().interface());
    Stand stand;
    const RequestResult result = stand.run("vin", kEveryone);
    CHECK(result.outcome == RequestOutcome::ok);
    CHECK(result.destination == kEveryone);
    CHECK(result.value.text == kValues.vin);
    CHECK(result.frames_sent == 1);
    const auto sent = from_logger(bus.collect(milliseconds(200)));
    REQUIRE(sent.size() == 1);
    CHECK(sent[0].id == 0x18EAFFF9);
    CHECK(stand.markers().at(0) == "request id=1 kind=vin dst=0xFF");
}

TEST_CASE("distance: the high-resolution PGN answers first") {
    Stand stand;
    const RequestResult result = stand.run("distance");
    CHECK(result.outcome == RequestOutcome::ok);
    CHECK(result.pgn == 65217);
    CHECK(result.value.available);
    CHECK(result.value.unit == "km");
    CHECK(std::stod(result.value.text) > 1000.0);
}

TEST_CASE("a refused PGN: nack, and the next PGN of the kind is tried") {
    auto requests = Stand::defaults();
    requests.kinds.push_back(kind_of("refused", {kPgnUnknown}));
    requests.kinds.push_back(kind_of("second", {kPgnUnknown, 65253}));
    requests.min_interval_ms = 1;
    Stand stand(requests);

    const RequestResult refused = stand.run("refused");
    CHECK(refused.outcome == RequestOutcome::nack);
    CHECK(refused.pgn == kPgnUnknown);
    CHECK_FALSE(refused.value.available);
    CHECK(refused.frames_sent == 1);
    CHECK(stand.markers().at(1) == "request_result id=1 result=nack pgn=65262 frames_sent=1 ms=" +
                                       std::to_string(refused.duration_ms));

    const RequestResult second = stand.run("second");
    CHECK(second.outcome == RequestOutcome::ok);
    CHECK(second.pgn == 65253);
    CHECK(second.value.text == kValues.hours_text());
    CHECK(second.frames_sent == 2);
}

TEST_CASE("a silent ECU: timeout after 1.25 s; meanwhile and right after, busy") {
    ecu("mute");
    Stand stand;
    const auto first = stand.requester().submit("hours", {});
    REQUIRE(first.accepted);
    CHECK(stand.requester().result(first.id).value().outcome == RequestOutcome::pending);
    const auto during = stand.requester().submit("vin", {});
    CHECK_FALSE(during.accepted);
    CHECK(during.refusal == RequestOutcome::busy);

    RequestResult result;
    REQUIRE(support::wait_until(milliseconds(3000), [&] {
        result = stand.requester().result(first.id).value();
        return result.outcome != RequestOutcome::pending;
    }));
    ecu("unmute");
    CHECK(result.outcome == RequestOutcome::timeout);
    CHECK(result.frames_sent == 1);
    CHECK(result.duration_ms >= 1250);
    CHECK(result.duration_ms < 1600);

    // Not more often than once in min_interval_ms (2 s), counted from the start.
    const auto too_soon = stand.requester().submit("hours", {});
    CHECK_FALSE(too_soon.accepted);
    CHECK(too_soon.refusal == RequestOutcome::busy);
    const auto markers = stand.markers();
    REQUIRE(markers.size() == 4);
    CHECK(markers[1] == "request_refused kind=vin reason=busy");
    CHECK(markers[2].starts_with("request_result id=1 result=timeout pgn=65253 frames_sent=1"));
    CHECK(markers[3] == "request_refused kind=hours reason=busy");

    std::this_thread::sleep_for(milliseconds(800));
    CHECK(stand.run("hours").outcome == RequestOutcome::ok);
}

TEST_CASE("a multi-frame answer cut half-way: broken") {
    ecu("vin break 2");
    Stand stand;
    const RequestResult result = stand.run("vin", kEveryone);
    CHECK(result.outcome == RequestOutcome::broken);
    CHECK_FALSE(result.value.available);
    // Within T1 (750 ms) of the last packet, or sooner: the DM1 that ecu-sim
    // announces every second from the same address ends the session at once.
    CHECK(result.duration_ms < 1250);
}

TEST_CASE("no bitrate yet: refused, nothing on the bus") {
    const Bus bus(emulator().interface());
    Stand stand;
    stand.forget_bitrate();
    const auto ticket = stand.requester().submit("hours", {});
    CHECK_FALSE(ticket.accepted);
    CHECK(ticket.refusal == RequestOutcome::no_bitrate);
    CHECK(stand.markers() ==
          std::vector<std::string>{"request_refused kind=hours reason=no_bitrate"});
    CHECK(from_logger(bus.collect(milliseconds(300))).empty());
    CHECK_FALSE(stand.requester().last());
}

TEST_CASE("kinds are those of the settings; the history is limited") {
    auto requests = Stand::defaults();
    requests.min_interval_ms = 1;
    requests.history = 2;
    Stand stand(requests);
    CHECK(stand.requester().knows("hours"));
    CHECK(stand.requester().knows("vin"));
    CHECK(stand.requester().knows("distance"));
    CHECK_FALSE(stand.requester().knows("fuel"));
    CHECK_THROWS(stand.requester().submit("fuel", {}));
    CHECK_FALSE(stand.requester().result(1));

    const auto first = stand.run("hours");
    const auto second = stand.run("hours");
    const auto third = stand.run("hours");
    CHECK(third.id == first.id + 2);
    CHECK_FALSE(stand.requester().result(first.id));
    CHECK(stand.requester().result(second.id).value().outcome == RequestOutcome::ok);
    CHECK(stand.requester().last().value().id == third.id);
}

TEST_CASE("stopping the logger does not wait for a request to end") {
    ecu("mute");
    Stand stand;
    REQUIRE(stand.requester().submit("hours", {}).accepted);
    std::this_thread::sleep_for(milliseconds(100));
    const auto before = std::chrono::steady_clock::now();
    stand.destroy_requester();
    CHECK(std::chrono::steady_clock::now() - before < milliseconds(300));
    ecu("unmute");
    const auto markers = stand.markers();
    REQUIRE(markers.size() == 2);
    CHECK(markers[1].starts_with("request_result id=1 result=cancelled"));
}
