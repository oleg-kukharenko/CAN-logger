// Logger settings: every tunable value comes from one YAML file.
//
// The structures below are the schema; the rules of acceptance are those of
// YamlSection (yaml_reader.hpp).
#pragma once

#include "canlog/yaml_reader.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace canlog {

// Reception on the recording ports (each port of a mode's `record` list).
struct CanConfig {
    std::vector<std::uint32_t> bitrates;  // bit/s, tried in this order
    std::uint32_t detect_window_ms = 0;   // time on one bitrate without valid frames
    std::uint32_t detect_frames = 0;      // valid frames in a row that settle the bitrate
    bool detect_j1939_only = false;  // only plausible J1939 frames count; others are bus errors
    std::uint32_t silent_timeout_ms = 0;  // no frames for this long: the bus is silent
    std::uint32_t tick_ms = 0;            // how often the logger looks at its timeouts
    std::uint32_t receive_buffer_kb = 0;  // kernel buffer of each record socket
    std::uint32_t port_check_ms = 0;      // how often a record port is checked (up, listen-only)
};

// What the ports of a mode do. A port has one role in a mode.
struct RequestRole {
    std::string port;    // brought up able to transmit only for the window of a request
    std::string record;  // the recording port whose bitrate the requests use
};

// bus-gen and ecu-sim playing bus `bus` of the scenario file.
struct GeneratorRole {
    std::string bus;
    std::string bus_gen;  // port of bus-gen
    std::string ecu_sim;  // port of ecu-sim
    std::uint32_t bitrate = 0;
};

// A port that transmits (replay) or only acknowledges (ack), in normal mode.
struct PortRole {
    std::string port;
    std::uint32_t bitrate = 0;
};

struct ModeConfig {
    std::string name;
    std::vector<std::string> record;    // listen-only, one receiver each
    std::vector<RequestRole> requests;  // at most one
    std::vector<GeneratorRole> generators;
    std::vector<PortRole> replay;
    std::vector<PortRole> ack;
};

// Every port of the mode, roles in the order above.
std::vector<std::string> mode_ports(const ModeConfig& mode);

// One replay: a recording of this logger played onto the replay ports.
struct ReplayMap {
    std::string from;  // interface named in the recording
    std::string to;    // replay port of the mode
};

struct ReplayStart {
    std::string file;  // name of a log file in storage.log_dir
    bool loop = false;
    double speed = 1;
    std::vector<ReplayMap> map;  // empty: recorded interfaces to the replay ports, in order
};

struct DeviceConfig {
    std::string mode;  // at boot
    std::vector<ModeConfig> modes;
    // Ports brought up able to transmit by the logger (generators, replay, ack).
    std::uint32_t restart_ms = 0;    // bus-off recovery of the controller
    std::uint32_t tx_queue_len = 0;  // frames the kernel queues for the controller
};

// The mode of that name; nothing when there is none.
const ModeConfig* find_mode(const DeviceConfig& device, const std::string& name);
// Every port of every mode, each once, in the order of the file: the stable
// numbering of the ports (CanRecord::port).
std::vector<std::string> all_ports(const DeviceConfig& device);

// The bench generators (bus-gen and ecu-sim), started and watched by the logger.
struct GeneratorsConfig {
    std::filesystem::path bus_gen;  // programs
    std::filesystem::path ecu_sim;
    std::filesystem::path
        scenario_dir;               // scenario files NAME.yaml (format of config/emulator.yaml)
    std::string scenario;           // at boot
    std::filesystem::path run_dir;  // control FIFOs and output of the programs
    std::uint32_t restart_delay_ms = 0;   // a program that ended is started again after this
    std::uint32_t stop_timeout_ms = 0;    // SIGTERM, then SIGKILL after this
    std::uint32_t max_command_bytes = 0;  // of a FIFO command (POST /emulator)
};

struct ReplayConfig {
    double min_speed = 0;
    double max_speed = 0;
    std::uint32_t send_timeout_ms = 0;  // a frame waits this long for room in the controller
    std::vector<ReplayStart> at_boot;   // at most one: started when the boot mode has replay ports
};

struct StorageConfig {
    std::filesystem::path log_dir;
    std::filesystem::path state_dir;
    std::string raw_extension;  // of the raw log files, without the dot ("dump")
    std::uint32_t rotate_size_mb = 0;
    std::uint32_t rotate_period_s = 0;
    std::uint32_t sync_period_ms = 0;  // fdatasync period of the open file
    std::uint32_t queue_frames = 0;    // frames that may wait for the disk; more are lost
    int zstd_level = 0;
    std::uint32_t min_free_mb = 0;           // below this the oldest compressed files are removed
    std::uint32_t space_check_period_s = 0;  // and after every rotation
};

// How the answer of one PGN becomes a value.
enum class ValueKind : std::uint8_t {
    number,  // little-endian unsigned integer of `bytes` bytes at `offset`, times `scale`
    text,    // ASCII up to `delimiter` or the end
};

struct RequestPgn {
    std::uint32_t pgn = 0;
    ValueKind kind = ValueKind::number;
    std::uint32_t offset = 0;  // number
    std::uint32_t bytes = 0;   // number
    // number: the scale as scale_units / 10^scale_decimals (0.05 = 5 / 10^2),
    // so values are computed exactly.
    std::uint32_t scale_units = 0;
    int scale_decimals = 0;
    std::string unit;    // number
    char delimiter = 0;  // text
};

// One kind of request ("hours"): its PGNs are tried in order until one is
// answered.
struct RequestKind {
    std::string name;
    std::vector<RequestPgn> pgns;
};

struct RequestsConfig {
    std::uint8_t source_address = 0;       // of the logger on the bus
    std::uint8_t default_destination = 0;  // 0xFF: broadcast
    std::uint32_t min_interval_ms = 0;     // between two requests of any kind
    std::uint32_t send_timeout_ms = 0;     // a frame waits this long for room in the controller
    std::uint32_t confirm_timeout_ms = 0;  // own frames must leave the controller within this
    std::uint32_t history = 0;             // results kept for GET /request/{id}
    std::vector<RequestKind> kinds;
};

// The Pi's clock and the phone's.
struct TimeConfig {
    std::uint32_t set_threshold_ms = 0;  // differ more, and the Pi's clock is not set: set it
    std::int64_t earliest_ms = 0;        // a phone time before this is not believed
    std::filesystem::path ntp_synchronized_file;  // present: the clock is synchronized by NTP
    std::filesystem::path rtc_hctosys_file;       // "1": the clock was set from the RTC at boot
};

// The live stream of frames (GET /frames) and the statistics of the bus.
struct StreamConfig {
    std::uint32_t buffer_frames = 0;       // the newest frames kept for the stream
    std::uint32_t max_page_frames = 0;     // frames in one answer at most
    std::filesystem::path j1939_database;  // its PGNs make a frame "recognized"
};

struct HttpConfig {
    std::string bind;
    std::uint16_t port = 0;
    std::filesystem::path token_file;  // one line: the token of X-Token
    std::uint32_t threads = 0;         // requests served at the same time
    std::uint32_t read_timeout_ms = 0;
    std::uint32_t write_timeout_ms = 0;
    std::uint32_t max_body_bytes = 0;  // of a request
    std::uint32_t retry_ms = 0;        // the port could not be taken: try again after this
    std::uint32_t status_events = 0;   // the last events of the logger in GET /status
};

struct Config {
    CanConfig can;
    StorageConfig storage;
    RequestsConfig requests;
    TimeConfig time;
    StreamConfig stream;
    DeviceConfig device;
    GeneratorsConfig generators;
    ReplayConfig replay;
    HttpConfig http;

    // Both throw ConfigError. `origin` is the name shown in error messages.
    static Config load(const std::filesystem::path& file);
    static Config parse(std::string_view yaml, std::string_view origin);
};

}  // namespace canlog
