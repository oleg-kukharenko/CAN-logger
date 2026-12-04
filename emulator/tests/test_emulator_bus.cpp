// Integration test of the bus emulator on a virtual CAN bus: starts bus-gen
// and ecu-sim for a bus of the repository's scenario (bus B unless another is
// named; interface and FIFOs on the command line) and checks what they put on
// the bus and how the ECU answers requests. The expected values are those of
// config/emulator.yaml and emulator/README.md. Also the command line itself.
//
// The interface comes from the environment (CANLOG_TEST_CAN_IF); the CI gate
// creates it. Labelled "vcan" in CTest.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "support/can_bus.hpp"
#include "support/emulator.hpp"
#include "support/emulator_values.hpp"

#include <sys/wait.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace {

using std::chrono::milliseconds;
using support::Bus;
using support::Data;
using support::Emulator;
using support::Frame;

constexpr std::uint8_t kTester = 0xF9;  // the logger's address

// Identifiers of bus B (source 0x00, tachograph 0xEE).
constexpr std::uint32_t kEec1 = 0x0CF00400;
constexpr std::uint32_t kCcvs = 0x18FEF100;
constexpr std::uint32_t kVd = 0x18FEE000;
constexpr std::uint32_t kSeq = 0x18FF00F0;
constexpr std::uint32_t kMarker = 0x18FF01F0;
constexpr std::uint32_t kHours = 0x18FEE500;
constexpr std::uint32_t kTco1 = 0x0CFE6CEE;  // PGN 65132, priority 3
constexpr std::uint32_t kLfe = 0x18FEF200;
constexpr std::uint32_t kTd = 0x18FEE6EE;
constexpr std::uint32_t kBamCm = 0x1CECFF00;
constexpr std::uint32_t kBamDt = 0x1CEBFF00;
constexpr std::uint32_t kRtsCm = 0x1CECF900;  // ECU -> tester
constexpr std::uint32_t kRtsDt = 0x1CEBF900;
constexpr std::uint32_t kCmToEcu = 0x1CEC00F9;  // tester -> ECU
constexpr std::uint32_t kNack = 0x18E8FF00;
constexpr std::uint32_t kRequestToEcu = 0x18EA00F9;
constexpr std::uint32_t kRequestToAll = 0x18EAFFF9;

constexpr std::uint32_t kPgnHours = 65253;
constexpr std::uint32_t kPgnVin = 65260;
constexpr std::uint32_t kPgnDm1 = 65226;
constexpr std::uint32_t kPgnCi = 65259;
constexpr std::uint32_t kPgnSoft = 65242;
constexpr std::uint32_t kPgnDm2 = 65227;
constexpr std::uint32_t kPgnUnknown = 65262;

// What the ECU answers: the values of config/emulator.yaml.
const support::EmulatorValues kValues = support::emulator_values();
const std::string kVinOnBus = kValues.vin_on_bus();

Data request(std::uint32_t pgn) {
    return {static_cast<std::uint8_t>(pgn),
            static_cast<std::uint8_t>(pgn >> 8),
            static_cast<std::uint8_t>(pgn >> 16),
            0xFF,
            0xFF,
            0xFF,
            0xFF,
            0xFF};
}

std::uint32_t cm_pgn(const Frame& f) {
    return f.data[5] | f.data[6] << 8 | static_cast<std::uint32_t>(f.data[7]) << 16;
}

const Emulator& emulator() {
    static const Emulator instance;
    return instance;
}

std::size_t count(const std::vector<Frame>& frames, std::uint32_t id) {
    return static_cast<std::size_t>(
        std::count_if(frames.begin(), frames.end(), [id](const Frame& f) { return f.id == id; }));
}

std::uint32_t le32(const Data& d, std::size_t at) {
    return d[at] | d[at + 1] << 8 | d[at + 2] << 16 | static_cast<std::uint32_t>(d[at + 3]) << 24;
}

// Collects the data packets of one transport session into `size` bytes.
std::string assemble(const Bus& bus, std::uint32_t dt_id, std::size_t size, std::size_t packets) {
    std::string payload;
    for (std::size_t seq = 1; seq <= packets; ++seq) {
        const auto dt = bus.wait_id(milliseconds(1000), dt_id);
        REQUIRE(dt);
        REQUIRE(dt->data[0] == seq);
        payload.append(dt->data.begin() + 1, dt->data.end());
    }
    payload.resize(size);
    return payload;
}

// The answers built from config/emulator.yaml, typed by hand (as in
// emulator/tests/test_ecu_payloads.cpp).
const std::string kCi = "CNLOG*BENCH-EMS 12.8*ES2026120200417*0001*";
const std::string kSoft = std::string("\x02") + "EMS 4.12.3*BOOT 1.07*";
const std::string kDm2 = {0x00, '\xFF', 0x66, 0x00, 0x02, 0x03, '\xAF',
                          0x00, 0x00,   0x01, 0x75, 0x02, 0x0C, 0x02};

// One addressed request answered through RTS/CTS: checks the RTS, allows all
// packets with one CTS, returns the data and acknowledges it.
std::string rts_cts(const Bus& bus, std::uint32_t pgn, std::size_t size) {
    const auto packets = static_cast<std::uint8_t>((size + 6) / 7);
    const auto p0 = static_cast<std::uint8_t>(pgn);
    const auto p1 = static_cast<std::uint8_t>(pgn >> 8);
    const auto p2 = static_cast<std::uint8_t>(pgn >> 16);
    const auto rts = bus.wait_id(milliseconds(500), kRtsCm);
    REQUIRE(rts);
    CHECK(rts->data == Data{0x10, static_cast<std::uint8_t>(size), 0, packets, 0xFF, p0, p1, p2});
    bus.send(kCmToEcu, Data{0x11, packets, 1, 0xFF, 0xFF, p0, p1, p2});
    std::string payload = assemble(bus, kRtsDt, size, packets);
    bus.send(kCmToEcu, Data{0x13, static_cast<std::uint8_t>(size), 0, packets, 0xFF, p0, p1, p2});
    return payload;
}

// One broadcast request answered through BAM.
std::string bam(const Bus& bus, std::uint32_t pgn, std::size_t size) {
    const auto packets = static_cast<std::uint8_t>((size + 6) / 7);
    const auto cm = bus.wait(milliseconds(2500),
                             [pgn](const Frame& f) { return f.id == kBamCm && cm_pgn(f) == pgn; });
    REQUIRE(cm);
    CHECK(cm->data[0] == 0x20);
    CHECK(cm->data[1] == size);
    CHECK(cm->data[3] == packets);
    return assemble(bus, kBamDt, size, packets);
}

}  // namespace

TEST_CASE("periodic traffic: identifiers, periods, contents") {
    const Bus bus(emulator().interface());
    REQUIRE(bus.wait_id(milliseconds(3000), kEec1));  // the generator is up

    const auto frames = bus.collect(milliseconds(2000));
    // Periods of the settings over 2 s, with a margin for a loaded machine.
    CHECK(count(frames, kEec1) >= 85);
    CHECK(count(frames, kEec1) <= 115);
    CHECK(count(frames, kSeq) >= 170);
    CHECK(count(frames, kSeq) <= 230);
    CHECK(count(frames, kCcvs) >= 16);
    CHECK(count(frames, kCcvs) <= 24);
    CHECK(count(frames, kVd) >= 1);
    CHECK(count(frames, kVd) <= 3);
    CHECK(count(frames, kTco1) >= 32);
    CHECK(count(frames, kTco1) <= 48);
    CHECK(count(frames, kLfe) >= 16);
    CHECK(count(frames, kLfe) <= 24);
    CHECK(count(frames, kTd) >= 1);
    CHECK(count(frames, kTd) <= 3);

    std::optional<std::uint32_t> previous;
    for (const Frame& f : frames) {
        if (f.id == kEec1) {  // 1200 rpm at 0.125 rpm/bit
            CHECK((f.data[3] | f.data[4] << 8) == 1200 * 8);
        } else if (f.id == kCcvs) {  // 60 km/h at 1/256 km/h/bit
            CHECK((f.data[1] | f.data[2] << 8) == 60 * 256);
        } else if (f.id == kVd) {  // total distance, 0.125 km/bit: just above the start value
            const auto odometer = static_cast<std::uint32_t>(kValues.odometer_km);
            CHECK(le32(f.data, 4) >= odometer * 8);
            CHECK(le32(f.data, 4) < (odometer + 1) * 8);
        } else if (f.id == kSeq) {  // the counter runs without gaps
            const std::uint32_t value = le32(f.data, 0);
            if (previous) {
                CHECK(value == *previous + 1);
            }
            previous = value;
        }
    }
}

TEST_CASE("DM1: three codes through BAM once a second") {
    const Bus bus(emulator().interface());
    const auto cm = bus.wait(milliseconds(2500),
                             [](const Frame& f) { return f.id == kBamCm && cm_pgn(f) == kPgnDm1; });
    REQUIRE(cm);
    CHECK(cm->data[0] == 0x20);
    CHECK(cm->data[1] == 14);  // 2 lamp bytes + 3 codes x 4
    CHECK(cm->data[3] == 2);
    const std::string dm1 = assemble(bus, kBamDt, 14, 2);
    const std::string expected = {0x04, '\xFF', 0x64, 0x00,   0x01, 0x01, 0x6E,
                                  0x00, 0x00,   0x01, '\xBE', 0x00, 0x02, 0x01};
    CHECK(dm1 == expected);
}

TEST_CASE("engine hours: one frame, 12 345.65 h") {
    const Bus bus(emulator().interface());
    bus.send(kRequestToEcu, request(kPgnHours));
    const auto answer = bus.wait_id(milliseconds(500), kHours);
    REQUIRE(answer);
    const auto hours = kValues.hours_raw();
    CHECK(answer->data == Data{hours[0], hours[1], hours[2], hours[3], 0xFF, 0xFF, 0xFF, 0xFF});
}

TEST_CASE("VIN on a broadcast request: BAM") {
    const Bus bus(emulator().interface());
    bus.send(kRequestToAll, request(kPgnVin));
    const auto cm = bus.wait(milliseconds(2500),
                             [](const Frame& f) { return f.id == kBamCm && cm_pgn(f) == kPgnVin; });
    REQUIRE(cm);
    CHECK(cm->data[0] == 0x20);
    CHECK(cm->data[1] == kVinOnBus.size());
    CHECK(cm->data[3] == 3);
    CHECK(assemble(bus, kBamDt, kVinOnBus.size(), 3) == kVinOnBus);
}

TEST_CASE("VIN on an addressed request: RTS/CTS") {
    const Bus bus(emulator().interface());
    bus.send(kRequestToEcu, request(kPgnVin));
    const auto rts = bus.wait_id(milliseconds(500), kRtsCm);
    REQUIRE(rts);
    CHECK(rts->data == Data{0x10, 18, 0, 3, 0xFF, 0xEC, 0xFE, 0x00});
    bus.send(kCmToEcu, Data{0x11, 3, 1, 0xFF, 0xFF, 0xEC, 0xFE, 0x00});  // CTS: 3 packets from 1
    CHECK(assemble(bus, kRtsDt, kVinOnBus.size(), 3) == kVinOnBus);
    bus.send(kCmToEcu, Data{0x13, 18, 0, 3, 0xFF, 0xEC, 0xFE, 0x00});  // EndOfMsgAck
}

TEST_CASE("CI, SOFT, DM2 on an addressed request: RTS/CTS") {
    const Bus bus(emulator().interface());
    bus.send(kRequestToEcu, request(kPgnCi));
    CHECK(rts_cts(bus, kPgnCi, kCi.size()) == kCi);
    bus.send(kRequestToEcu, request(kPgnSoft));
    CHECK(rts_cts(bus, kPgnSoft, kSoft.size()) == kSoft);
    bus.send(kRequestToEcu, request(kPgnDm2));
    CHECK(rts_cts(bus, kPgnDm2, kDm2.size()) == kDm2);
    CHECK_FALSE(bus.wait_id(milliseconds(300), kNack));
}

TEST_CASE("CI, SOFT, DM2 on a broadcast request: BAM") {
    const Bus bus(emulator().interface());
    bus.send(kRequestToAll, request(kPgnCi));
    CHECK(bam(bus, kPgnCi, kCi.size()) == kCi);
    bus.send(kRequestToAll, request(kPgnSoft));
    CHECK(bam(bus, kPgnSoft, kSoft.size()) == kSoft);
    bus.send(kRequestToAll, request(kPgnDm2));
    CHECK(bam(bus, kPgnDm2, kDm2.size()) == kDm2);
}

TEST_CASE("addressed requests in a row: the second session waits for the first") {
    const Bus bus(emulator().interface());
    bus.send(kRequestToEcu, request(kPgnCi));
    bus.send(kRequestToEcu, request(kPgnDm2));
    CHECK(rts_cts(bus, kPgnCi, kCi.size()) == kCi);
    CHECK(rts_cts(bus, kPgnDm2, kDm2.size()) == kDm2);
}

TEST_CASE("an unknown PGN: NACK when addressed, silence when broadcast") {
    const Bus bus(emulator().interface());
    bus.send(kRequestToEcu, request(kPgnUnknown));
    const auto nack = bus.wait_id(milliseconds(500), kNack);
    REQUIRE(nack);
    CHECK(nack->data == Data{0x01, 0xFF, 0xFF, 0xFF, kTester, 0xEE, 0xFE, 0x00});

    bus.send(kRequestToAll, request(kPgnUnknown));
    CHECK_FALSE(bus.wait_id(milliseconds(300), kNack));
}

TEST_CASE("ecu-sim commands: mute, vin break") {
    const Bus bus(emulator().interface());
    emulator().ecu_command("mute");
    std::this_thread::sleep_for(milliseconds(100));
    bus.send(kRequestToEcu, request(kPgnHours));
    CHECK_FALSE(bus.wait_id(milliseconds(400), kHours));

    emulator().ecu_command("unmute");
    std::this_thread::sleep_for(milliseconds(100));
    bus.send(kRequestToEcu, request(kPgnHours));
    CHECK(bus.wait_id(milliseconds(500), kHours));

    // "vin break 2": the next session stops after its second packet.
    emulator().ecu_command("vin break 2");
    std::this_thread::sleep_for(milliseconds(100));
    bus.send(kRequestToEcu, request(kPgnVin));
    REQUIRE(bus.wait_id(milliseconds(500), kRtsCm));
    bus.send(kCmToEcu, Data{0x11, 3, 1, 0xFF, 0xFF, 0xEC, 0xFE, 0x00});
    const auto packets = bus.collect(milliseconds(600));
    CHECK(count(packets, kRtsDt) == 2);
}

TEST_CASE("vin commands shape the VIN answer only") {
    const Bus bus(emulator().interface());
    emulator().ecu_command("vin break 1");
    std::this_thread::sleep_for(milliseconds(100));
    bus.send(kRequestToEcu, request(kPgnCi));  // whole, the break waits for VIN
    CHECK(rts_cts(bus, kPgnCi, kCi.size()) == kCi);

    bus.send(kRequestToEcu, request(kPgnVin));
    REQUIRE(bus.wait_id(milliseconds(500), kRtsCm));
    bus.send(kCmToEcu, Data{0x11, 3, 1, 0xFF, 0xFF, 0xEC, 0xFE, 0x00});
    const auto packets = bus.collect(milliseconds(600));
    CHECK(count(packets, kRtsDt) == 1);
}

TEST_CASE("bus-gen commands: marker frame, bus cut and restore") {
    const Bus bus(emulator().interface());
    emulator().bus_command("bus cut");
    REQUIRE(bus.wait_id(milliseconds(500), kMarker));
    std::this_thread::sleep_for(milliseconds(50));
    bus.drain();
    const auto silent = bus.collect(milliseconds(400));
    CHECK(count(silent, kEec1) == 0);
    CHECK(count(silent, kCcvs) == 0);
    CHECK(count(silent, kSeq) == 0);
    CHECK(count(silent, kTco1) > 0);  // the ECU and the tachograph keep talking

    emulator().bus_command("bus restore");
    CHECK(bus.wait_id(milliseconds(500), kMarker));
    CHECK(bus.wait_id(milliseconds(500), kEec1));
}

// ---- bus A: static messages, periods switched off ----

namespace {

const emu_bus_config& repository_bus(const char* name) {
    static const emu_config all = [] {
        emu_config config{};
        std::array<char, 512> err{};
        if (emu_config_load(EMU_DEFAULT_CONFIG, &config, err.data(), err.size()) != 0) {
            FAIL(err.data());
        }
        return config;
    }();
    const emu_bus_config* found = emu_config_bus(&all, name);
    REQUIRE(found != nullptr);
    return *found;
}

// Output and exit status of a program that ends by itself.
struct Run {
    std::string output;
    int status = -1;
};

Run run(const std::string& program, const std::vector<std::string>& args) {
    // Signal 0 sends nothing: stop() then only waits for the end.
    constexpr int kNoSignal = 0;
    const support::TempDir dir("canlog_emu_cli_");
    const auto log = dir.path() / "output.log";
    support::Process process(program, args, log);
    const int status = process.stop(kNoSignal);
    return {support::read_file(log), WIFEXITED(status) ? WEXITSTATUS(status) : -1};
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

std::string hex(std::uint32_t id) {
    std::array<char, 16> text{};
    REQUIRE(std::snprintf(text.data(), text.size(), "%X", id) > 0);
    return text.data();
}

constexpr int kUsage = 64;   // EX_USAGE
constexpr int kConfig = 78;  // EX_CONFIG

}  // namespace

TEST_CASE("bus A: static messages at their periods, switched-off periods silent") {
    const emu_bus_config& a = repository_bus("A");
    const Emulator emulator_a("A", emulator().interface());
    const Bus bus(emulator_a.interface());
    const emu_message& eec1 = a.bus_gen.messages[0];
    const emu_message& etc1 = a.bus_gen.messages[1];
    const emu_message& et1 = a.bus_gen.messages[3];
    REQUIRE(std::string(etc1.name) == "ETC1");
    REQUIRE(bus.wait_id(milliseconds(3000), etc1.id));

    const auto frames = bus.collect(milliseconds(2000));
    CHECK(count(frames, eec1.id) >= 85);  // 20 ms
    CHECK(count(frames, eec1.id) <= 115);
    CHECK(count(frames, etc1.id) >= 34);  // 50 ms
    CHECK(count(frames, etc1.id) <= 46);
    CHECK(count(frames, et1.id) >= 1);  // 1 s
    CHECK(count(frames, et1.id) <= 3);
    // EEC1 of the model (period 0) from bus-gen's own address 0x17: never.
    CHECK(count(frames, 0x0CF00417) == 0);
    for (const Frame& f : frames) {
        if (f.id == etc1.id) {
            CHECK(std::equal(f.data.begin(), f.data.end(), std::begin(etc1.data)));
        }
    }
    // The ECU of bus A answers from its own address with its own values.
    bus.send(0x18EA01F9, request(kPgnHours));
    const auto answer = bus.wait_id(milliseconds(500), 0x18FEE501);
    REQUIRE(answer);
    const auto hours = support::emulator_values("A").hours_raw();
    CHECK(answer->data == Data{hours[0], hours[1], hours[2], hours[3], 0xFF, 0xFF, 0xFF, 0xFF});
}

TEST_CASE("bus A: a static message is cut and dropped like the rest") {
    const emu_bus_config& a = repository_bus("A");
    const Emulator emulator_a("A", emulator().interface());
    const Bus bus(emulator_a.interface());
    const std::uint32_t etc1 = a.bus_gen.messages[1].id;
    const std::uint32_t eec1 = a.bus_gen.messages[0].id;
    REQUIRE(bus.wait_id(milliseconds(3000), etc1));

    emulator_a.bus_command("drop " + hex(etc1));
    REQUIRE(bus.wait_id(milliseconds(500), a.bus_gen.marker_frame_id));
    std::this_thread::sleep_for(milliseconds(50));
    bus.drain();
    auto frames = bus.collect(milliseconds(300));
    CHECK(count(frames, etc1) == 0);
    CHECK(count(frames, eec1) > 0);

    emulator_a.bus_command("bus cut");
    REQUIRE(bus.wait_id(milliseconds(500), a.bus_gen.marker_frame_id));
    std::this_thread::sleep_for(milliseconds(50));
    bus.drain();
    frames = bus.collect(milliseconds(300));
    CHECK(count(frames, eec1) == 0);
}

TEST_CASE("command line: check, usage errors, unknown bus") {
    const std::string config = EMU_DEFAULT_CONFIG;
    const std::string absent = "/nonexistent/c.ctl";
    for (const std::string& program : {std::string(EMU_BUS_GEN), std::string(EMU_ECU_SIM)}) {
        INFO(program);
        auto r = run(program, {"--check-config", "--config", config});
        CHECK(r.status == 0);
        CHECK(r.output == config + ": settings accepted\n");

        CHECK(run(program, {}).status == kUsage);
        CHECK(run(program, {"--config", config}).status == kUsage);
        CHECK(run(program, {"--config", config, "--bus", "B", "--interface", "x"}).status ==
              kUsage);
        CHECK(run(program, {"--config", config, "--check-config", "--bus", "B"}).status == kUsage);
        CHECK(run(program, {"--config", config, "--config", config, "--check-config"}).status ==
              kUsage);
        CHECK(run(program, {"--config", config, "--check-config", "--verbose"}).status == kUsage);
        CHECK(run(program, {"--config", config, "--bus", "B", "--interface",
                            "an-interface-name-too-long", "--control-fifo", absent})
                  .status == kUsage);

        r = run(program,
                {"--bus", "C", "--interface", "x", "--control-fifo", absent, "--config", config});
        CHECK(r.status == kConfig);
        CHECK(contains(r.output, "no bus 'C'; the buses are: B A"));

        CHECK(run(program, {"--config", "/nonexistent/emulator.yaml", "--check-config"}).status ==
              kConfig);
    }
}

TEST_CASE("SIGTERM: both programs stop cleanly and remove their FIFO") {
    const support::TempDir dir("canlog_emu_term_");
    for (const std::string& program : {std::string(EMU_BUS_GEN), std::string(EMU_ECU_SIM)}) {
        INFO(program);
        const auto fifo = dir.path() / "term.ctl";
        support::Process process(
            program,
            std::vector<std::string>{"--config", EMU_DEFAULT_CONFIG, "--bus", "A", "--interface",
                                     emulator().interface(), "--control-fifo", fifo.string()},
            dir.path() / "term.log");
        REQUIRE(support::wait_until(milliseconds(5000),
                                    [&fifo] { return std::filesystem::is_fifo(fifo); }));
        const int status = process.stop(SIGTERM);
        CHECK(WIFEXITED(status));
        CHECK(WEXITSTATUS(status) == 0);
        CHECK_FALSE(std::filesystem::exists(fifo));
    }
}
