#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "canlog/config.hpp"

#include <doctest.h>

#include <string>

namespace {

const char* const kValid = R"(
can:
  bitrates: [250000, 500000]
  detect_window_ms: 1000
  detect_frames: 10
  detect_j1939_only: true
  silent_timeout_ms: 3000
  tick_ms: 10
  receive_buffer_kb: 2048
  port_check_ms: 500
storage:
  log_dir: /tmp/canlog/logs
  state_dir: /tmp/canlog/state
  raw_extension: dump
  rotate_size_mb: 100
  rotate_period_s: 3600
  sync_period_ms: 1000
  queue_frames: 20000
  zstd_level: 3
  min_free_mb: 500
  space_check_period_s: 60
requests:
  source_address: 0xF9
  default_destination: 0x00
  min_interval_ms: 2000
  send_timeout_ms: 100
  confirm_timeout_ms: 100
  history: 32
  kinds:
    - name: hours
      pgns:
        - {pgn: 65253, decode: number, offset: 0, bytes: 4, scale: 0.05, unit: h}
    - name: vin
      pgns:
        - {pgn: 65260, decode: text, delimiter: "*"}
    - name: distance
      pgns:
        - {pgn: 65217, decode: number, offset: 0, bytes: 4, scale: 0.005, unit: km}
        - {pgn: 65248, decode: number, offset: 4, bytes: 4, scale: 0.125, unit: km}
time:
  set_threshold_ms: 2000
  earliest_ms: 1735689600000
  ntp_synchronized_file: /run/systemd/timesync/synchronized
  rtc_hctosys_file: /sys/class/rtc/rtc0/hctosys
stream:
  buffer_frames: 4000
  max_page_frames: 200
  j1939_database: /tmp/canlog/j1939.yaml
device:
  mode: bench
  modes:
    - name: logger-1
      record: [rec0]
      requests: [{port: req0, record: rec0}]
      generators: []
      replay: []
      ack: []
    - name: logger-2
      record: [rec0, rec1]
      requests: [{port: req0, record: rec0}]
      generators: []
      replay: []
      ack: []
    - name: generator-2
      record: []
      requests: []
      generators:
        - {bus: A, bus_gen: rec0, ecu_sim: req0, bitrate: 250000}
        - {bus: B, bus_gen: rec1, ecu_sim: req1, bitrate: 500000}
      replay: []
      ack: []
    - name: bench
      record: [rec0]
      requests: [{port: req0, record: rec0}]
      generators:
        - {bus: B, bus_gen: rec1, ecu_sim: req1, bitrate: 250000}
      replay: []
      ack: []
    - name: replay
      record: [rec0]
      requests: []
      generators: []
      replay: [{port: rec1, bitrate: 250000}]
      ack: [{port: req1, bitrate: 250000}]
  restart_ms: 100
  tx_queue_len: 100
generators:
  bus_gen: /tmp/canlog/bin/bus-gen
  ecu_sim: /tmp/canlog/bin/ecu-sim
  scenario_dir: /tmp/canlog/scenarios
  scenario: emulator
  run_dir: /tmp/canlog/emulator
  restart_delay_ms: 2000
  stop_timeout_ms: 2000
  max_command_bytes: 64
replay:
  min_speed: 0.1
  max_speed: 10
  send_timeout_ms: 100
  at_boot: []
http:
  bind: 127.0.0.1
  port: 8080
  token_file: /tmp/canlog/token
  threads: 4
  read_timeout_ms: 5000
  write_timeout_ms: 10000
  max_body_bytes: 4096
  retry_ms: 5000
  status_events: 20
)";

std::string replaced(const std::string& from, const std::string& to) {
    std::string text = kValid;
    const auto at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

std::string error_of(const std::string& yaml) {
    try {
        canlog::Config::parse(yaml, "test.yaml");
    } catch (const canlog::ConfigError& e) {
        return e.what();
    }
    return "";
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

}  // namespace

TEST_CASE("a complete file is read") {
    const auto c = canlog::Config::parse(kValid, "test.yaml");
    REQUIRE(c.can.bitrates.size() == 2);
    CHECK(c.can.bitrates[0] == 250000);
    CHECK(c.can.bitrates[1] == 500000);
    CHECK(c.can.detect_window_ms == 1000);
    CHECK(c.can.detect_frames == 10);
    CHECK(c.can.silent_timeout_ms == 3000);
    CHECK(c.can.tick_ms == 10);
    CHECK(c.can.receive_buffer_kb == 2048);
    CHECK(c.can.port_check_ms == 500);
    CHECK(c.storage.log_dir == "/tmp/canlog/logs");
    CHECK(c.storage.state_dir == "/tmp/canlog/state");
    CHECK(c.storage.rotate_size_mb == 100);
    CHECK(c.storage.rotate_period_s == 3600);
    CHECK(c.storage.sync_period_ms == 1000);
    CHECK(c.storage.queue_frames == 20000);
    CHECK(c.storage.zstd_level == 3);
    CHECK(c.storage.min_free_mb == 500);
    CHECK(c.storage.space_check_period_s == 60);
    CHECK(c.http.bind == "127.0.0.1");
    CHECK(c.http.port == 8080);
    CHECK(c.http.token_file == "/tmp/canlog/token");
}

TEST_CASE("the settings file of the repository is valid") {
    CHECK_NOTHROW(canlog::Config::load(CANLOG_DEFAULT_CONFIG));
}

TEST_CASE("a missing key is an error that names the key") {
    const auto e = error_of(replaced("  detect_frames: 10\n", ""));
    CHECK(contains(e, "can.detect_frames"));
    CHECK(contains(e, "not set"));
}

TEST_CASE("a missing section is an error") {
    const auto text = std::string(kValid);
    const auto e = error_of(text.substr(0, text.find("http:")));
    CHECK(contains(e, "http"));
}

TEST_CASE("an unknown key is an error with its line") {
    const auto e = error_of(replaced("  port: 8080\n", "  port: 8080\n  prot: 1\n"));
    CHECK(contains(e, "http.prot"));
    CHECK(contains(e, "unknown key"));
    CHECK(contains(e, "test.yaml:104"));
}

TEST_CASE("an unknown section is an error") {
    CHECK(contains(error_of(std::string(kValid) + "extra:\n  a: 1\n"), "extra"));
}

TEST_CASE("a duplicate key is an error") {
    const auto e = error_of(replaced("  port: 8080\n", "  port: 8080\n  port: 8081\n"));
    CHECK(contains(e, "http.port"));
    CHECK(contains(e, "duplicate"));
}

TEST_CASE("a wrong type is an error") {
    CHECK(contains(error_of(replaced("port: 8080", "port: http")), "integer expected"));
    CHECK(contains(error_of(replaced("port: 8080", "port: \"8080\"")), "integer expected"));
    CHECK(contains(error_of(replaced("port: 8080", "port: 80.5")), "integer expected"));
    CHECK(contains(error_of(replaced("port: 8080", "port: [8080]")), "http.port"));
    CHECK(contains(error_of(replaced("bitrates: [250000, 500000]", "bitrates: 250000")),
                   "can.bitrates"));
}

TEST_CASE("a value out of range is an error") {
    CHECK(contains(error_of(replaced("port: 8080", "port: 0")), "out of range"));
    CHECK(contains(error_of(replaced("port: 8080", "port: 65536")), "out of range"));
    CHECK(contains(error_of(replaced("zstd_level: 3", "zstd_level: 20")), "storage.zstd_level"));
    CHECK(contains(error_of(replaced("detect_frames: 10", "detect_frames: -1")), "out of range"));
    CHECK(contains(error_of(replaced("sync_period_ms: 1000", "sync_period_ms: 99999999999")),
                   "out of range"));
}

TEST_CASE("the bitrate list is checked") {
    CHECK(contains(error_of(replaced("[250000, 500000]", "[]")), "can.bitrates"));
    CHECK(contains(error_of(replaced("[250000, 500000]", "[250000, 250000]")), "duplicate"));
    // Each recording port tries them in turn, as many as given.
    CHECK(
        canlog::Config::parse(replaced("[250000, 500000]", "[125000, 250000, 500000]"), "test.yaml")
            .can.bitrates.size() == 3);
    CHECK(contains(error_of(replaced("[250000, 500000]", "[2000000]")), "can.bitrates"));
}

TEST_CASE("paths must be absolute") {
    CHECK(contains(error_of(replaced("/tmp/canlog/logs", "logs")), "storage.log_dir"));
}

TEST_CASE("an interface name longer than the kernel allows is an error") {
    CHECK(contains(error_of(replaced("record: [rec0]", "record: [interface_name_16]")),
                   "device.modes[0].record"));
}

TEST_CASE("broken YAML and a missing file are errors, not crashes") {
    CHECK(contains(error_of("can: [1, 2"), "YAML parse error"));
    CHECK(contains(error_of("just a string"), "section with keys expected"));
    CHECK_THROWS_AS(canlog::Config::load("/nonexistent/canlog.yaml"), canlog::ConfigError);
}

TEST_CASE("the reader: numbers, booleans, hexadecimal, lists of sections") {
    auto top = canlog::YamlSection::parse("a: 0x1F\nb: 12.5\nc: true\nd:\n  - {x: 1}\n  - {x: 2}\n",
                                          "r.yaml");
    CHECK(top.integer<int>("a", 0, 255) == 31);
    CHECK(top.number("b", 0, 100) == doctest::Approx(12.5));
    CHECK(top.boolean("c"));
    auto items = top.sections("d", 4);
    REQUIRE(items.size() == 2);
    CHECK(items[1].integer<int>("x", 0, 9) == 2);
    CHECK_NOTHROW(top.finish());

    const auto error = [](const char* yaml, auto read) -> std::string {
        try {
            auto section = canlog::YamlSection::parse(yaml, "r.yaml");
            read(section);
        } catch (const canlog::ConfigError& e) {
            return e.what();
        }
        return "";
    };
    using S = canlog::YamlSection;
    CHECK(contains(error("b: abc\n", [](S& s) { s.number("b", 0, 1); }), "number expected"));
    CHECK(contains(error("b: \"1.5\"\n", [](S& s) { s.number("b", 0, 2); }), "number expected"));
    CHECK(contains(error("b: 5\n", [](S& s) { s.number("b", 0, 1); }), "out of range"));
    CHECK(contains(error("b: .nan\n", [](S& s) { s.number("b", 0, 1); }), "number expected"));
    CHECK(contains(error("c: yes\n", [](S& s) { s.boolean("c"); }), "true or false"));
    CHECK(contains(error("d: []\n", [](S& s) { s.sections("d", 4); }), "list of"));
    CHECK(contains(error("d: [1]\n", [](S& s) { s.sections("d", 4); }), "d[0]"));
    CHECK(contains(error("d:\n  - {x: 1, y: 2}\n",
                         [](S& s) {
                             auto item = s.sections("d", 4).front();
                             item.integer<int>("x", 0, 9);
                             item.finish();
                         }),
                   "d[0].y"));
}

TEST_CASE("requests: kinds, PGNs and how their answers are read") {
    const auto r = canlog::Config::parse(kValid, "test.yaml").requests;
    CHECK(r.source_address == 0xF9);
    CHECK(r.default_destination == 0);
    CHECK(r.min_interval_ms == 2000);
    REQUIRE(r.kinds.size() == 3);
    CHECK(r.kinds[0].name == "hours");
    CHECK(r.kinds[0].pgns.at(0).kind == canlog::ValueKind::number);
    CHECK(r.kinds[0].pgns.at(0).scale_units == 5);
    CHECK(r.kinds[0].pgns.at(0).scale_decimals == 2);
    CHECK(r.kinds[2].pgns.at(0).scale_units == 5);
    CHECK(r.kinds[2].pgns.at(0).scale_decimals == 3);
    CHECK(r.kinds[1].pgns.at(0).kind == canlog::ValueKind::text);
    CHECK(r.kinds[1].pgns.at(0).delimiter == '*');
    REQUIRE(r.kinds[2].pgns.size() == 2);
    CHECK(r.kinds[2].pgns[1].pgn == 65248);
    CHECK(r.kinds[2].pgns[1].offset == 4);
}

TEST_CASE("requests: what cannot work is refused") {
    CHECK(contains(error_of(replaced("    - name: vin", "    - name: hours")), "already defined"));
    CHECK(contains(error_of(replaced("offset: 4, bytes: 4", "offset: 5, bytes: 4")), "8 bytes"));
    CHECK(contains(error_of(replaced("decode: text", "decode: bcd")), "number or text"));
    // A text has no scale: an extra key is an error like any other.
    CHECK(contains(error_of(replaced("delimiter: \"*\"}", "delimiter: \"*\", scale: 1}")),
                   "unknown key"));
    CHECK(contains(error_of(replaced("scale: 0.05", "scale: 0.0000000001")), "scale"));
    CHECK(contains(error_of(replaced("scale: 0.05", "scale: 999999.9999")), "scale"));
    CHECK(contains(error_of(replaced("source_address: 0xF9", "source_address: 0xFE")),
                   "source_address"));
}

TEST_CASE("device modes: roles and ports as written") {
    const auto c = canlog::Config::parse(kValid, "test.yaml");
    CHECK(c.device.mode == "bench");
    REQUIRE(c.device.modes.size() == 5);
    const canlog::ModeConfig* two = canlog::find_mode(c.device, "logger-2");
    REQUIRE(two != nullptr);
    CHECK(two->record == std::vector<std::string>{"rec0", "rec1"});
    REQUIRE(two->requests.size() == 1);
    CHECK(two->requests[0].port == "req0");
    CHECK(two->requests[0].record == "rec0");
    const canlog::ModeConfig* gen = canlog::find_mode(c.device, "generator-2");
    REQUIRE(gen != nullptr);
    CHECK(gen->record.empty());
    CHECK(gen->requests.empty());
    REQUIRE(gen->generators.size() == 2);
    CHECK(gen->generators[1].bus == "B");
    CHECK(gen->generators[1].ecu_sim == "req1");
    CHECK(gen->generators[1].bitrate == 500000);
    const canlog::ModeConfig* replay = canlog::find_mode(c.device, "replay");
    REQUIRE(replay != nullptr);
    CHECK(replay->replay.at(0).port == "rec1");
    CHECK(replay->ack.at(0).port == "req1");
    CHECK(canlog::find_mode(c.device, "field") == nullptr);
    // Each port once, in the order of the file: the numbering of the frames.
    CHECK(canlog::all_ports(c.device) == std::vector<std::string>{"rec0", "req0", "rec1", "req1"});
    CHECK(c.device.restart_ms == 100);
    CHECK(c.device.tx_queue_len == 100);
    CHECK(c.generators.scenario == "emulator");
    CHECK(c.generators.max_command_bytes == 64);
    CHECK(c.replay.max_speed == 10);
    CHECK(c.replay.at_boot.empty());
}

TEST_CASE("device modes: every key of a mode is required, unknown keys refused") {
    CHECK(contains(error_of(replaced("      record: [rec0, rec1]\n", "")), "logger-2") == false);
    CHECK(contains(error_of(replaced("      record: [rec0, rec1]\n", "")), "record"));
    CHECK(contains(error_of(replaced("      record: [rec0, rec1]\n", "")), "key not set"));
    CHECK(contains(error_of(replaced("- name: logger-1\n      record: [rec0]\n",
                                     "- name: logger-1\n      record: [rec0]\n      listen: []\n")),
                   "unknown key"));
    CHECK(contains(error_of(replaced("{bus: A, bus_gen: rec0, ecu_sim: req0, bitrate: 250000}",
                                     "{bus: A, bus_gen: rec0, ecu_sim: req0}")),
                   "bitrate"));
    CHECK(contains(error_of(replaced("  tx_queue_len: 100\n", "")), "tx_queue_len"));
}

TEST_CASE("device modes: a port has one role in a mode") {
    // Recording and requests on one port.
    CHECK(contains(error_of(replaced("requests: [{port: req0, record: rec0}]\n      generators: "
                                     "[]\n      replay: []\n      ack: []\n    - name: logger-2",
                                     "requests: [{port: rec0, record: rec0}]\n      generators: "
                                     "[]\n      replay: []\n      ack: []\n    - name: logger-2")),
                   "more than one role"));
    // A generator on a recording port.
    CHECK(
        contains(error_of(replaced(
                     "{bus: B, bus_gen: rec1, ecu_sim: req1, bitrate: 250000}\n      replay: []",
                     "{bus: B, bus_gen: rec0, ecu_sim: req1, bitrate: 250000}\n      replay: []")),
                 "more than one role"));
    // bus-gen and ecu-sim on one port.
    CHECK(contains(error_of(replaced("{bus: B, bus_gen: rec1, ecu_sim: req1, bitrate: 500000}",
                                     "{bus: B, bus_gen: rec1, ecu_sim: rec1, bitrate: 500000}")),
                   "more than one role"));
    // Replay on the acknowledging port.
    CHECK(contains(error_of(replaced("ack: [{port: req1, bitrate: 250000}]",
                                     "ack: [{port: rec1, bitrate: 250000}]")),
                   "more than one role"));
    // The same port twice in one list.
    CHECK(contains(error_of(replaced("record: [rec0, rec1]", "record: [rec0, rec0]")),
                   "more than one role"));
}

TEST_CASE("device modes: names, buses, requests and the boot mode are checked") {
    CHECK(contains(error_of(replaced("  mode: bench\n", "  mode: field\n")), "no mode"));
    CHECK(contains(error_of(replaced("- name: logger-2", "- name: logger-1")), "defined twice"));
    CHECK(contains(error_of(replaced("- name: logger-2", "- name: logger 2")), "Latin letters"));
    CHECK(contains(error_of(replaced("{bus: B, bus_gen: rec1, ecu_sim: req1, bitrate: 500000}",
                                     "{bus: A, bus_gen: rec1, ecu_sim: req1, bitrate: 500000}")),
                   "already has a generator"));
    // Requests use the bitrate of one of the mode's recording ports.
    CHECK(contains(error_of(replaced("requests: [{port: req0, record: rec0}]\n      generators: "
                                     "[]\n      replay: []\n      ack: []\n    - name: logger-2",
                                     "requests: [{port: req0, record: rec1}]\n      generators: "
                                     "[]\n      replay: []\n      ack: []\n    - name: logger-2")),
                   "not a recording port"));
    // At most one request port.
    CHECK(contains(error_of(replaced(
                       "requests: [{port: req0, record: rec0}]\n      generators: []\n      "
                       "replay: []\n      ack: []\n    - name: logger-2",
                       "requests: [{port: req0, record: rec0}, {port: req1, record: rec0}]\n      "
                       "generators: []\n      replay: []\n      ack: []\n    - name: logger-2")),
                   "list of 0 to 1"));
    CHECK(contains(error_of(replaced("max_command_bytes: 64", "max_command_bytes: 4096")),
                   "max_command_bytes"));
    CHECK(contains(error_of(replaced("scenario: emulator", "scenario: ../emulator")), "scenario"));
}

TEST_CASE("replay at boot: only in a boot mode with replay ports, onto them") {
    CHECK(contains(error_of(replaced("  at_boot: []",
                                     "  at_boot: [{file: a.dump, loop: true, speed: 1, map: []}]")),
                   "has no replay ports"));
    const std::string replay_boot = "  mode: replay\n";
    std::string yaml = replaced("  mode: bench\n", replay_boot);
    const auto at = yaml.find("  at_boot: []");
    REQUIRE(at != std::string::npos);
    const auto with = [&yaml, at](const std::string& value) {
        std::string text = yaml;
        text.replace(at, std::string("  at_boot: []").size(), value);
        return text;
    };
    const auto c = canlog::Config::parse(
        with(
            "  at_boot: [{file: a.dump.zst, loop: true, speed: 2, map: [{from: rec0, to: rec1}]}]"),
        "test.yaml");
    REQUIRE(c.replay.at_boot.size() == 1);
    CHECK(c.replay.at_boot[0].file == "a.dump.zst");
    CHECK(c.replay.at_boot[0].loop);
    CHECK(c.replay.at_boot[0].speed == 2);
    CHECK(c.replay.at_boot[0].map.at(0).to == "rec1");
    const auto error = [&with](const std::string& value) {
        try {
            canlog::Config::parse(with(value), "test.yaml");
        } catch (const canlog::ConfigError& e) {
            return std::string(e.what());
        }
        return std::string();
    };
    CHECK(contains(
        error("  at_boot: [{file: a.dump, loop: true, speed: 1, map: [{from: rec0, to: rec0}]}]"),
        "not a replay port"));
    CHECK(contains(error("  at_boot: [{file: a.dump, loop: true, speed: 50, map: []}]"), "speed"));
    CHECK(contains(error("  at_boot: [{file: ../a.dump, loop: true, speed: 1, map: []}]"),
                   "without a path"));
}

TEST_CASE("the raw extension: letters and digits, not a name the archive uses") {
    CHECK(canlog::Config::parse(kValid, "test.yaml").storage.raw_extension == "dump");
    for (const char* bad : {"raw_extension: d.mp", "raw_extension: zst", "raw_extension: tmp",
                            "raw_extension: toolongext"}) {
        INFO(bad);
        CHECK(contains(error_of(replaced("raw_extension: dump", bad)), "raw_extension"));
    }
}
