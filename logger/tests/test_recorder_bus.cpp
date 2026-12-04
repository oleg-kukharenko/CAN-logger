// The whole canlog-recorder on a virtual CAN bus, with the settings of the
// repository (interface, directories and rotation size replaced): what is on
// the bus must be in the files, frame for frame.
//
// The interfaces come from the environment (CANLOG_TEST_CAN_IF and
// CANLOG_TEST_REQUEST_IF); the CI gate creates them. Labelled "vcan" in CTest.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "sha256.hpp"
#include "support/can_bus.hpp"
#include "support/emulator.hpp"
#include "support/process.hpp"
#include "sys/child_process.hpp"

#include <httplib.h>
#include <linux/can.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <zstd.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <memory>
#include <regex>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using std::chrono::milliseconds;
using support::Bus;
using support::Data;

const std::string kInterface = support::require_env("CANLOG_TEST_CAN_IF");
const std::string kRequestInterface = support::require_env("CANLOG_TEST_REQUEST_IF");
const std::string kInterface2 = support::require_env("CANLOG_TEST_CAN_IF2");
const std::string kInterface3 = support::require_env("CANLOG_TEST_CAN_IF3");
const std::string kReplayInterface = support::require_env("CANLOG_TEST_REPLAY_IF");
const std::string kReplayPeer = support::require_env("CANLOG_TEST_REPLAY_PEER_IF");

// The modes of the tests, on the interfaces of the CI gate: the device
// section of the repository's settings is replaced by this.
std::string test_device(const std::string& boot_mode) {
    const std::string request = "[{port: " + kRequestInterface + ", record: " + kInterface + "}]";
    return "device:\n"
           "  mode: " +
           boot_mode +
           "\n"
           "  modes:\n"
           "    - {name: logger-1, record: [" +
           kInterface + "], requests: " + request +
           ", generators: [], replay: [], ack: []}\n"
           "    - {name: logger-2, record: [" +
           kInterface + ", " + kInterface2 + "], requests: " + request +
           ", generators: [], replay: [], ack: []}\n"
           "    - {name: generator, record: [], requests: [], generators: [{bus: B, bus_gen: " +
           kInterface2 + ", ecu_sim: " + kInterface3 +
           ", bitrate: 250000}], replay: [], ack: []}\n"
           "    - {name: replay, record: [" +
           kReplayPeer +
           "], requests: [], generators: [], "
           "replay: [{port: " +
           kReplayInterface +
           ", bitrate: 250000}], ack: []}\n"
           "  restart_ms: 100\n"
           "  tx_queue_len: 100\n\n";
}

std::string decompressed(const std::string& compressed) {
    // The recorder streams: the frame header does not hold the size.
    std::string out;
    std::string chunk(ZSTD_DStreamOutSize(), '\0');
    const std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> context(ZSTD_createDCtx(),
                                                                       &ZSTD_freeDCtx);
    ZSTD_inBuffer in{compressed.data(), compressed.size(), 0};
    std::size_t left = 1;
    while (in.pos < in.size) {
        ZSTD_outBuffer piece{chunk.data(), chunk.size(), 0};
        left = ZSTD_decompressStream(context.get(), &piece, &in);
        REQUIRE(ZSTD_isError(left) == 0U);
        out.append(chunk.data(), piece.pos);
    }
    REQUIRE(left == 0);  // the frame is complete
    return out;
}

// A TCP port nobody listens on right now (the kernel's choice).
std::uint16_t free_port() {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    REQUIRE(fd >= 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof address;
    REQUIRE(::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof address) == 0);
    REQUIRE(::getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length) == 0);
    ::close(fd);
    return ntohs(address.sin_port);
}

const std::string kToken = "test-token";

// The frames that settle the bitrate after a start (Recorder::warm_up).
constexpr std::uint32_t kWarmUpId = 0x18FEEFF1;

std::string sha256_hex(const std::string& data) {
    canlog::Sha256 sha;
    sha.update(std::as_bytes(std::span(data.data(), data.size())));
    return canlog::Sha256::hex(sha.finish());
}

// One recorder with its own directories. `settings` replace those of the
// repository.
using Settings = std::map<std::string, std::string>;  // key: value

class Recorder {
public:
    explicit Recorder(const Settings& settings = {}, const std::string& boot_mode = "logger-1")
        : record_interface_(boot_mode == "replay" ? kReplayPeer : kInterface) {
        std::string yaml = support::read_file(CANLOG_DEFAULT_CONFIG);
        const auto set = [&yaml](const std::string& key, const std::string& value) {
            const std::regex line("(\n  " + key + R"(:) *[^\s#]+)");
            REQUIRE(std::regex_search(yaml, line));
            yaml = std::regex_replace(yaml, line, "$1 " + value);
        };
        set("log_dir", logs().string());
        set("state_dir", (dir_.path() / "state").string());
        set("bind", "127.0.0.1");
        set("port", std::to_string(port_));
        set("token_file", (dir_.path() / "token").string());
        std::ofstream(dir_.path() / "token") << kToken << "\n";
        const auto device = yaml.find("\ndevice:\n");
        const auto generators = yaml.find("\ngenerators:");
        REQUIRE(device != std::string::npos);
        REQUIRE(generators != std::string::npos);
        yaml.replace(device + 1, generators - device, test_device(boot_mode));
        set("bus_gen", EMU_BUS_GEN);
        set("ecu_sim", EMU_ECU_SIM);
        std::filesystem::create_directories(dir_.path() / "scenarios");
        std::filesystem::copy_file(EMU_DEFAULT_CONFIG, dir_.path() / "scenarios" / "emulator.yaml");
        set("scenario_dir", (dir_.path() / "scenarios").string());
        set("run_dir", (dir_.path() / "run").string());
        set("j1939_database", CANLOG_J1939_DATABASE);
        for (const auto& [key, value] : settings) {
            set(key, value);
        }
        std::ofstream(config()) << yaml;
        std::smatch frames;
        REQUIRE(std::regex_search(yaml, frames, std::regex(R"(\n  detect_frames: *(\d+))")));
        detect_frames_ = std::stoi(frames[1].str());
    }

    // Ready when the first file is there and its header is written, and the
    // bitrate is found (warm_up).
    void start() {
        process_ = std::make_unique<support::Process>(CANLOG_RECORDER, config(), output());
        REQUIRE(support::wait_until(milliseconds(5000), [this] { return !files().empty(); }));
        warm_up();
    }

    // A recorder that was stopped from the phone makes no file: ready when
    // its HTTP API answers and the bitrate is found.
    // A mode that records nothing: ready when the HTTP API answers.
    void start_idle() {
        process_ = std::make_unique<support::Process>(CANLOG_RECORDER, config(), output());
        const auto client = api();
        REQUIRE(
            support::wait_until(milliseconds(5000), [&client] { return client->Get("/status"); }));
    }

    void start_without_file() {
        process_ = std::make_unique<support::Process>(CANLOG_RECORDER, config(), output());
        warm_up();
    }

    // Frames before the bitrate is found are not recorded: frames_to_detect()
    // frames of kWarmUpId settle it, and none of them is in the log. The
    // cases then see only their own frames.
    void warm_up() const {
        const auto client = api();
        const auto bitrate = [&client] {
            const auto reply = client->Get("/status");
            return reply ? nlohmann::json::parse(reply->body)["buses"][0]["bitrate"].get<int>()
                         : -1;
        };
        REQUIRE(support::wait_until(milliseconds(5000), [&] { return bitrate() >= 0; }));
        const Bus bus(record_interface_);
        for (int n = 0; n < frames_to_detect() && bitrate() == 0; ++n) {
            bus.send(kWarmUpId, {});
        }
        REQUIRE(support::wait_until(milliseconds(3000), [&] { return bitrate() > 0; }));
    }

    // A frame counts after another plausible one: the first only primes
    // the run, then the settings' detect_frames settle the bitrate.
    [[nodiscard]] int frames_to_detect() const {
        return detect_frames_ + 1;
    }

    // Clean stop; the exit status must be 0. Otherwise the recorder's own
    // output (and a sanitizer's report) goes with the failure.
    void stop() {
        const int status = process_->stop(SIGTERM);
        process_.reset();
        INFO("signal " << (WIFSIGNALED(status) ? WTERMSIG(status) : 0) << ", recorder output:\n"
                       << support::read_file(output()));
        REQUIRE(WIFEXITED(status));
        REQUIRE(WEXITSTATUS(status) == 0);
    }

    void kill() {
        static_cast<void>(process_->stop(SIGKILL));
        process_.reset();
    }

    [[nodiscard]] std::filesystem::path logs() const {
        return dir_.path() / "logs";
    }

    // Names of the .log files, whether still as they are or compressed.
    [[nodiscard]] std::vector<std::string> files() const {
        std::vector<std::string> names;
        for (const std::string& name : entries()) {
            if (name.find('_') == std::string::npos) {
                continue;  // not a file of the logger (a test's own)
            }
            if (name.ends_with(".dump")) {
                names.push_back(name);
            } else if (name.ends_with(".dump.zst")) {
                names.push_back(name.substr(0, name.size() - 4));
            }
        }
        // Session and part order the files, not the time in the name.
        std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
            return a.substr(a.find('_')) < b.substr(b.find('_'));
        });
        return names;
    }

    // Everything in the log directory.
    [[nodiscard]] std::vector<std::string> entries() const {
        std::vector<std::string> names;
        if (std::filesystem::exists(logs())) {
            for (const auto& entry : std::filesystem::directory_iterator(logs())) {
                names.push_back(entry.path().filename().string());
            }
        }
        return names;
    }

    [[nodiscard]] bool has(const std::string& name) const {
        return std::filesystem::exists(logs() / name);
    }

    // Of a .log file, compressed or not.
    [[nodiscard]] std::string text(const std::string& file) const {
        if (has(file)) {
            return support::read_file(logs() / file);
        }
        return decompressed(support::read_file(logs() / (file + ".zst")));
    }

    [[nodiscard]] std::vector<std::string> lines(const std::string& file) const {
        std::istringstream text(this->text(file));
        std::vector<std::string> result;
        for (std::string line; std::getline(text, line);) {
            result.push_back(line);
        }
        return result;
    }

    [[nodiscard]] std::filesystem::path run_dir() const {
        return dir_.path() / "run";
    }

    // A client of the recorder's HTTP API, with the token.
    [[nodiscard]] std::unique_ptr<httplib::Client> api() const {
        auto client = std::make_unique<httplib::Client>("127.0.0.1", port_);
        client->set_default_headers({{"X-Token", kToken}});
        return client;
    }

    [[nodiscard]] std::string output() const {
        return (dir_.path() / "recorder.log").string();
    }

private:
    [[nodiscard]] std::filesystem::path config() const {
        return dir_.path() / "canlog.yaml";
    }

    std::string record_interface_;  // the first recording port of the boot mode
    std::uint16_t port_ = free_port();
    int detect_frames_ = 0;
    support::TempDir dir_{"canlog_rec_"};
    std::unique_ptr<support::Process> process_;
};

// "ID#DATA" of a frame line, "" for a marker.
std::string frame_of(const std::string& line) {
    return line.front() == '(' ? line.substr(line.rfind(' ') + 1) : "";
}

std::string marker_of(const std::string& line) {
    static const std::regex marker(R"(# \(\d{10}\.\d{6}\) canlog (.*))");
    std::smatch match;
    return std::regex_match(line, match, marker) ? match[1].str() : "";
}

double time_of(const std::string& line) {
    return std::stod(line.substr(line.find('(') + 1));
}

bool has_marker(const std::vector<std::string>& lines, const std::string& start) {
    return std::any_of(lines.begin(), lines.end(), [&start](const std::string& line) {
        return marker_of(line).starts_with(start);
    });
}

Data counter(std::uint32_t n) {
    return {static_cast<std::uint8_t>(n),
            static_cast<std::uint8_t>(n >> 8),
            static_cast<std::uint8_t>(n >> 16),
            static_cast<std::uint8_t>(n >> 24),
            0,
            0,
            0,
            0};
}

std::string hex(std::uint32_t value, int digits) {
    std::ostringstream text;
    text << std::uppercase << std::hex;
    text.width(digits);
    text.fill('0');
    text << value;
    return text.str();
}

}  // namespace

TEST_CASE("frames of every kind are written as candump writes them, in order") {
    Recorder recorder;
    recorder.start();
    const Bus bus(kInterface);
    const double before =
        std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
    bus.send(0x18FEE500, {0x81, 0xC4, 0x03, 0x00, 0xFF, 0xFF, 0xFF, 0xFF});
    bus.send_raw(0x7DF, {0x02, 0x01, 0x0C}, 3);
    bus.send_raw(0x123U | CAN_RTR_FLAG, {}, 0);
    bus.send_raw(0x00000001U | CAN_EFF_FLAG, {}, 0);
    for (std::uint32_t n = 0; n < 20; ++n) {
        bus.send(0x18FF00F0, counter(n));
    }
    std::this_thread::sleep_for(milliseconds(300));
    recorder.stop();

    const auto files = recorder.files();
    REQUIRE(files.size() == 1);
    CHECK(std::regex_match(files[0], std::regex(R"(\d{8}T\d{6}_0001_001\.dump)")));
    const auto lines = recorder.lines(files[0]);
    REQUIRE(lines.size() >= 4);
    CHECK(marker_of(lines[0]).starts_with("file session=1 part=1 interfaces=" + kInterface));
    CHECK(marker_of(lines[1]) == "start");
    CHECK(marker_of(lines.back()) == "stop reason=request");
    CHECK(has_marker(lines, "bitrate bps="));
    CHECK_FALSE(has_marker(lines, "lost"));

    std::vector<std::string> frames;
    double previous = before - 1.0;
    for (const std::string& line : lines) {
        // Every line is a frame of this interface or a marker.
        if (frame_of(line).empty()) {
            CHECK_FALSE(marker_of(line).empty());
            continue;
        }
        CHECK(line.find(") " + kInterface + " ") != std::string::npos);
        frames.push_back(frame_of(line));
        CHECK(time_of(line) >= previous);
        previous = time_of(line);
    }
    CHECK(previous < before + 5.0);
    std::vector<std::string> expected{"18FEE500#81C40300FFFFFFFF", "7DF#02010C", "123#R",
                                      "00000001#"};
    for (std::uint32_t n = 0; n < 20; ++n) {
        expected.push_back("18FF00F0#" + hex(n, 2) + "00000000000000");
    }
    CHECK(frames == expected);
}

TEST_CASE("a killed recorder: the next session says so, nothing written is lost") {
    Recorder recorder;
    recorder.start();
    const Bus bus(kInterface);
    for (std::uint32_t n = 0; n < 50; ++n) {
        bus.send(0x18FF00F0, counter(n));
    }
    // Written at the next wake-up of the writer; on the disk within the sync
    // period, which a kill of the process does not test.
    std::this_thread::sleep_for(milliseconds(300));
    recorder.kill();

    recorder.start();
    REQUIRE(support::wait_until(milliseconds(5000), [&] { return recorder.files().size() == 2; }));
    recorder.stop();

    const auto files = recorder.files();
    REQUIRE(files.size() == 2);
    const auto first = recorder.lines(files[0]);
    CHECK(std::count_if(first.begin(), first.end(),
                        [](const std::string& l) { return !frame_of(l).empty(); }) == 50);
    CHECK_FALSE(has_marker(first, "stop"));
    const auto second = recorder.lines(files[1]);
    REQUIRE(second.size() >= 2);
    CHECK(marker_of(second[0]).starts_with("file session=2 part=1"));
    CHECK(marker_of(second[1]) == "resumed previous=" + files[0]);
    CHECK(marker_of(second.back()) == "stop reason=request");
}

TEST_CASE("rotation by size under load: every frame is in exactly one file") {
    Recorder recorder(Settings{{"rotate_size_mb", "1"}});
    recorder.start();
    const Bus bus(kInterface);
    // 45 bytes a line: three files of 1 MB. 10000 frames a second, two and a
    // half times a full 500 kbit/s bus (about 4000 frames of 8 bytes).
    const std::uint32_t count = 50000;
    const auto start = std::chrono::steady_clock::now();
    for (std::uint32_t n = 0; n < count; ++n) {
        if (n % 50 == 0) {
            std::this_thread::sleep_until(start + std::chrono::microseconds(100) * n);
        }
        bus.send(0x18FF00F0, counter(n));
    }
    std::this_thread::sleep_for(milliseconds(500));
    recorder.stop();

    const auto files = recorder.files();
    CHECK(files.size() == 3);
    std::uint32_t next = 0;
    std::uint32_t part = 0;
    for (const std::string& file : files) {
        ++part;
        const auto lines = recorder.lines(file);
        REQUIRE_FALSE(lines.empty());
        CHECK(marker_of(lines[0]).rfind("file session=1 part=" + std::to_string(part) + " ", 0) ==
              0);
        CHECK_FALSE(has_marker(lines, "lost"));
        CHECK(recorder.text(file).size() < 1024 * 1024 + 100);
        for (const std::string& line : lines) {
            if (frame_of(line).empty()) {
                continue;
            }
            // Counted without CHECK: 70000 assertions would drown a failure.
            if (frame_of(line) != "18FF00F0#" + hex(__builtin_bswap32(next), 8) + "00000000") {
                FAIL("file " << file << ": expected frame " << next << ", got " << line);
            }
            ++next;
        }
    }
    CHECK(next == count);
}

TEST_CASE("the traffic of the bench emulator is recorded at its rates") {
    const support::Emulator emulator;
    Recorder recorder;
    recorder.start();
    const Bus bus(kInterface);
    REQUIRE(bus.wait_id(milliseconds(3000), 0x0CF00400));
    std::this_thread::sleep_for(milliseconds(3000));
    recorder.stop();

    const auto files = recorder.files();
    REQUIRE(files.size() == 1);
    const auto lines = recorder.lines(files[0]);
    CHECK(has_marker(lines, "bitrate bps="));
    CHECK_FALSE(has_marker(lines, "lost"));
    CHECK_FALSE(has_marker(lines, "bus_silent"));
    const auto count = [&lines](const std::string& id) {
        return std::count_if(lines.begin(), lines.end(), [&id](const std::string& line) {
            return frame_of(line).starts_with(id + "#");
        });
    };
    // At least 3 s of recording: EEC1 every 20 ms, the test frame every 10 ms,
    // CCVS every 100 ms, DM1 announced once a second.
    CHECK(count("0CF00400") >= 140);
    CHECK(count("18FF00F0") >= 280);
    CHECK(count("18FEF100") >= 28);
    CHECK(count("1CECFF00") >= 2);

    // The test frame carries a counter: none is missing between the first
    // and the last one recorded.
    std::vector<std::uint32_t> counters;
    for (const std::string& line : lines) {
        const std::string frame = frame_of(line);
        if (frame.starts_with("18FF00F0#")) {
            counters.push_back(__builtin_bswap32(
                static_cast<std::uint32_t>(std::stoul(frame.substr(9, 8), nullptr, 16))));
        }
    }
    REQUIRE(counters.size() > 1);
    CHECK(counters.back() - counters.front() + 1 == counters.size());
}

TEST_CASE("a silent bus is marked, and so is its return") {
    Recorder recorder;
    recorder.start();
    const Bus bus(kInterface);
    for (std::uint32_t n = 0; n < 20; ++n) {
        bus.send(0x18FF00F0, counter(n));
    }
    // silent_timeout_ms of the settings is 3 s.
    std::this_thread::sleep_for(milliseconds(3500));
    bus.send(0x18FF00F0, counter(20));
    std::this_thread::sleep_for(milliseconds(300));
    recorder.stop();

    std::vector<std::string> markers;
    for (const std::string& line : recorder.lines(recorder.files().at(0))) {
        if (frame_of(line).empty()) {
            markers.push_back(marker_of(line).substr(0, marker_of(line).find(' ')));
        }
    }
    CHECK(markers == std::vector<std::string>{"file", "start", "mode", "bitrate", "bus_silent",
                                              "bus_active", "stop"});
    CHECK(support::read_file(recorder.output()).find("bus silent") != std::string::npos);
}

namespace {

// About 55 bytes a line: a file of 1 MB holds about 19000 frames.
void fill_files(const Bus& bus, std::uint32_t files) {
    const std::uint32_t count = 21000 * files;
    const auto start = std::chrono::steady_clock::now();
    for (std::uint32_t n = 0; n < count; ++n) {
        if (n % 50 == 0) {
            std::this_thread::sleep_until(start + std::chrono::microseconds(100) * n);
        }
        bus.send(0x18FF00F0, counter(n));
    }
}

}  // namespace

TEST_CASE("closed files are compressed with their digest, the open one is not") {
    Recorder recorder(Settings{{"rotate_size_mb", "1"}});
    recorder.start();
    const Bus bus(kInterface);
    fill_files(bus, 1);
    REQUIRE(support::wait_until(milliseconds(5000), [&] { return recorder.files().size() == 2; }));
    const std::string first = recorder.files()[0];
    const std::string second = recorder.files()[1];
    REQUIRE(support::wait_until(milliseconds(5000), [&] { return !recorder.has(first); }));
    CHECK(recorder.has(first + ".zst"));
    CHECK(recorder.has(second));
    recorder.stop();

    const std::string zst = support::read_file(recorder.logs() / (first + ".zst"));
    CHECK(support::read_file(recorder.logs() / (first + ".zst.sha256")) ==
          sha256_hex(zst) + "  " + first + ".zst\n");
    const auto lines = recorder.lines(first);
    CHECK(marker_of(lines.at(0)).starts_with("file session=1 part=1 "));
    CHECK(lines.size() > 15000);
    // A clean stop leaves the last file as it is; the next start compresses it.
    CHECK(recorder.has(second));
    CHECK_FALSE(recorder.has(second + ".zst"));

    recorder.start();
    REQUIRE(support::wait_until(milliseconds(5000), [&] { return recorder.has(second + ".zst"); }));
    recorder.stop();
    CHECK(marker_of(recorder.lines(second).back()) == "stop reason=request");
    for (const std::string& name : recorder.entries()) {
        CHECK_FALSE(name.ends_with(".tmp"));
    }
}

TEST_CASE("short of space: compressed files go, the log and the output say so") {
    // More than any disk has: always short of space.
    Recorder recorder(Settings{{"rotate_size_mb", "1"}, {"min_free_mb", "4294967295"}});
    recorder.start();
    // Before the traffic: by its end the first file may be gone already.
    const std::string first = recorder.files().at(0);
    const Bus bus(kInterface);
    fill_files(bus, 2);
    INFO(support::read_file(recorder.output()));
    REQUIRE(support::wait_until(
        milliseconds(5000), [&] { return !recorder.has(first) && !recorder.has(first + ".zst"); }));
    std::this_thread::sleep_for(milliseconds(300));
    recorder.stop();

    const std::string output = support::read_file(recorder.output());
    std::vector<std::string> markers;
    for (const std::string& file : recorder.files()) {
        for (const std::string& line : recorder.lines(file)) {
            markers.push_back(marker_of(line));
        }
    }
    const auto has = [&markers](const std::string& start) {
        return std::any_of(markers.begin(), markers.end(),
                           [&start](const std::string& m) { return m.starts_with(start); });
    };
    // Markers in the files that were removed are gone with them; the ones
    // left still say what happened.
    CHECK(has("space_low free_mb="));
    CHECK(has("removed file="));
    CHECK(output.find("removed " + first + ".zst") != std::string::npos);
    CHECK_FALSE(recorder.has(first + ".zst.sha256"));
}

TEST_CASE("the HTTP API of the running recorder: status, files, download, requests") {
    using nlohmann::json;
    Recorder recorder;
    recorder.start();
    const Bus bus(kInterface);
    const auto api = recorder.api();
    REQUIRE(support::wait_until(milliseconds(5000), [&api] { return api->Get("/status"); }));

    for (std::uint32_t n = 0; n < 200; ++n) {
        bus.send(0x18FF00F0, counter(n));
        std::this_thread::sleep_for(milliseconds(5));
    }
    const json status = json::parse(api->Get("/status")->body);
    CHECK(status["state"] == "recording");
    CHECK(status["buses"][0]["bitrate"].get<std::uint32_t>() > 0);
    CHECK(status["buses"][0]["frames_per_s"].get<std::uint32_t>() > 50);
    CHECK(status["buses"][0]["last_frame_age_ms"].get<std::int64_t>() < 1000);
    CHECK(status["buses"][0]["controller"] == "error-active");
    CHECK(status["request_port"]["logger_tx"] == 0);
    const std::string open_file = recorder.files().at(0);
    CHECK(status["file"]["name"] == open_file);
    CHECK(status["file"]["size"].get<std::uint64_t>() > 200 * 40);
    CHECK(status["disk"]["free"].get<std::uint64_t>() > 0);
    CHECK(status["requests"]["busy"] == false);

    // Files: the open one is listed, can be downloaded in parts, not removed.
    const json files = json::parse(api->Get("/files")->body);
    REQUIRE(files.size() == 1);
    CHECK(files[0]["name"] == open_file);
    CHECK(files[0]["open"] == true);
    const auto head = api->Get("/files/" + open_file, {{"Range", "bytes=0-99"}});
    REQUIRE(head);
    CHECK(head->status == 206);
    CHECK(head->body == recorder.text(open_file).substr(0, 100));
    CHECK(api->Delete("/files/" + open_file)->status == 409);
    CHECK(api->Get("/files/..%2Fstate%2Fsession")->status == 404);

    // A request: nobody on the request port answers (no ECU there).
    const auto submitted = api->Post("/request", R"({"what":"hours"})", "application/json");
    REQUIRE(submitted);
    REQUIRE(submitted->status == 200);
    const auto id = json::parse(submitted->body)["id"].get<std::uint32_t>();
    CHECK(json::parse(api->Get("/status")->body)["requests"]["busy"] == true);
    json result;
    REQUIRE(support::wait_until(milliseconds(5000), [&] {
        result = json::parse(api->Get("/request/" + std::to_string(id))->body);
        return result["result"] != "pending";
    }));
    CHECK(result["result"] == "timeout");
    CHECK(result["value"].is_null());
    const json after = json::parse(api->Get("/status")->body);
    CHECK(after["requests"]["hours"]["result"] == "timeout");
    CHECK(after["requests"]["last"]["id"] == id);
    CHECK(after["request_port"]["logger_tx"] == 1);

    // The phone's time: the same as the Pi's here, so only the marker.
    const auto phone_ms = std::chrono::duration_cast<milliseconds>(
                              std::chrono::system_clock::now().time_since_epoch())
                              .count();
    const auto time =
        api->Post("/time", R"({"phone_ms":)" + std::to_string(phone_ms) + "}", "application/json");
    REQUIRE(time);
    REQUIRE(time->status == 200);
    const json report = json::parse(time->body);
    CHECK(std::llabs(report["offset_ms"].get<std::int64_t>()) < 1000);
    CHECK(report["clock"] == json::parse(api->Get("/status")->body)["clock"]);

    httplib::Client stranger("127.0.0.1", api->port());
    CHECK(stranger.Get("/status")->status == 401);
    recorder.stop();

    const auto lines = recorder.lines(open_file);
    CHECK(has_marker(lines, "request id=" + std::to_string(id) + " kind=hours dst=0x00"));
    CHECK(has_marker(lines, "request_result id=" + std::to_string(id) + " result=timeout"));
    CHECK(has_marker(lines, "time phone_ms=" + std::to_string(phone_ms) + " pi_ms="));
    CHECK_FALSE(has_marker(lines, "clock_set"));
}

TEST_CASE("stop and start from the phone: sessions end and begin, a restart stays stopped") {
    using nlohmann::json;
    Recorder recorder;
    recorder.start();
    const Bus bus(kInterface);
    const auto api = recorder.api();
    REQUIRE(support::wait_until(milliseconds(5000), [&api] { return api->Get("/status"); }));
    const auto post = [&api](const std::string& action) {
        const auto result =
            api->Post("/record", R"({"action":")" + action + R"("})", "application/json");
        REQUIRE(result);
        REQUIRE(result->status == 200);
        return json::parse(result->body)["state"].get<std::string>();
    };
    for (std::uint32_t n = 0; n < 10; ++n) {
        bus.send(0x18FF00F0, counter(n));
    }
    std::this_thread::sleep_for(milliseconds(300));
    CHECK(post("stop") == "stopped");
    REQUIRE(support::wait_until(milliseconds(3000), [&api] {
        return json::parse(api->Get("/status")->body)["file"].is_null();
    }));
    CHECK(json::parse(api->Get("/status")->body)["state"] == "stopped");
    const json before = json::parse(api->Get("/status")->body)["buses"][0];
    const auto next = json::parse(api->Get("/frames?after=0")->body)["next"].get<std::uint64_t>();
    // Not recorded, and not shown to the phone: reading is stopped.
    for (std::uint32_t n = 10; n < 20; ++n) {
        bus.send(0x18FF00F0, counter(n));
    }
    // Frames per second are of whole seconds: the frames before the stop
    // still show for one of them.
    CHECK(support::wait_until(milliseconds(2500), [&api] {
        return json::parse(api->Get("/status")->body)["buses"][0]["frames_per_s"] == 0;
    }));
    const json during = json::parse(api->Get("/status")->body)["buses"][0];
    CHECK(during["frames_received"] == before["frames_received"]);
    CHECK(during["frames_recognized"] == before["frames_recognized"]);
    CHECK(json::parse(api->Get("/frames?after=" + std::to_string(next))->body)["lines"].empty());

    // A restart of the logger keeps it stopped.
    recorder.stop();
    recorder.start_without_file();
    REQUIRE(support::wait_until(milliseconds(5000), [&api] { return api->Get("/status"); }));
    CHECK(json::parse(api->Get("/status")->body)["state"] == "stopped");
    CHECK(recorder.files().size() == 1);

    CHECK(post("start") == "recording");
    REQUIRE(support::wait_until(milliseconds(3000), [&] { return recorder.files().size() == 2; }));
    for (std::uint32_t n = 20; n < 30; ++n) {
        bus.send(0x18FF00F0, counter(n));
    }
    std::this_thread::sleep_for(milliseconds(300));
    recorder.stop();

    const auto files = recorder.files();
    REQUIRE(files.size() == 2);
    const auto first = recorder.lines(files[0]);
    CHECK(marker_of(first.back()) == "stop reason=app");
    const auto second = recorder.lines(files[1]);
    CHECK(marker_of(second[0]).starts_with("file session=2 part=1"));
    CHECK(marker_of(second[1]) == "start");
    std::vector<std::string> frames;
    for (const auto& file : files) {
        for (const std::string& line : recorder.lines(file)) {
            if (!frame_of(line).empty()) {
                frames.push_back(frame_of(line));
            }
        }
    }
    REQUIRE(frames.size() == 20);
    CHECK(frames[9] == "18FF00F0#09000000" + std::string("00000000"));
    CHECK(frames[10] == "18FF00F0#14000000" + std::string("00000000"));
}

TEST_CASE(
    "a generator mode: the logger starts the emulator, commands reach it, nothing is recorded") {
    using nlohmann::json;
    Recorder recorder({}, "generator");
    recorder.start_idle();
    const Bus bus(kInterface2);
    const auto api = recorder.api();
    const auto status = [&api] { return json::parse(api->Get("/status")->body); };
    // bus-gen of bus B on the second interface, ecu-sim on the third.
    REQUIRE(bus.wait_id(milliseconds(5000), 0x0CF00400));
    json s = status();
    CHECK(s["mode"] == "generator");
    CHECK(s["state"] == "off");
    CHECK(s["buses"] == json::array());
    CHECK(s["request_port"].is_null());
    CHECK(s["scenario"] == "emulator");
    CHECK(s["scenarios"] == json::array({"emulator"}));
    REQUIRE(s["generators"].size() == 1);
    CHECK(s["generators"][0]["bus"] == "B");
    CHECK(s["generators"][0]["programs"][0] == json{{"program", "bus-gen"},
                                                    {"interface", kInterface2},
                                                    {"running", true},
                                                    {"restarts", 0}});
    CHECK(s["generators"][0]["programs"][1]["interface"] == kInterface3);
    CHECK(api->Post("/request", R"({"what":"hours"})", "application/json")->status == 409);

    const char* drop = R"({"target":"bus","cmd":"drop 0CF00400"})";
    const auto sent = api->Post("/emulator", drop, "application/json");
    REQUIRE(sent);
    CHECK(sent->status == 200);
    // The emulator takes the command at its own pace (slower under the
    // sanitizers): the frame must stop within a few seconds and stay away.
    CHECK(support::wait_until(milliseconds(5000), [&bus] {
        bus.drain();
        return !bus.wait_id(milliseconds(300), 0x0CF00400);
    }));
    CHECK(api->Post("/emulator", R"({"target":"bus","cmd":"undrop 0CF00400","bus":"B"})",
                    "application/json")
              ->status == 200);
    CHECK(bus.wait_id(milliseconds(1000), 0x0CF00400));
    CHECK(api->Post("/emulator", R"({"target":"bus","cmd":"x","bus":"A"})", "application/json")
              ->status == 409);

    // Back to a recording mode: the generator goes, the session begins.
    CHECK(api->Post("/mode", R"({"mode":"logger-1"})", "application/json")->status == 200);
    REQUIRE(support::wait_until(milliseconds(5000), [&] {
        const json now = status();
        return now["mode"] == "logger-1" && now["switching"] == false && now["generators"].empty();
    }));
    bus.drain();
    CHECK_FALSE(bus.wait_id(milliseconds(500), 0x0CF00400));
    recorder.warm_up();
    CHECK(api->Post("/mode", R"({"mode":"nonsense"})", "application/json")->status == 400);
    CHECK(api->Post("/mode", R"({"mode":"generator","scenario":"none"})", "application/json")
              ->status == 400);
    recorder.stop();
    const auto lines = recorder.lines(recorder.files().at(0));
    CHECK(marker_of(lines[0]).starts_with("file session=1 part=1 interfaces=" + kInterface));
    CHECK(has_marker(lines, "mode name=logger-1"));
    const std::string out = support::read_file(recorder.output());
    CHECK(out.find("generator B: bus-gen on " + kInterface2 + " started") != std::string::npos);
    CHECK(out.find("generator B: bus-gen stopped") != std::string::npos);
}

TEST_CASE("two buses: one file, frames of both in time order, statistics per bus") {
    using nlohmann::json;
    Recorder recorder({}, "logger-2");
    recorder.start();  // the first bus finds its bitrate (warm_up)
    const auto api = recorder.api();
    const auto status = [&api] { return json::parse(api->Get("/status")->body); };
    json s = status();
    REQUIRE(s["buses"].size() == 2);
    CHECK(s["buses"][0]["interface"] == kInterface);
    CHECK(s["buses"][1]["interface"] == kInterface2);
    // The second bus is silent: still detecting, while the first records.
    CHECK(s["buses"][0]["bitrate"].get<int>() > 0);
    CHECK(s["buses"][1]["bitrate"] == 0);
    CHECK(s["buses"][1]["state"] == "detecting");
    CHECK(s["state"] == "detecting");

    const Bus a(kInterface);
    const Bus b(kInterface2);
    for (int n = 0; n < recorder.frames_to_detect(); ++n) {
        b.send(kWarmUpId, {});
    }
    REQUIRE(support::wait_until(milliseconds(3000),
                                [&] { return status()["buses"][1]["bitrate"].get<int>() > 0; }));
    // Different traffic on each bus, interleaved.
    for (std::uint32_t n = 0; n < 50; ++n) {
        a.send(0x18FEF100, counter(n));
        b.send(0x0CF00400, counter(n));
        std::this_thread::sleep_for(milliseconds(2));
    }
    std::this_thread::sleep_for(milliseconds(300));
    s = status();
    CHECK(s["state"] == "recording");
    CHECK(s["buses"][0]["frames_received"].get<int>() >= 50);
    CHECK(s["buses"][1]["frames_received"].get<int>() >= 50);
    const json page = json::parse(api->Get("/frames?after=0&limit=200")->body);
    const auto stream = page["lines"].dump();
    CHECK(stream.find(") " + kInterface + " 18FEF100#") != std::string::npos);
    CHECK(stream.find(") " + kInterface2 + " 0CF00400#") != std::string::npos);
    recorder.stop();

    const auto lines = recorder.lines(recorder.files().at(0));
    CHECK(marker_of(lines[0]).starts_with("file session=1 part=1 interfaces=" + kInterface + "," +
                                          kInterface2));
    CHECK(has_marker(lines, "bitrate bps=250000 interface=" + kInterface2));
    std::vector<std::string> on_a;
    std::vector<std::string> on_b;
    double previous = 0;
    bool ordered = true;
    for (const std::string& line : lines) {
        if (frame_of(line).empty()) {
            continue;
        }
        ordered = ordered && time_of(line) >= previous;
        previous = time_of(line);
        if (line.find(") " + kInterface + " ") != std::string::npos) {
            on_a.push_back(frame_of(line));
        } else if (line.find(") " + kInterface2 + " ") != std::string::npos) {
            on_b.push_back(frame_of(line));
        }
    }
    CHECK(ordered);
    REQUIRE(on_a.size() >= 50);
    REQUIRE(on_b.size() >= 50);
    CHECK(on_a[on_a.size() - 50] == "18FEF100#0000000000000000");
    CHECK(on_b[on_b.size() - 50] == "0CF00400#0000000000000000");
    CHECK(on_b.back() == "0CF00400#3100000000000000");
}

TEST_CASE("OCULUS methods of the running recorder: live stream, bitrate, self-test") {
    using nlohmann::json;
    Recorder recorder;
    recorder.start();
    const Bus bus(kInterface);
    const auto api = recorder.api();
    REQUIRE(support::wait_until(milliseconds(5000), [&api] { return api->Get("/status"); }));

    // The live stream: the frames as they came, numbered.
    for (std::uint32_t n = 0; n < 5; ++n) {
        bus.send(0x18FEE500, counter(n));  // HOURS: in the J1939 database
        bus.send(0x18FF00F0, counter(n));  // proprietary: not in it
    }
    std::this_thread::sleep_for(milliseconds(300));
    json page = json::parse(api->Get("/frames?after=0&limit=100")->body);
    REQUIRE(page["lines"].size() >= 10);
    CHECK(page["lines"].back().get<std::string>().ends_with("18FF00F0#0400000000000000"));
    CHECK(page["lines"].back().get<std::string>().find(") " + kInterface + " ") !=
          std::string::npos);
    const auto next = page["next"].get<std::uint64_t>();
    bus.send(0x18FEE500, counter(99));
    std::this_thread::sleep_for(milliseconds(200));
    page = json::parse(api->Get("/frames?after=" + std::to_string(next))->body);
    REQUIRE(page["lines"].size() == 1);
    CHECK(page["next"] == next + 1);

    json status = json::parse(api->Get("/status")->body);
    CHECK(status["buses"][0]["frames_received"].get<std::uint64_t>() >= 11);
    CHECK(status["buses"][0]["frames_recognized"].get<std::uint64_t>() >= 6);
    CHECK(status["buses"][0]["frames_recognized"] < status["buses"][0]["frames_received"]);
    CHECK(status["disk"]["total"].get<std::uint64_t>() >
          status["disk"]["free"].get<std::uint64_t>());

    // A fixed bitrate, then back to auto; it shows in the status and the log.
    CHECK(api->Post("/bitrate", R"({"bitrate":"500000"})", "application/json")->status == 200);
    REQUIRE(support::wait_until(milliseconds(3000), [&api] {
        return json::parse(api->Get("/status")->body)["buses"][0]["bitrate_mode"] == "500000";
    }));
    CHECK(api->Post("/bitrate", R"({"bitrate":"125000"})", "application/json")->status == 400);
    CHECK(api->Post("/bitrate", R"({"bitrate":"auto"})", "application/json")->status == 200);

    // The self-test: the request port has no ECU here, so that check fails.
    const auto test = api->Post("/selftest", "{}", "application/json");
    REQUIRE(test);
    REQUIRE(test->status == 200);
    const json checks = json::parse(test->body)["checks"];
    REQUIRE(checks.size() == 8);
    CHECK(checks[0]["name"] == "Mode");
    CHECK(checks[0]["detail"] == "logger-1");
    CHECK(checks[1]["name"] == "Recording port " + kInterface);
    CHECK(checks[5]["name"] == "Disk");
    CHECK(checks[5]["ok"] == true);
    CHECK(checks[7]["name"] == "Request to the ECU");
    CHECK(checks[7]["ok"] == false);
    recorder.stop();

    const auto lines = recorder.lines(recorder.files().at(0));
    CHECK(has_marker(lines, "bitrate_mode mode=500000 interface=" + kInterface));
    CHECK(has_marker(lines, "bitrate_mode mode=auto interface=" + kInterface));
}

namespace {

// The port of the test, up or down, as a profile restart does it from outside
// the logger (the CI gate makes the interface with the same right). No shell.
struct PortCommand {
    bool ok = false;
    std::string error;
    std::string output;
};

PortCommand set_port(bool up) {
    const support::TempDir dir("canlog_port_");
    canlog::ChildProcess ip(
        {"/usr/bin/sudo", "-n", "/usr/sbin/ip", "link", "set", kInterface, up ? "up" : "down"},
        dir.path() / "output");
    std::optional<std::string> how;
    support::wait_until(std::chrono::seconds(5), [&] { return (how = ip.poll()).has_value(); });
    if (!how) {
        how = ip.stop(milliseconds(100));
    }
    return {.ok = *how == "exit status 0",
            .error = *how,
            .output = support::read_file(dir.path() / "output")};
}

// Up again however the test ends: the other tests need the port.
struct PortBackUp {
    PortBackUp() = default;
    PortBackUp(const PortBackUp&) = delete;
    PortBackUp& operator=(const PortBackUp&) = delete;
    PortBackUp(PortBackUp&&) = delete;
    PortBackUp& operator=(PortBackUp&&) = delete;
    ~PortBackUp() {
        // A failure here shows in the next test, which needs the port.
        try {
            static_cast<void>(set_port(true));
        } catch (...) {  // NOLINT(bugprone-empty-catch): reported by the next test
        }
    }
};

}  // namespace

TEST_CASE("a port taken down from outside: marked, shown, brought back, recording goes on") {
    Recorder recorder(Settings{{"port_check_ms", "100"}});
    recorder.start();
    const auto api = recorder.api();
    const auto state = [&api] {
        const auto reply = api->Get("/status");
        return reply ? nlohmann::json::parse(reply->body)["state"].get<std::string>() : "";
    };
    // detect_frames of the settings settle the bitrate, before and after.
    // A socket of its own each time: a port taken down fails a writing socket once.
    const auto send = [](std::uint32_t from, std::uint32_t to) {
        const Bus bus(kInterface);
        for (std::uint32_t n = from; n < to; ++n) {
            bus.send(0x18FF00F0, counter(n));
        }
    };
    send(0, 20);
    REQUIRE(support::wait_until(milliseconds(3000), [&] { return state() == "recording"; }));

    const PortBackUp back_up;
    const auto down = set_port(false);
    REQUIRE_MESSAGE(down.ok, down.error << " " << down.output);
    REQUIRE(support::wait_until(milliseconds(3000), [&] { return state() == "port_down"; }));
    const auto up = set_port(true);
    REQUIRE_MESSAGE(up.ok, up.error << " " << up.output);
    REQUIRE(support::wait_until(milliseconds(3000), [&] { return state() != "port_down"; }));
    send(20, 40);
    REQUIRE(support::wait_until(milliseconds(3000), [&] { return state() == "recording"; }));
    std::this_thread::sleep_for(milliseconds(300));
    recorder.stop();

    const auto lines = recorder.lines(recorder.files().at(0));
    CHECK(has_marker(lines, "port_lost interface=" + kInterface + " reason=down"));
    CHECK(has_marker(lines, "port_restored interface=" + kInterface));
    const auto frames = std::count_if(lines.begin(), lines.end(),
                                      [](const std::string& l) { return !frame_of(l).empty(); });
    // After the port came back the bitrate is found again: the frames that
    // settle it are not recorded.
    CHECK(frames == 40 - recorder.frames_to_detect());
    CHECK(support::read_file(recorder.output()).find("up again") != std::string::npos);
}

TEST_CASE("the status has the last events of the logger, also while recording is stopped") {
    using nlohmann::json;
    Recorder recorder(Settings{{"status_events", "4"}});
    recorder.start();
    const auto api = recorder.api();
    {
        const Bus bus(kInterface);
        for (std::uint32_t n = 0; n < 20; ++n) {
            bus.send(0x18FF00F0, counter(n));
        }
    }
    const auto texts = [&api] {
        std::vector<std::string> result;
        const auto reply = api->Get("/status");
        if (reply) {
            // Kept in a variable: a loop over a part of a temporary would
            // outlive it.
            const json status = json::parse(reply->body);
            for (const json& e : status["events"]) {
                REQUIRE(e["t_ms"].get<std::int64_t>() > 0);
                result.push_back(e["text"].get<std::string>());
            }
        }
        return result;
    };
    const bool started = support::wait_until(milliseconds(3000), [&] {
        const auto t = texts();
        return t.size() == 4 && t[0].starts_with("logger_start version=") &&
               t[1] == "start reason=mode" && t[2] == "mode name=logger-1" &&
               t[3].starts_with("bitrate bps=");
    });
    INFO("events: " << json(texts()).dump());
    REQUIRE(started);
    REQUIRE(api->Post("/record", R"({"action":"stop"})", "application/json"));
    REQUIRE(api->Post("/bitrate", R"({"bitrate":"500000"})", "application/json"));
    // Four kept, the oldest gone; the bitrate is found again, stopped or not.
    REQUIRE(support::wait_until(milliseconds(3000), [&] {
        return texts() ==
               std::vector<std::string>{texts().at(0), "stop reason=app",
                                        "bitrate_mode mode=500000 interface=" + kInterface,
                                        "bitrate bps=500000 interface=" + kInterface};
    }));
    recorder.stop();
}

TEST_CASE(
    "frames before the bitrate is found are not recorded; the garbage of a wrong bitrate does not "
    "settle it") {
    using nlohmann::json;
    Recorder recorder;
    recorder.start();
    const auto api = recorder.api();
    const auto bitrate = [&api] {
        return json::parse(api->Get("/status")->body)["buses"][0]["bitrate"].get<int>();
    };
    // Detection starts over.
    REQUIRE(api->Post("/bitrate", R"({"bitrate":"auto"})", "application/json")->status == 200);
    REQUIRE(support::wait_until(milliseconds(3000), [&] { return bitrate() == 0; }));
    {
        // What the MCP2515 driver passes on at a wrong bitrate (bench,
        // 01.12): 11-bit remote frames, 29-bit frames with EDP set or of odd
        // lengths, and now and then a plausible one alone.
        const Bus bus(kInterface);
        for (std::uint32_t n = 0; n < 30; ++n) {
            bus.send_raw(0x4BBU | CAN_RTR_FLAG, {}, 3);
            bus.send_raw(0x16DBFDFDU | CAN_EFF_FLAG, {0x7D, 0x3B, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0x3C},
                         8);
            bus.send_raw(0x0DDEFDFDU | CAN_EFF_FLAG, {0x7D, 0x3B, 0xFF}, 3);
            bus.send(0x18FEF100, counter(n));
        }
        bus.send_raw(0x4BBU | CAN_RTR_FLAG, {}, 3);  // the run starts over
    }
    std::this_thread::sleep_for(milliseconds(300));
    CHECK(bitrate() == 0);
    {
        const Bus bus(kInterface);
        for (int n = 0; n < recorder.frames_to_detect(); ++n) {
            bus.send(0x18FEF100, counter(static_cast<std::uint32_t>(n)));
        }
        REQUIRE(support::wait_until(milliseconds(3000), [&] { return bitrate() > 0; }));
        for (std::uint32_t n = 100; n < 105; ++n) {
            bus.send(0x18FEF100, counter(n));
        }
    }
    std::this_thread::sleep_for(milliseconds(300));
    recorder.stop();

    // From the restart of the detection on: the marker, then the five frames.
    const auto lines = recorder.lines(recorder.files().at(0));
    const auto restart = std::find_if(lines.begin(), lines.end(), [](const std::string& l) {
        return marker_of(l) == "bitrate_mode mode=auto interface=" + kInterface;
    });
    REQUIRE(restart != lines.end());
    std::vector<std::string> after;
    for (auto it = restart + 1; it != lines.end(); ++it) {
        if (!frame_of(*it).empty()) {
            after.push_back(frame_of(*it));
        } else if (marker_of(*it).starts_with("bitrate bps=")) {
            CHECK(after.empty());  // nothing before the bitrate
            after.emplace_back("bitrate");
        }
    }
    INFO("after the restart: " << json(after).dump());
    REQUIRE(after.size() == 6);
    CHECK(after[0] == "bitrate");
    CHECK(after[1] == "18FEF100#64000000" + std::string("00000000"));
    CHECK(after[5] == "18FEF100#68000000" + std::string("00000000"));
}

namespace {

// A recording as this logger writes it: frames of "hat0" at the given
// offsets (ms) from a start, with markers between them.
std::string recording(const std::vector<int>& offsets_ms) {
    std::string text =
        "# (1795793400.000000) canlog file session=7 part=1 interfaces=hat0 version=0.1.0\n"
        "# (1795793400.000000) canlog start\n";
    for (std::size_t i = 0; i < offsets_ms.size(); ++i) {
        const int us = offsets_ms[i] * 1000;
        std::ostringstream line;
        line << "(" << (1795793400 + us / 1'000'000) << "." << std::setw(6) << std::setfill('0')
             << us % 1'000'000 << ") hat0 18FE" << hex(static_cast<std::uint32_t>(i), 2) << "00#"
             << hex(static_cast<std::uint32_t>(i), 2) << "01020304050607\n";
        text += line.str();
        if (i == 2) {
            text += "# (1795793401.000000) canlog bus_silent interface=hat0\n";
            text += "(1795793401.000000) hat0 20000004#0000000000000000\n";  // an error frame
        }
    }
    return text + "# (1795793409.000000) canlog stop reason=request\n";
}

}  // namespace

TEST_CASE("replay: a recording played onto one port arrives on the other, with its timing") {
    using nlohmann::json;
    Recorder recorder({}, "replay");
    recorder.start();
    const std::vector<int> offsets{0, 50, 60, 160, 170, 400};
    std::ofstream(recorder.logs() / "sample.dump") << recording(offsets);
    const auto api = recorder.api();
    const auto replay = [&api] { return json::parse(api->Get("/status")->body)["replay"]; };
    CHECK(replay().is_null());
    CHECK(api->Post("/replay", R"({"file":"missing.dump"})", "application/json")->status == 404);
    CHECK(api->Post("/replay", R"({"file":"sample.dump","map":[{"from":"hat0","to":"hat9"}]})",
                    "application/json")
              ->status == 400);
    CHECK(api->Post("/replay", R"({"file":"sample.dump","speed":1000})", "application/json")
              ->status == 400);
    REQUIRE(api->Post("/replay", R"({"file":"sample.dump"})", "application/json")->status == 200);
    REQUIRE(support::wait_until(milliseconds(5000), [&] { return replay()["state"] == "ended"; }));
    json r = replay();
    CHECK(r["frames_sent"] == offsets.size());
    CHECK(r["frames_failed"] == 0);
    CHECK(r["frames_skipped"] == 1);  // the error frame
    CHECK(r["progress"] == 1.0);
    CHECK(r["loops"] == 1);
    CHECK(r["map"] == json::array({json{{"from", "hat0"}, {"to", kReplayInterface}}}));

    // Twice as fast, twice.
    REQUIRE(
        api->Post("/replay", R"({"file":"sample.dump","speed":2,"loop":true})", "application/json")
            ->status == 200);
    REQUIRE(
        support::wait_until(milliseconds(5000), [&] { return replay()["loops"].get<int>() >= 2; }));
    CHECK(api->Post("/replay/stop", "{}", "application/json")->status == 200);
    CHECK(replay()["state"] == "stopped");
    std::this_thread::sleep_for(milliseconds(200));
    recorder.stop();

    const auto lines = recorder.lines(recorder.files().at(0));
    CHECK(has_marker(lines, "replay_start file=sample.dump speed=1 loop=0 map=-"));
    CHECK(has_marker(lines, "replay_end file=sample.dump sent=6 failed=0 skipped=1"));
    CHECK(has_marker(lines, "replay_start file=sample.dump speed=2 loop=1"));
    CHECK(has_marker(lines, "replay_loop file=sample.dump pass=2"));
    CHECK(has_marker(lines, "replay_stop file=sample.dump"));
    // The first pass, as recorded on the peer: identifiers, data and gaps.
    std::vector<std::string> frames;
    std::vector<double> times;
    for (const std::string& line : lines) {
        if (!frame_of(line).empty() && line.find(") " + kReplayPeer + " ") != std::string::npos) {
            frames.push_back(frame_of(line));
            times.push_back(time_of(line));
        }
    }
    REQUIRE(frames.size() >= 3 * offsets.size());
    for (std::size_t i = 0; i < offsets.size(); ++i) {
        INFO("frame " << i);
        CHECK(frames[i] == "18FE" + hex(static_cast<std::uint32_t>(i), 2) + "00#" +
                               hex(static_cast<std::uint32_t>(i), 2) + "01020304050607");
        if (i > 0) {
            const double gap_ms = (times[i] - times[i - 1]) * 1000;
            const double want_ms = offsets[i] - offsets[i - 1];
            CHECK(std::abs(gap_ms - want_ms) < 8);
            // The second pass, at twice the speed.
            const std::size_t j = offsets.size() + i;
            const double fast_ms = (times[j] - times[j - 1]) * 1000;
            CHECK(std::abs(fast_ms - want_ms / 2) < 8);
        }
    }
}
