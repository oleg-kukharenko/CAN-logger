#include "emu_config.h"

#include "canlog/yaml_reader.hpp"
#include "emu_ids.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using canlog::YamlSection;

// Limits of the values themselves (what the J1939 fields can carry).
constexpr std::int64_t kMaxAddress = 0xFD;      // 0xFE null, 0xFF global
constexpr std::int64_t kMaxCanId = 0x1FFFFFFF;  // 29 bits
constexpr std::int64_t kMaxPeriodMs = 3'600'000;
constexpr double kMaxRpm = 8031.875;                // 16 bits at 0.125 rpm
constexpr double kMaxSpeedKmh = 250.996;            // 16 bits at 1/256 km/h
constexpr double kMaxDistanceKm = 526'385'151.875;  // 32 bits at 0.125 km
constexpr double kMaxHours = 210'554'060.75;        // 32 bits at 0.05 h
constexpr double kMaxFuelL = 2'105'540'607.5;       // 32 bits at 0.5 L
constexpr std::int64_t kMaxSpn = 0x7FFFF;           // 19 bits
constexpr std::int64_t kMaxFmi = 31;
constexpr std::int64_t kMaxOccurrence = 126;
constexpr std::int64_t kMaxByte = 0xFF;
// DM1 data bigger than one frame (more than one code) goes through BAM.
constexpr std::size_t kSingleFrameCodes = 1;

// Copies as much as fits and always terminates with NUL (C strings of the
// emulator's structures).
void copy_text(std::span<char> to, std::string_view from) {
    const std::size_t n = std::min(from.size(), to.size() - 1);
    std::copy_n(from.begin(), n, to.begin());
    to[n] = '\0';
}

std::string_view view(std::span<const char> text) {
    return {text.data(), ::strnlen(text.data(), text.size())};
}

// "0x" and 8 upper-case hex digits.
std::string hex_id(std::uint32_t id) {
    constexpr std::size_t kDigits = 8;
    constexpr int kBase = 16;
    std::array<char, kDigits> digits{};
    auto* const end = std::to_chars(digits.begin(), digits.end(), id, kBase).ptr;
    std::string text(std::string(kDigits - static_cast<std::size_t>(end - digits.begin()), '0') +
                     std::string(digits.begin(), end));
    std::transform(text.begin(), text.end(), text.begin(),
                   [](char ch) { return static_cast<char>(std::toupper(ch)); });
    return "0x" + text;
}

// Text carried by a J1939 ASCII field: printable characters without the
// field delimiter '*', which ecu-sim adds itself.
void check_ascii(YamlSection& s, const std::string& key, std::string_view value) {
    for (const char ch : value) {
        if (ch < ' ' || ch > '~' || ch == '*') {
            s.fail(key, "printable ASCII only, except '*' (the J1939 field separator)");
        }
    }
}

std::string ascii_text(YamlSection& s, const std::string& key, std::size_t max_len) {
    std::string value = s.text(key, max_len);
    check_ascii(s, key, value);
    return value;
}

// A name that is also part of file names (FIFOs and logs of a bus): letters,
// digits, '-' and '_'.
std::string name_text(YamlSection& s, const std::string& key) {
    std::string value = s.text(key, EMU_NAME_MAX);
    for (const char ch : value) {
        const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                        (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
        if (!ok) {
            s.fail(key, "letters, digits, '-' and '_' only");
        }
    }
    return value;
}

// Lamps and codes of a message of the DM1 layout (DM1, DM2).
emu_dtc_list read_dtc_list(YamlSection& s) {
    emu_dtc_list list{};
    list.lamp_status = s.integer<std::uint8_t>("lamp_status", 0, kMaxByte);
    list.lamp_flash = s.integer<std::uint8_t>("lamp_flash", 0, kMaxByte);
    auto codes = s.sections("codes", EMU_DTC_MAX);
    list.code_count = static_cast<std::uint8_t>(codes.size());
    for (std::size_t i = 0; i < codes.size(); ++i) {
        emu_dtc& code = std::span(list.codes)[i];
        code.spn = codes[i].integer<std::uint32_t>("spn", 0, kMaxSpn);
        code.fmi = codes[i].integer<std::uint8_t>("fmi", 0, kMaxFmi);
        code.count = codes[i].integer<std::uint8_t>("count", 0, kMaxOccurrence);
        codes[i].finish();
    }
    return list;
}

// A period that is never 0 (gaps of the transport protocol).
std::uint32_t period(YamlSection& s, const std::string& key) {
    return s.integer<std::uint32_t>(key, 1, kMaxPeriodMs);
}

// The period of a message that may be switched off: 0 = not sent.
std::uint32_t period_or_off(YamlSection& s, const std::string& key) {
    return s.integer<std::uint32_t>(key, 0, kMaxPeriodMs);
}

void check_tick(YamlSection& s, const std::string& key, std::uint32_t value, std::uint32_t tick) {
    if (value % tick != 0) {
        s.fail(key, "must be a multiple of tick_ms (" + std::to_string(tick) + ")");
    }
}

std::uint32_t tick_period_or_off(YamlSection& s, const std::string& key, std::uint32_t tick) {
    const std::uint32_t value = period_or_off(s, key);
    check_tick(s, key, value, tick);
    return value;
}

void read_messages(YamlSection& s, emu_bus_gen_config& c) {
    auto items = s.sections("messages", 0, EMU_MESSAGES_MAX);
    c.message_count = static_cast<std::uint8_t>(items.size());
    std::set<std::string> names;
    for (std::size_t i = 0; i < items.size(); ++i) {
        YamlSection& item = items[i];
        emu_message& m = std::span(c.messages)[i];
        const std::string name = name_text(item, "name");
        if (!names.insert(name).second) {
            item.fail("name", "message name '" + name + "' used twice on this bus");
        }
        copy_text(m.name, name);
        m.id = item.integer<std::uint32_t>("id", 0, kMaxCanId);
        m.period_ms = period(item, "period_ms");
        check_tick(item, "period_ms", m.period_ms, c.tick_ms);
        const auto data =
            item.values<std::uint8_t>("data", EMU_FRAME_BYTES, EMU_FRAME_BYTES, 0, kMaxByte);
        std::copy(data.begin(), data.end(), std::begin(m.data));
        item.finish();
    }
}

emu_bus_gen_config read_bus_gen(YamlSection s) {
    emu_bus_gen_config c{};
    c.source_address = s.integer<std::uint8_t>("source_address", 0, kMaxAddress);
    c.tick_ms = s.integer<std::uint32_t>("tick_ms", 1, 1000);
    c.sequence_frame_id = s.integer<std::uint32_t>("sequence_frame_id", 0, kMaxCanId);
    c.marker_frame_id = s.integer<std::uint32_t>("marker_frame_id", 0, kMaxCanId);
    if (c.sequence_frame_id == c.marker_frame_id) {
        s.fail("marker_frame_id", "same as sequence_frame_id");
    }

    YamlSection periods = s.section("periods_ms");
    c.eec1_period_ms = tick_period_or_off(periods, "eec1", c.tick_ms);
    c.ccvs_period_ms = tick_period_or_off(periods, "ccvs", c.tick_ms);
    c.vd_period_ms = tick_period_or_off(periods, "vd", c.tick_ms);
    c.sequence_period_ms = tick_period_or_off(periods, "sequence", c.tick_ms);
    periods.finish();

    YamlSection engine = s.section("engine");
    c.engine_rpm = engine.number("rpm", 1, kMaxRpm);
    c.speed_kmh = engine.number("speed_kmh", 0, kMaxSpeedKmh);
    c.ramp_ms = engine.integer<std::uint32_t>("ramp_ms", 1, kMaxPeriodMs);
    check_tick(engine, "ramp_ms", c.ramp_ms, c.tick_ms);
    c.odometer_km = engine.number("odometer_km", 0, kMaxDistanceKm);
    c.silence_delay_ms = engine.integer<std::uint32_t>("silence_delay_ms", 0, kMaxPeriodMs);
    engine.finish();

    read_messages(s, c);
    s.finish();
    return c;
}

emu_ecu_sim_config read_ecu_sim(YamlSection s) {
    emu_ecu_sim_config c{};
    c.address = s.integer<std::uint8_t>("address", 0, kMaxAddress);
    c.tachograph_address = s.integer<std::uint8_t>("tachograph_address", 0, kMaxAddress);
    if (c.address == c.tachograph_address) {
        s.fail("tachograph_address", "same as address");
    }
    c.engine_hours = s.number("engine_hours", 0, kMaxHours);
    c.hours_step_s = s.integer<std::uint32_t>("hours_step_s", 1, 86'400);
    copy_text(c.vin, ascii_text(s, "vin", EMU_VIN_MAX));
    c.answer_packet_gap_ms = period(s, "answer_packet_gap_ms");
    c.distance_km = s.number("distance_km", 0, kMaxDistanceKm);

    YamlSection ci = s.section("component_id");
    copy_text(c.component_id.make, ascii_text(ci, "make", EMU_FIELD_MAX));
    copy_text(c.component_id.model, ascii_text(ci, "model", EMU_FIELD_MAX));
    copy_text(c.component_id.serial_number, ascii_text(ci, "serial_number", EMU_FIELD_MAX));
    copy_text(c.component_id.unit_number, ascii_text(ci, "unit_number", EMU_FIELD_MAX));
    ci.finish();

    const auto software = s.texts("software_id", EMU_SOFT_IDS_MAX, EMU_FIELD_MAX);
    c.software_id_count = static_cast<std::uint8_t>(software.size());
    for (std::size_t i = 0; i < software.size(); ++i) {
        check_ascii(s, "software_id", software[i]);
        copy_text(std::span(c.software_ids)[i], software[i]);
    }

    YamlSection dm1 = s.section("dm1");
    c.dm1_period_ms = period_or_off(dm1, "period_ms");
    c.dm1_packet_gap_ms = period(dm1, "packet_gap_ms");
    c.dm1 = read_dtc_list(dm1);
    dm1.finish();

    YamlSection dm2 = s.section("dm2");
    c.dm2 = read_dtc_list(dm2);
    dm2.finish();

    YamlSection fuel = s.section("fuel");
    c.fuel_total_l = fuel.number("total_l", 0, kMaxFuelL);
    c.idle_fuel_l = fuel.number("idle_l", 0, kMaxFuelL);
    c.idle_hours = fuel.number("idle_hours", 0, kMaxHours);
    fuel.finish();

    YamlSection periods = s.section("periods_ms");
    c.tco1_period_ms = period_or_off(periods, "tco1");
    c.td_period_ms = period_or_off(periods, "td");
    c.lfe_period_ms = period_or_off(periods, "lfe");
    c.slow_period_ms = period_or_off(periods, "slow");
    periods.finish();

    s.finish();
    return c;
}

// The two programs of a bus share one wire: no identifier may be sent by
// both, nor twice by one.
void check_ids_unique(YamlSection& s, const emu_bus_config& bus) {
    std::vector<std::uint32_t> ids(EMU_SENT_IDS_MAX);
    ids.resize(emu_bus_sent_ids(&bus, ids.data(), ids.size()));
    std::set<std::uint32_t> seen;
    for (const std::uint32_t id : ids) {
        if (!seen.insert(id).second) {
            s.fail("bus_gen", "identifier " + hex_id(id) +
                                  " is sent twice on this bus (bus-gen and ecu-sim together)");
        }
    }
}

}  // namespace

int emu_config_load(const char* file, emu_config* out, char* err, size_t err_len) {
    try {
        YamlSection top = YamlSection::load(file);
        emu_config config{};
        auto buses = top.sections("buses", EMU_BUSES_MAX);
        config.bus_count = static_cast<std::uint8_t>(buses.size());
        std::set<std::string> names;
        for (std::size_t i = 0; i < buses.size(); ++i) {
            YamlSection& s = buses[i];
            emu_bus_config& bus = std::span(config.buses)[i];
            const std::string name = name_text(s, "name");
            if (!names.insert(name).second) {
                s.fail("name", "bus name '" + name + "' used twice");
            }
            copy_text(bus.name, name);
            bus.bus_gen = read_bus_gen(s.section("bus_gen"));
            bus.ecu_sim = read_ecu_sim(s.section("ecu_sim"));
            s.finish();
            check_ids_unique(s, bus);
        }
        top.finish();
        *out = config;
        return 0;
    } catch (const std::exception& e) {
        copy_text({err, err_len}, e.what());
        return -1;
    }
}

const emu_bus_config* emu_config_bus(const emu_config* config, const char* name) {
    const auto buses = std::span(config->buses).first(config->bus_count);
    const auto found = std::find_if(buses.begin(), buses.end(), [name](const emu_bus_config& bus) {
        return view(bus.name) == std::string_view(name);
    });
    return found == buses.end() ? nullptr : &*found;
}

size_t emu_bus_sent_ids(const emu_bus_config* bus, uint32_t* out, size_t cap) {
    std::vector<std::uint32_t> ids;
    const emu_bus_gen_config& gen = bus->bus_gen;
    const auto from_gen = [&](unsigned prio, std::uint32_t pgn) {
        return emu_j1939_id(prio, pgn, EMU_ADDRESS_GLOBAL, gen.source_address);
    };
    ids.push_back(gen.marker_frame_id);
    if (gen.sequence_period_ms != 0) {
        ids.push_back(gen.sequence_frame_id);
    }
    if (gen.eec1_period_ms != 0) {
        ids.push_back(from_gen(EMU_PRIO_CONTROL, EMU_PGN_EEC1));
    }
    if (gen.ccvs_period_ms != 0) {
        ids.push_back(from_gen(EMU_PRIO_DEFAULT, EMU_PGN_CCVS));
    }
    if (gen.vd_period_ms != 0) {
        ids.push_back(from_gen(EMU_PRIO_DEFAULT, EMU_PGN_VD));
    }
    for (const emu_message& m : std::span(gen.messages).first(gen.message_count)) {
        ids.push_back(m.id);
    }

    const emu_ecu_sim_config& ecu = bus->ecu_sim;
    const auto from = [](unsigned prio, std::uint32_t pgn, std::uint8_t sa) {
        return emu_j1939_id(prio, pgn, EMU_ADDRESS_GLOBAL, sa);
    };
    if (ecu.dm1_period_ms != 0) {
        // "dm1 short" sends the first code in one frame whatever the settings.
        ids.push_back(from(EMU_PRIO_DEFAULT, EMU_PGN_DM1, ecu.address));
        if (ecu.dm1.code_count > kSingleFrameCodes) {
            ids.push_back(from(EMU_PRIO_TP, EMU_PGN_TP_CM, ecu.address));
            ids.push_back(from(EMU_PRIO_TP, EMU_PGN_TP_DT, ecu.address));
        }
    }
    if (ecu.tco1_period_ms != 0) {
        ids.push_back(from(EMU_PRIO_CONTROL, EMU_PGN_TCO1, ecu.tachograph_address));
    }
    if (ecu.td_period_ms != 0) {
        ids.push_back(from(EMU_PRIO_DEFAULT, EMU_PGN_TD, ecu.tachograph_address));
    }
    if (ecu.lfe_period_ms != 0) {
        ids.push_back(from(EMU_PRIO_DEFAULT, EMU_PGN_LFE, ecu.address));
    }
    if (ecu.slow_period_ms != 0) {
        ids.push_back(from(EMU_PRIO_DEFAULT, EMU_PGN_LFC, ecu.address));
        ids.push_back(from(EMU_PRIO_DEFAULT, EMU_PGN_IO, ecu.address));
        ids.push_back(from(EMU_PRIO_DEFAULT, EMU_PGN_VDHR, ecu.address));
    }
    std::copy_n(ids.begin(), std::min(ids.size(), cap), out);
    return ids.size();
}
