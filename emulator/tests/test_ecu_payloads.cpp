// Data of the ECU's answers (ecu_payloads.c): the bytes for the settings of
// the repository (bus B, and the VIN and DM1 of bus A) are typed by hand from
// config/emulator.yaml and J1939-71/73, so a change of either shows here.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "ecu_payloads.h"

#include <doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;
using Builder = std::size_t (*)(const emu_ecu_sim_config*, std::uint8_t*, std::size_t);

emu_ecu_sim_config repository(const char* bus = "B") {
    emu_config config{};
    std::array<char, 512> err{};
    const int rc = emu_config_load(EMU_DEFAULT_CONFIG, &config, err.data(), err.size());
    INFO(err.data());
    REQUIRE(rc == 0);
    const emu_bus_config* found = emu_config_bus(&config, bus);
    REQUIRE(found != nullptr);
    return found->ecu_sim;
}

Bytes built(Builder build, const emu_ecu_sim_config& cfg, std::size_t cap = ECU_PAYLOAD_MAX) {
    Bytes out(ECU_PAYLOAD_MAX, 0xAA);
    out.resize(build(&cfg, out.data(), cap));
    return out;
}

Bytes dtc(const emu_dtc_list& list, std::size_t cap = ECU_PAYLOAD_MAX) {
    Bytes out(ECU_PAYLOAD_MAX, 0xAA);
    out.resize(ecu_payload_dtc(&list, out.data(), cap));
    return out;
}

// Puts a C string of the settings structures in place.
void set(std::span<char, EMU_FIELD_MAX + 1> field, const std::string& value) {
    REQUIRE(value.size() <= EMU_FIELD_MAX);
    field[value.copy(field.data(), value.size())] = '\0';
}

Bytes text(const std::string& s) {
    return {s.begin(), s.end()};
}

}  // namespace

TEST_CASE("VIN: the configured text and '*', 18 bytes") {
    CHECK(built(ecu_payload_vin, repository()) == text("0CNBENCH6TB418503*"));
    CHECK(built(ecu_payload_vin, repository("A")) == text("0CNBENCA1TA120417*"));
}

// The VINs of the repository are fictitious but valid: 17 characters without
// I, O, Q, and the check digit of ISO 3779 / 49 CFR 565 in position 9.
TEST_CASE("VIN: the check digit of the fictitious VINs is right") {
    const auto value = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') {
            return ch - '0';
        }
        const std::string letters = "ABCDEFGHJKLMNPRSTUVWXYZ";
        const std::array<int, 23> values = {1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 3, 4,
                                            5, 7, 9, 2, 3, 4, 5, 6, 7, 8, 9};
        const auto at = letters.find(ch);
        REQUIRE(at != std::string::npos);
        return std::span(values)[at];
    };
    const std::array<int, 17> weights = {8, 7, 6, 5, 4, 3, 2, 10, 0, 9, 8, 7, 6, 5, 4, 3, 2};
    for (const char* bus : {"A", "B"}) {
        const std::string vin = repository(bus).vin;
        INFO(vin);
        REQUIRE(vin.size() == 17);
        int sum = 0;
        for (std::size_t i = 0; i < vin.size(); ++i) {
            sum += value(vin[i]) * std::span(weights)[i];
        }
        const int check = sum % 11;
        CHECK(vin[8] == (check == 10 ? 'X' : static_cast<char>('0' + check)));
    }
}

TEST_CASE("CI: make*model*serial number*unit number*, 42 bytes") {
    const Bytes ci = built(ecu_payload_ci, repository());
    CHECK(ci == text("CNLOG*BENCH-EMS 12.8*ES2026120200417*0001*"));
    CHECK(ci.size() == 42);  // 6 transport packets
}

TEST_CASE("SOFT: number of fields, then each field and '*', 22 bytes") {
    const Bytes soft = built(ecu_payload_soft, repository());
    const Bytes expected = {0x02, 'E', 'M', 'S', ' ', '4', '.', '1', '2', '.', '3',
                            '*',  'B', 'O', 'O', 'T', ' ', '1', '.', '0', '7', '*'};
    CHECK(soft == expected);
}

TEST_CASE("DM1 and DM2: lamps, then SPN, FMI and occurrence count per code") {
    const emu_ecu_sim_config cfg = repository();
    // DM1: amber lamp; SPN 100 FMI 1, SPN 110 FMI 0, SPN 190 FMI 2, each once.
    CHECK(dtc(cfg.dm1) == Bytes{0x04, 0xFF, 0x64, 0x00, 0x01, 0x01, 0x6E, 0x00, 0x00, 0x01, 0xBE,
                                0x00, 0x02, 0x01});
    // DM2: no lamps; SPN 102 FMI 2 x3, SPN 175 FMI 0 x1, SPN 629 (0x275) FMI 12 x2.
    CHECK(dtc(cfg.dm2) == Bytes{0x00, 0xFF, 0x66, 0x00, 0x02, 0x03, 0xAF, 0x00, 0x00, 0x01, 0x75,
                                0x02, 0x0C, 0x02});
    // Bus A, DM1: amber lamp; SPN 1761 (0x6E1) FMI 18 once: 6 bytes, a single frame.
    CHECK(dtc(repository("A").dm1) == Bytes{0x04, 0xFF, 0xE1, 0x06, 0x12, 0x01});
}

TEST_CASE("DM2 with one code fits a single frame; high SPN bits go to byte 5") {
    emu_dtc_list one{};
    one.lamp_status = 0x40;
    one.lamp_flash = 0xFF;
    one.code_count = 1;
    std::span(one.codes)[0] = {.spn = 0x7FFFF, .fmi = 31, .count = 126};
    CHECK(dtc(one) == Bytes{0x40, 0xFF, 0xFF, 0xFF, 0xFF, 0x7E});
}

TEST_CASE("a short SOFT fits a single frame") {
    emu_ecu_sim_config cfg = repository();
    cfg.software_id_count = 1;
    set(std::span(cfg.software_ids)[0], "V2");
    CHECK(built(ecu_payload_soft, cfg) == Bytes{0x01, 'V', '2', '*'});
}

TEST_CASE("data that does not fit the buffer gives 0, not a partial message") {
    const emu_ecu_sim_config cfg = repository();
    CHECK(built(ecu_payload_vin, cfg, 17).empty());
    CHECK(built(ecu_payload_vin, cfg, 18).size() == 18);
    CHECK(built(ecu_payload_ci, cfg, 41).empty());
    CHECK(built(ecu_payload_soft, cfg, 21).empty());
    CHECK(built(ecu_payload_soft, cfg, 0).empty());
    CHECK(dtc(cfg.dm2, 13).empty());
}

TEST_CASE("the largest settings still fit ECU_PAYLOAD_MAX") {
    emu_ecu_sim_config cfg = repository();
    const std::string full(EMU_FIELD_MAX, 'X');
    cfg.software_id_count = EMU_SOFT_IDS_MAX;
    for (auto& field : std::span(cfg.software_ids)) {
        set(field, full);
    }
    CHECK(built(ecu_payload_soft, cfg).size() == ECU_PAYLOAD_MAX);
    set(cfg.component_id.make, full);
    set(cfg.component_id.model, full);
    set(cfg.component_id.serial_number, full);
    set(cfg.component_id.unit_number, full);
    CHECK(built(ecu_payload_ci, cfg).size() == 4 * (EMU_FIELD_MAX + 1));
}
