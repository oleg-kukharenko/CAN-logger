#include "canlog/config.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <utility>

namespace canlog {
namespace {

// Limits of the values themselves; which value to use is the file's business.
constexpr std::size_t kMaxInterfaceName = 15;  // IFNAMSIZ - 1
constexpr std::size_t kMaxBitrates = 8;
constexpr std::int64_t kMaxBitrate = 1'000'000;  // classic CAN
constexpr std::size_t kMaxModes = 16;
constexpr std::size_t kMaxPortsPerRole = 8;
constexpr std::size_t kMaxRequestPorts = 1;  // one requester
constexpr std::size_t kMaxBusName = 16;
constexpr std::int64_t kMaxTxQueue = 10'000;
constexpr double kSpeedLimit = 1000;
constexpr std::size_t kMaxFileName = 255;
constexpr std::int64_t kTickMaxMs = 1000;  // the receive loop must stay responsive
constexpr std::int64_t kReceiveBufferMaxKb = 1024LL * 1024LL;  // fits the int of setsockopt
constexpr int kZstdLevelMin = 1;
constexpr int kZstdLevelMax = 19;

constexpr std::int64_t kU32Max = std::numeric_limits<std::uint32_t>::max();

// J1939: what the protocol allows, not what to use.
constexpr std::int64_t kPgnMax = 0x3FFFF;
constexpr std::int64_t kAddressMax = 0xFD;  // 0xFE is the null address, 0xFF everyone
constexpr std::int64_t kDestinationMax = 0xFF;
constexpr std::size_t kMaxRequestPgns = 8;   // the whitelist of libj1939req
constexpr std::int64_t kFrameBytes = 8;      // a number is read from a single-frame answer
constexpr std::int64_t kNumberBytesMax = 4;  // fits 32 bits
constexpr std::size_t kMaxKinds = 16;
constexpr std::size_t kMaxNameLength = 32;
constexpr std::size_t kMaxUnitLength = 16;
constexpr std::int64_t kMaxHistory = 1024;
constexpr std::int64_t kMaxHttpThreads = 64;
constexpr std::size_t kMaxExtensionLength = 8;
constexpr std::int64_t kMaxStreamFrames = 1'000'000;
constexpr std::int64_t kMaxEmulatorCommand = 512;     // PIPE_BUF: one write, never interleaved
constexpr std::int64_t kEarliestMax = 4102444800000;  // 2100-01-01: beyond it, a typo
constexpr int kScaleMaxDecimals = 9;
constexpr double kScaleMin = 1e-9;
constexpr double kScaleMax = 1e6;
constexpr double kScaleTolerance = 1e-9;
constexpr double kDecimalBase = 10;

CanConfig read_can(YamlSection s) {
    CanConfig c;
    c.bitrates = s.integers<std::uint32_t>("bitrates", kMaxBitrates, 1, kMaxBitrate);
    c.detect_window_ms = s.integer<std::uint32_t>("detect_window_ms", 1, kU32Max);
    c.detect_frames = s.integer<std::uint32_t>("detect_frames", 1, 255);
    c.detect_j1939_only = s.boolean("detect_j1939_only");
    c.silent_timeout_ms = s.integer<std::uint32_t>("silent_timeout_ms", 1, kU32Max);
    c.tick_ms = s.integer<std::uint32_t>("tick_ms", 1, kTickMaxMs);
    c.receive_buffer_kb = s.integer<std::uint32_t>("receive_buffer_kb", 1, kReceiveBufferMaxKb);
    c.port_check_ms = s.integer<std::uint32_t>("port_check_ms", 1, kU32Max);
    s.finish();
    return c;
}

StorageConfig read_storage(YamlSection s) {
    StorageConfig c;
    c.log_dir = s.absolute_path("log_dir");
    c.state_dir = s.absolute_path("state_dir");
    c.raw_extension = s.text("raw_extension", kMaxExtensionLength);
    if (!std::all_of(c.raw_extension.begin(), c.raw_extension.end(),
                     [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) != 0; }) ||
        c.raw_extension == "zst" || c.raw_extension == "sha256" || c.raw_extension == "tmp") {
        s.fail("raw_extension", "Latin letters and digits only, and not zst, sha256 or tmp");
    }
    c.rotate_size_mb = s.integer<std::uint32_t>("rotate_size_mb", 1, kU32Max);
    c.rotate_period_s = s.integer<std::uint32_t>("rotate_period_s", 1, kU32Max);
    c.sync_period_ms = s.integer<std::uint32_t>("sync_period_ms", 1, kU32Max);
    c.queue_frames = s.integer<std::uint32_t>("queue_frames", 1, kU32Max);
    c.zstd_level = s.integer<int>("zstd_level", kZstdLevelMin, kZstdLevelMax);
    c.min_free_mb = s.integer<std::uint32_t>("min_free_mb", 0, kU32Max);
    c.space_check_period_s = s.integer<std::uint32_t>("space_check_period_s", 1, kU32Max);
    s.finish();
    return c;
}

// 0.05 -> 5 / 10^2. The units fit 32 bits, so that a 32-bit raw value
// times the units fits 64.
void read_scale(YamlSection& s, RequestPgn& p) {
    const double scale = s.number("scale", kScaleMin, kScaleMax);
    double power = 1;
    for (int decimals = 0; decimals <= kScaleMaxDecimals; ++decimals) {
        const double units = scale * power;
        if (std::abs(units - std::round(units)) < kScaleTolerance * power) {
            if (units > static_cast<double>(kU32Max)) {
                break;
            }
            p.scale_units = static_cast<std::uint32_t>(std::llround(units));
            p.scale_decimals = decimals;
            return;
        }
        power *= kDecimalBase;
    }
    s.fail("scale", "too many significant digits: at most nine, and after the point at most " +
                        std::to_string(kScaleMaxDecimals));
}

RequestPgn read_request_pgn(YamlSection s) {
    RequestPgn p;
    p.pgn = s.integer<std::uint32_t>("pgn", 0, kPgnMax);
    const std::string decode = s.text("decode", kMaxNameLength);
    if (decode == "number") {
        p.kind = ValueKind::number;
        p.offset = s.integer<std::uint32_t>("offset", 0, kFrameBytes - 1);
        p.bytes = s.integer<std::uint32_t>("bytes", 1, kNumberBytesMax);
        if (p.offset + p.bytes > kFrameBytes) {
            s.fail("bytes", "the field goes past the 8 bytes of the frame");
        }
        read_scale(s, p);
        p.unit = s.text("unit", kMaxUnitLength);
    } else if (decode == "text") {
        p.kind = ValueKind::text;
        const std::string delimiter = s.text("delimiter", 1);
        p.delimiter = delimiter.front();
    } else {
        s.fail("decode", "number or text expected");
    }
    s.finish();
    return p;
}

RequestsConfig read_requests(YamlSection s) {
    RequestsConfig c;
    c.source_address = s.integer<std::uint8_t>("source_address", 0, kAddressMax);
    c.default_destination = s.integer<std::uint8_t>("default_destination", 0, kDestinationMax);
    c.min_interval_ms = s.integer<std::uint32_t>("min_interval_ms", 1, kU32Max);
    c.send_timeout_ms = s.integer<std::uint32_t>("send_timeout_ms", 1, kU32Max);
    c.confirm_timeout_ms = s.integer<std::uint32_t>("confirm_timeout_ms", 1, kU32Max);
    c.history = s.integer<std::uint32_t>("history", 1, kMaxHistory);
    std::set<std::string> names;
    std::set<std::uint32_t> pgns;
    for (YamlSection k : s.sections("kinds", kMaxKinds)) {
        RequestKind kind;
        kind.name = k.text("name", kMaxNameLength);
        if (!names.insert(kind.name).second) {
            k.fail("name", "request kind \"" + kind.name + "\" already defined");
        }
        for (const YamlSection& p : k.sections("pgns", kMaxRequestPgns)) {
            kind.pgns.push_back(read_request_pgn(p));
            pgns.insert(kind.pgns.back().pgn);
        }
        k.finish();
        c.kinds.push_back(std::move(kind));
    }
    if (pgns.size() > kMaxRequestPgns) {
        s.fail("kinds", "more than " + std::to_string(kMaxRequestPgns) + " distinct PGNs");
    }
    s.finish();
    return c;
}

TimeConfig read_time(YamlSection s) {
    TimeConfig c;
    c.set_threshold_ms = s.integer<std::uint32_t>("set_threshold_ms", 1, kU32Max);
    c.earliest_ms = s.integer<std::int64_t>("earliest_ms", 0, kEarliestMax);
    c.ntp_synchronized_file = s.absolute_path("ntp_synchronized_file");
    c.rtc_hctosys_file = s.absolute_path("rtc_hctosys_file");
    s.finish();
    return c;
}

StreamConfig read_stream(YamlSection s) {
    StreamConfig c;
    c.buffer_frames = s.integer<std::uint32_t>("buffer_frames", 1, kMaxStreamFrames);
    c.max_page_frames = s.integer<std::uint32_t>("max_page_frames", 1, kMaxStreamFrames);
    c.j1939_database = s.absolute_path("j1939_database");
    s.finish();
    return c;
}

bool valid_name(const std::string& name) {
    return std::all_of(name.begin(), name.end(), [](char ch) {
        return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '-' || ch == '_';
    });
}

std::string port(YamlSection& s, const std::string& key) {
    return s.text(key, kMaxInterfaceName);
}

std::uint32_t bitrate(YamlSection& s) {
    return s.integer<std::uint32_t>("bitrate", 1, kMaxBitrate);
}

std::vector<PortRole> read_port_roles(YamlSection& s, const std::string& key) {
    std::vector<PortRole> roles;
    for (YamlSection r : s.sections(key, 0, kMaxPortsPerRole)) {
        roles.push_back({.port = port(r, "port"), .bitrate = bitrate(r)});
        r.finish();
    }
    return roles;
}

ModeConfig read_mode(YamlSection s) {
    ModeConfig m;
    m.name = s.text("name", kMaxNameLength);
    if (!valid_name(m.name)) {
        s.fail("name", "Latin letters, digits, '-' and '_' only");
    }
    m.record = s.texts("record", 0, kMaxPortsPerRole, kMaxInterfaceName);
    for (YamlSection r : s.sections("requests", 0, kMaxRequestPorts)) {
        RequestRole role{.port = port(r, "port"), .record = port(r, "record")};
        if (std::find(m.record.begin(), m.record.end(), role.record) == m.record.end()) {
            r.fail("record", "\"" + role.record + "\" is not a recording port of the mode");
        }
        r.finish();
        m.requests.push_back(std::move(role));
    }
    std::set<std::string> buses;
    for (YamlSection g : s.sections("generators", 0, kMaxPortsPerRole)) {
        GeneratorRole role;
        role.bus = g.text("bus", kMaxBusName);
        if (!valid_name(role.bus)) {
            g.fail("bus", "Latin letters, digits, '-' and '_' only");
        }
        if (!buses.insert(role.bus).second) {
            g.fail("bus", "bus \"" + role.bus + "\" already has a generator in this mode");
        }
        role.bus_gen = port(g, "bus_gen");
        role.ecu_sim = port(g, "ecu_sim");
        role.bitrate = bitrate(g);
        g.finish();
        m.generators.push_back(std::move(role));
    }
    m.replay = read_port_roles(s, "replay");
    m.ack = read_port_roles(s, "ack");
    std::set<std::string> seen;
    for (const std::string& p : mode_ports(m)) {
        if (!seen.insert(p).second) {
            s.fail("name", "mode " + m.name + ": port " + p +
                               " has more than one role (a port does one thing in a mode)");
        }
    }
    s.finish();
    return m;
}

DeviceConfig read_device(YamlSection s) {
    DeviceConfig c;
    c.mode = s.text("mode", kMaxNameLength);
    std::set<std::string> names;
    for (const YamlSection& m : s.sections("modes", kMaxModes)) {
        c.modes.push_back(read_mode(m));
        if (!names.insert(c.modes.back().name).second) {
            s.fail("modes", "mode " + c.modes.back().name + " defined twice");
        }
    }
    if (!names.contains(c.mode)) {
        s.fail("mode", "no mode \"" + c.mode + "\" in device.modes");
    }
    c.restart_ms = s.integer<std::uint32_t>("restart_ms", 0, kU32Max);
    c.tx_queue_len = s.integer<std::uint32_t>("tx_queue_len", 1, kMaxTxQueue);
    s.finish();
    return c;
}

GeneratorsConfig read_generators(YamlSection s) {
    GeneratorsConfig c;
    c.bus_gen = s.absolute_path("bus_gen");
    c.ecu_sim = s.absolute_path("ecu_sim");
    c.scenario_dir = s.absolute_path("scenario_dir");
    c.scenario = s.text("scenario", kMaxNameLength);
    if (!valid_name(c.scenario)) {
        s.fail("scenario", "Latin letters, digits, '-' and '_' only (the file NAME.yaml)");
    }
    c.run_dir = s.absolute_path("run_dir");
    c.restart_delay_ms = s.integer<std::uint32_t>("restart_delay_ms", 1, kU32Max);
    c.stop_timeout_ms = s.integer<std::uint32_t>("stop_timeout_ms", 1, kU32Max);
    c.max_command_bytes = s.integer<std::uint32_t>("max_command_bytes", 1, kMaxEmulatorCommand);
    s.finish();
    return c;
}

ReplayStart read_replay_start(YamlSection s, double min_speed, double max_speed) {
    ReplayStart r;
    r.file = s.text("file", kMaxFileName);
    if (r.file.find('/') != std::string::npos) {
        s.fail("file", "a file name of the log directory, without a path");
    }
    r.loop = s.boolean("loop");
    r.speed = s.number("speed", min_speed, max_speed);
    for (YamlSection m : s.sections("map", 0, kMaxPortsPerRole)) {
        r.map.push_back({.from = port(m, "from"), .to = port(m, "to")});
        m.finish();
    }
    s.finish();
    return r;
}

ReplayConfig read_replay(YamlSection s) {
    ReplayConfig c;
    c.min_speed = s.number("min_speed", 1.0 / kSpeedLimit, kSpeedLimit);
    c.max_speed = s.number("max_speed", c.min_speed, kSpeedLimit);
    c.send_timeout_ms = s.integer<std::uint32_t>("send_timeout_ms", 1, kU32Max);
    for (const YamlSection& r : s.sections("at_boot", 0, 1)) {
        c.at_boot.push_back(read_replay_start(r, c.min_speed, c.max_speed));
    }
    s.finish();
    return c;
}

HttpConfig read_http(YamlSection s) {
    HttpConfig c;
    c.bind = s.text("bind", 253);
    c.port = s.integer<std::uint16_t>("port", 1, 65535);
    c.token_file = s.absolute_path("token_file");
    c.threads = s.integer<std::uint32_t>("threads", 1, kMaxHttpThreads);
    c.read_timeout_ms = s.integer<std::uint32_t>("read_timeout_ms", 1, kU32Max);
    c.write_timeout_ms = s.integer<std::uint32_t>("write_timeout_ms", 1, kU32Max);
    c.max_body_bytes = s.integer<std::uint32_t>("max_body_bytes", 1, kU32Max);
    c.retry_ms = s.integer<std::uint32_t>("retry_ms", 1, kU32Max);
    c.status_events = s.integer<std::uint32_t>("status_events", 1, 1000);
    s.finish();
    return c;
}

// The replay started at boot plays onto the replay ports of the boot mode.
void check_replay_at_boot(const Config& config, YamlSection& replay) {
    if (config.replay.at_boot.empty()) {
        return;
    }
    const ModeConfig& mode = *find_mode(config.device, config.device.mode);
    if (mode.replay.empty()) {
        replay.fail("at_boot", "the boot mode " + mode.name + " has no replay ports");
    }
    for (const ReplayMap& m : config.replay.at_boot.front().map) {
        if (std::none_of(mode.replay.begin(), mode.replay.end(),
                         [&m](const PortRole& r) { return r.port == m.to; })) {
            replay.fail("at_boot",
                        "map: " + m.to + " is not a replay port of the boot mode " + mode.name);
        }
    }
}

Config read_config(YamlSection top) {
    Config config;
    config.can = read_can(top.section("can"));
    config.storage = read_storage(top.section("storage"));
    config.requests = read_requests(top.section("requests"));
    config.time = read_time(top.section("time"));
    config.stream = read_stream(top.section("stream"));
    config.device = read_device(top.section("device"));
    config.generators = read_generators(top.section("generators"));
    YamlSection replay = top.section("replay");
    config.replay = read_replay(replay);
    check_replay_at_boot(config, replay);
    config.http = read_http(top.section("http"));
    top.finish();
    return config;
}

}  // namespace

std::vector<std::string> mode_ports(const ModeConfig& mode) {
    std::vector<std::string> result = mode.record;
    for (const auto& r : mode.requests) {
        result.push_back(r.port);
    }
    for (const auto& g : mode.generators) {
        result.push_back(g.bus_gen);
        result.push_back(g.ecu_sim);
    }
    for (const auto& r : mode.replay) {
        result.push_back(r.port);
    }
    for (const auto& a : mode.ack) {
        result.push_back(a.port);
    }
    return result;
}

const ModeConfig* find_mode(const DeviceConfig& device, const std::string& name) {
    const auto it = std::find_if(device.modes.begin(), device.modes.end(),
                                 [&name](const ModeConfig& m) { return m.name == name; });
    return it == device.modes.end() ? nullptr : &*it;
}

std::vector<std::string> all_ports(const DeviceConfig& device) {
    std::vector<std::string> result;
    for (const auto& m : device.modes) {
        for (const auto& p : mode_ports(m)) {
            if (std::find(result.begin(), result.end(), p) == result.end()) {
                result.push_back(p);
            }
        }
    }
    return result;
}

Config Config::parse(std::string_view yaml, std::string_view origin) {
    return read_config(YamlSection::parse(yaml, origin));
}

Config Config::load(const std::filesystem::path& file) {
    return read_config(YamlSection::load(file));
}

}  // namespace canlog
