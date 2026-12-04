#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "emu_config.h"

#include <doctest.h>

#include <unistd.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string default_text() {
    const std::ifstream in(EMU_DEFAULT_CONFIG);
    REQUIRE(in);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// Loads the given text through a temporary file; returns the error ("" if accepted).
std::string load(const std::string& text, emu_config* out = nullptr) {
    const auto file = std::filesystem::temp_directory_path() /
                      ("canlog_emu_config_" + std::to_string(::getpid()) + ".yaml");
    {
        std::ofstream to(file);
        to << text;
    }
    emu_config config{};
    std::array<char, 512> err{};
    const int rc = emu_config_load(file.c_str(), &config, err.data(), err.size());
    std::filesystem::remove(file);
    if (out != nullptr) {
        *out = config;
    }
    CHECK((rc == 0) == (err[0] == '\0'));
    return err.data();
}

// The repository file with the first occurrence of `from` replaced.
std::string replaced(const std::string& from, const std::string& to) {
    std::string text = default_text();
    const auto at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

const emu_bus_config& bus(const emu_config& c, const char* name) {
    const emu_bus_config* found = emu_config_bus(&c, name);
    REQUIRE(found != nullptr);
    return *found;
}

std::vector<std::uint32_t> sent_ids(const emu_bus_config& b) {
    std::vector<std::uint32_t> ids(EMU_SENT_IDS_MAX);
    const std::size_t n = emu_bus_sent_ids(&b, ids.data(), ids.size());
    REQUIRE(n <= ids.size());
    ids.resize(n);
    return ids;
}

// The bus B lines of a period key, as written in the repository file.
const std::string kBusBEec1 = "        eec1: 20 ";
const std::string kBusBVin = "      vin: 0CNBENCH6TB418503";

}  // namespace

TEST_CASE("the scenario of the repository is read: two buses, A and B") {
    emu_config all{};
    REQUIRE(load(default_text(), &all).empty());
    REQUIRE(all.bus_count == 2);
    CHECK(emu_config_bus(&all, "C") == nullptr);
    CHECK(emu_config_bus(&all, "") == nullptr);
}

TEST_CASE("bus B: the bench traffic, value by value") {
    emu_config all{};
    REQUIRE(load(default_text(), &all).empty());
    const emu_bus_config& c = bus(all, "B");
    CHECK(c.bus_gen.source_address == 0x00);
    CHECK(c.bus_gen.tick_ms == 10);
    CHECK(c.bus_gen.eec1_period_ms == 20);
    CHECK(c.bus_gen.ccvs_period_ms == 100);
    CHECK(c.bus_gen.vd_period_ms == 1000);
    CHECK(c.bus_gen.sequence_period_ms == 10);
    CHECK(c.bus_gen.sequence_frame_id == 0x18FF00F0);
    CHECK(c.bus_gen.marker_frame_id == 0x18FF01F0);
    CHECK(c.bus_gen.engine_rpm == doctest::Approx(1200));
    CHECK(c.bus_gen.speed_kmh == doctest::Approx(60));
    CHECK(c.bus_gen.ramp_ms == 1000);
    CHECK(c.bus_gen.odometer_km == doctest::Approx(812436));
    CHECK(c.bus_gen.silence_delay_ms == 3000);
    CHECK(c.bus_gen.message_count == 0);

    CHECK(c.ecu_sim.address == 0x00);
    CHECK(c.ecu_sim.tachograph_address == 0xEE);
    CHECK(c.ecu_sim.engine_hours == doctest::Approx(18734.35));
    CHECK(c.ecu_sim.hours_step_s == 180);
    CHECK(std::string(c.ecu_sim.vin) == "0CNBENCH6TB418503");
    CHECK(c.ecu_sim.answer_packet_gap_ms == 100);
    CHECK(c.ecu_sim.distance_km == doctest::Approx(812436));
    CHECK(std::string(c.ecu_sim.component_id.make) == "CNLOG");
    CHECK(std::string(c.ecu_sim.component_id.model) == "BENCH-EMS 12.8");
    CHECK(std::string(c.ecu_sim.component_id.serial_number) == "ES2026120200417");
    CHECK(std::string(c.ecu_sim.component_id.unit_number) == "0001");
    REQUIRE(c.ecu_sim.software_id_count == 2);
    CHECK(std::string(c.ecu_sim.software_ids[0]) == "EMS 4.12.3");
    CHECK(std::string(c.ecu_sim.software_ids[1]) == "BOOT 1.07");
    CHECK(c.ecu_sim.dm1_period_ms == 1000);
    CHECK(c.ecu_sim.dm1_packet_gap_ms == 50);
    CHECK(c.ecu_sim.dm1.lamp_status == 0x04);
    CHECK(c.ecu_sim.dm1.lamp_flash == 0xFF);
    REQUIRE(c.ecu_sim.dm1.code_count == 3);
    CHECK(c.ecu_sim.dm1.codes[2].spn == 190);
    CHECK(c.ecu_sim.dm1.codes[2].fmi == 2);
    CHECK(c.ecu_sim.dm1.codes[2].count == 1);
    CHECK(c.ecu_sim.dm2.lamp_status == 0x00);
    CHECK(c.ecu_sim.dm2.lamp_flash == 0xFF);
    REQUIRE(c.ecu_sim.dm2.code_count == 3);
    CHECK(c.ecu_sim.dm2.codes[2].spn == 629);
    CHECK(c.ecu_sim.dm2.codes[2].fmi == 12);
    CHECK(c.ecu_sim.dm2.codes[2].count == 2);
    CHECK(c.ecu_sim.fuel_total_l == doctest::Approx(245678));
    CHECK(c.ecu_sim.idle_fuel_l == doctest::Approx(6240));
    CHECK(c.ecu_sim.idle_hours == doctest::Approx(3120.5));
    CHECK(c.ecu_sim.tco1_period_ms == 50);
    CHECK(c.ecu_sim.td_period_ms == 1000);
    CHECK(c.ecu_sim.lfe_period_ms == 100);
    CHECK(c.ecu_sim.slow_period_ms == 1000);
}

TEST_CASE("bus A: static messages and periods switched off") {
    emu_config all{};
    REQUIRE(load(default_text(), &all).empty());
    const emu_bus_config& c = bus(all, "A");
    CHECK(c.bus_gen.source_address == 0x17);
    CHECK(c.bus_gen.eec1_period_ms == 0);
    CHECK(c.ecu_sim.address == 0x01);
    CHECK(std::string(c.ecu_sim.vin) == "0CNBENCA1TA120417");
    CHECK(c.ecu_sim.tco1_period_ms == 0);
    CHECK(c.ecu_sim.td_period_ms == 0);
    REQUIRE(c.bus_gen.message_count == 7);
    const emu_message& etc1 = c.bus_gen.messages[1];
    CHECK(std::string(etc1.name) == "ETC1");
    CHECK(etc1.id == 0x0CF00203);
    CHECK(etc1.period_ms == 50);
    CHECK(std::vector<std::uint8_t>(std::begin(etc1.data), std::end(etc1.data)) ==
          std::vector<std::uint8_t>{0xC1, 0x50, 0x2D, 0x00, 0xFF, 0xE0, 0x2E, 0xFF});
}

// On the bench both buses can be one wire: an identifier sent on both with
// different data would collide. The ECUs have different addresses too, so
// their answers to requests (from their own address) differ as well.
TEST_CASE("buses A and B send no identifier in common") {
    emu_config all{};
    REQUIRE(load(default_text(), &all).empty());
    const auto a = sent_ids(bus(all, "A"));
    const auto b = sent_ids(bus(all, "B"));
    CHECK(a.size() >= 10);
    CHECK(b.size() >= 10);
    const std::set<std::uint32_t> in_b(b.begin(), b.end());
    for (const std::uint32_t id : a) {
        INFO("identifier " << std::hex << id);
        CHECK(in_b.count(id) == 0);
    }
    CHECK(bus(all, "A").ecu_sim.address != bus(all, "B").ecu_sim.address);
}

TEST_CASE("the identifiers bus B sends on its own") {
    emu_config all{};
    REQUIRE(load(default_text(), &all).empty());
    auto ids = sent_ids(bus(all, "B"));
    std::sort(ids.begin(), ids.end());
    std::vector<std::uint32_t> expected = {
        0x18FF01F0, 0x18FF00F0, 0x0CF00400, 0x18FEF100, 0x18FEE000,  // bus-gen
        0x18FECA00, 0x1CECFF00, 0x1CEBFF00,                          // DM1
        0x0CFE6CEE, 0x18FEE6EE,                                      // tachograph
        0x18FEF200, 0x18FEE900, 0x18FEDC00, 0x18FEC100};             // LFE, LFC, IO, VDHR
    std::sort(expected.begin(), expected.end());
    CHECK(ids == expected);
}

TEST_CASE("0 = not sent: every period that may be switched off accepts 0") {
    std::string text = default_text();
    const std::vector<std::string> keys = {"eec1: 20 ", "ccvs: 100 ", "vd: 1000 ", "sequence: 10 ",
                                           "tco1: 50 ", "td: 1000 ",  "lfe: 100 ", "slow: 1000 "};
    for (const std::string& key : keys) {
        const auto at = text.find(key);
        REQUIRE(at != std::string::npos);
        const auto colon = key.find(':');
        text.replace(at, key.size(), key.substr(0, colon) + ": 0 ");
    }
    const std::string dm1 = "period_ms: 1000              # 0 = no DM1 broadcast";
    text.replace(text.find(dm1), dm1.size(), "period_ms: 0");
    emu_config all{};
    REQUIRE(load(text, &all).empty());
    const emu_bus_config& b = bus(all, "B");
    CHECK(b.bus_gen.eec1_period_ms == 0);
    CHECK(b.ecu_sim.dm1_period_ms == 0);
    CHECK(b.ecu_sim.slow_period_ms == 0);
    // Only the marker frame is left.
    CHECK(sent_ids(b) == std::vector<std::uint32_t>{0x18FF01F0});
}

TEST_CASE("mistakes are rejected with the key named") {
    CHECK(contains(load(replaced(kBusBEec1, "        eec1: 25 ")),
                   "buses[0].bus_gen.periods_ms.eec1"));
    CHECK(contains(load(replaced(kBusBEec1, "        eec1: 25 ")), "multiple of tick_ms"));
    CHECK(contains(load(replaced("      tick_ms: 10", "      tick: 10")),
                   "buses[0].bus_gen.tick_ms: key not set"));
    CHECK(contains(load(replaced("        rpm: 1200", "        rpm: 9000")),
                   "buses[0].bus_gen.engine.rpm"));
    CHECK(contains(load(replaced("      address: 0x00", "      address: 0xFF")),
                   "buses[0].ecu_sim.address"));
    CHECK(contains(load(replaced("      tachograph_address: 0xEE", "      tachograph_address: 0")),
                   "buses[0].ecu_sim.tachograph_address"));
    CHECK(contains(load(replaced("{spn: 110, fmi: 0, count: 1}", "{spn: 110, fmi: 32, count: 1}")),
                   "buses[0].ecu_sim.dm1.codes[1].fmi"));
    CHECK(contains(load(replaced("{spn: 110, fmi: 0, count: 1}", "{spn: 110, fmi: 0}")),
                   "buses[0].ecu_sim.dm1.codes[1].count"));
    CHECK(contains(load(replaced("        slow: 1000", "        slow: 1000\n        fast: 1")),
                   "buses[0].ecu_sim.periods_ms.fast: unknown key"));
    CHECK(contains(load(replaced(kBusBVin, "      vin: " + std::string(65, 'A'))),
                   "buses[0].ecu_sim.vin"));
    CHECK(
        contains(load(replaced(kBusBVin, "      vin: 0CNBENCH6TB41850*")), "buses[0].ecu_sim.vin"));
    CHECK(contains(load(replaced("        make: CNLOG", "        make: CN*LOG")),
                   "buses[0].ecu_sim.component_id.make"));
    CHECK(contains(load(replaced("        unit_number: \"0001\"\n", "")),
                   "buses[0].ecu_sim.component_id.unit_number: key not set"));
    CHECK(contains(load(replaced("        - BOOT 1.07", "        - BOOT 1.07*")),
                   "buses[0].ecu_sim.software_id"));
    CHECK(
        contains(load(replaced("{spn: 629, fmi: 12, count: 2}", "{spn: 629, fmi: 12, count: 127}")),
                 "buses[0].ecu_sim.dm2.codes[2].count"));
    CHECK(contains(load(replaced("        lamp_status: 0x00", "        lamp: 0x00")),
                   "buses[0].ecu_sim.dm2.lamp_status: key not set"));
    CHECK(contains(load("bus_gen: 1\n"), "buses"));
    CHECK(contains(load("buses: []\n"), "buses"));
}

TEST_CASE("the old keys interface and control_fifo are unknown now") {
    CHECK(contains(load(replaced("    bus_gen:\n", "    bus_gen:\n      interface: hat1\n")),
                   "buses[0].bus_gen.interface: unknown key"));
    CHECK(contains(
        load(replaced("    ecu_sim:\n", "    ecu_sim:\n      control_fifo: /tmp/ecu-sim.ctl\n")),
        "buses[0].ecu_sim.control_fifo: unknown key"));
}

TEST_CASE("bus names: unique, usable in file names") {
    CHECK(contains(load(replaced("  - name: A\n", "  - name: B\n")), "bus name 'B' used twice"));
    CHECK(contains(load(replaced("  - name: A\n", "  - name: A/1\n")), "buses[1].name"));
    CHECK(contains(load(replaced("  - name: A\n", "  - name: \"\"\n")), "buses[1].name"));
}

TEST_CASE("static messages: names unique, 8 data bytes, period a multiple of the tick") {
    CHECK(contains(load(replaced("{name: ETC1,", "{name: EEC1,")),
                   "message name 'EEC1' used twice on this bus"));
    CHECK(contains(load(replaced("data: [0xC0, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF]",
                                 "data: [0xC0, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF]")),
                   "buses[1].bus_gen.messages[2].data"));
    CHECK(contains(load(replaced("data: [0xC0, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF]",
                                 "data: [0xC0, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF]")),
                   "buses[1].bus_gen.messages[2].data"));
    CHECK(contains(load(replaced("data: [0xC0, 0x00, 0xFF,", "data: [0x100, 0x00, 0xFF,")),
                   "buses[1].bus_gen.messages[2].data"));
    CHECK(contains(
        load(replaced("id: 0x18F0010B, period_ms: 100,", "id: 0x18F0010B, period_ms: 105,")),
        "buses[1].bus_gen.messages[2].period_ms: must be a multiple of tick_ms"));
    CHECK(
        contains(load(replaced("id: 0x18F0010B, period_ms: 100,", "id: 0x18F0010B, period_ms: 0,")),
                 "buses[1].bus_gen.messages[2].period_ms"));
    CHECK(contains(load(replaced("id: 0x18F0010B,", "id: 0x20000000,")),
                   "buses[1].bus_gen.messages[2].id"));
    CHECK(contains(load(replaced("{name: DD, id: 0x18FEFC17, period_ms: 1000,",
                                 "{name: DD, id: 0x18FEFC17, period_ms: 1000, prio: 6,")),
                   "buses[1].bus_gen.messages[6].prio: unknown key"));
}

TEST_CASE("an identifier sent twice on one bus is rejected") {
    // A static message with the identifier of bus-gen's own CCVS (0x17).
    CHECK(contains(load(replaced("id: 0x18FEFC17,", "id: 0x18FEF117,")),
                   "identifier 0x18FEF117 is sent twice"));
    // ... or of the ECU's LFE (0x01).
    CHECK(contains(load(replaced("id: 0x18FEFC17,", "id: 0x18FEF201,")),
                   "identifier 0x18FEF201 is sent twice"));
    // Switched off, it is free.
    std::string text = replaced("id: 0x18FEFC17,", "id: 0x18FEF201,");
    const std::string lfe = "        td: 0\n        lfe: 100\n";
    REQUIRE(text.find(lfe) != std::string::npos);
    text.replace(text.find(lfe), lfe.size(), "        td: 0\n        lfe: 0\n");
    CHECK(load(text).empty());
}

TEST_CASE("a missing file is an error, not a crash") {
    emu_config c{};
    std::array<char, 64> err{};
    CHECK(emu_config_load("/nonexistent/emulator.yaml", &c, err.data(), err.size()) == -1);
    CHECK(err[0] != '\0');
}
