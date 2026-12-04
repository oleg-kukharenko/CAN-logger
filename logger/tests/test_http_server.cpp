// The HTTP API against a stand-in logger, through a real HTTP client on
// 127.0.0.1: token, every method of this stage, the error codes, Range.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "http_server.hpp"
#include "support/process.hpp"
#include "sys/file_io.hpp"
#include "zstd_file.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <linux/can.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace {

using canlog::RequestOutcome;
using canlog::RequestResult;
using nlohmann::json;
using std::chrono::milliseconds;

const std::string kToken = "s3cret-token";

class FakeLogger final : public canlog::LoggerView {
public:
    explicit FakeLogger(std::filesystem::path dir) : dir_(std::move(dir)) {}

    [[nodiscard]] canlog::Status status() const override {
        const std::lock_guard lock(mutex_);
        return state_.status;
    }

    [[nodiscard]] bool knows_request(const std::string& kind) const override {
        return kind == "hours" || kind == "vin";
    }
    canlog::TimeKeeper::Report phone_time(std::int64_t phone_ms) override {
        const std::lock_guard lock(mutex_);
        state_.phone_times.push_back(phone_ms);
        return state_.time_report;
    }

    ModeSwitch switch_mode(const std::string& mode,
                           const std::optional<std::string>& scenario) override {
        const std::lock_guard lock(mutex_);
        state_.modes.emplace_back(mode, scenario);
        return state_.switch_result;
    }
    CommandResult emulator_command(const std::optional<std::string>& bus,
                                   canlog::Generators::Target target,
                                   const std::string& command) override {
        const std::lock_guard lock(mutex_);
        state_.emulator_commands.push_back({bus, target, command});
        return state_.emulator_result;
    }
    ReplayResult start_replay(const canlog::ReplayStart& replay) override {
        const std::lock_guard lock(mutex_);
        state_.replays.push_back(replay);
        return state_.replay_result;
    }
    void stop_replay() override {
        const std::lock_guard lock(mutex_);
        ++state_.replay_stops;
    }
    [[nodiscard]] bool has_request_port() const override {
        const std::lock_guard lock(mutex_);
        return state_.request_port;
    }

    bool set_recording(bool recording) override {
        const std::lock_guard lock(mutex_);
        state_.record_commands.push_back(recording);
        state_.recording = recording;
        return recording;
    }

    canlog::Requester::Ticket submit_request(const std::string& kind,
                                             std::optional<std::uint8_t> destination) override {
        const std::lock_guard lock(mutex_);
        state_.submitted.emplace_back(kind, destination);
        return state_.ticket;
    }
    [[nodiscard]] std::optional<RequestResult> request(std::uint32_t id) const override {
        const std::lock_guard lock(mutex_);
        const auto found = state_.results.find(id);
        return found == state_.results.end() ? std::nullopt : std::optional(found->second);
    }

    [[nodiscard]] std::vector<canlog::LogFileInfo> files() const override {
        const std::lock_guard lock(mutex_);
        return state_.files;
    }
    [[nodiscard]] std::optional<canlog::Download> open_file(const std::string& name,
                                                            bool decompressed) const override {
        if (name.find('/') != std::string::npos || !std::filesystem::exists(dir_ / name)) {
            return std::nullopt;
        }
        canlog::Download download;
        if (decompressed && name.ends_with(".zst")) {
            download.decompressed = std::make_shared<canlog::ZstdReader>(
                canlog::open_for_reading(dir_ / name), dir_ / name);
            download.size = download.decompressed->size();
            return download;
        }
        download.fd = canlog::open_for_reading(dir_ / name);
        download.size = std::filesystem::file_size(dir_ / name);
        return download;
    }

    std::optional<std::string> set_bitrate(const std::string& mode,
                                           const std::optional<std::string>& interface) override {
        const std::lock_guard lock(mutex_);
        state_.bitrates.push_back(mode);
        state_.bitrate_interfaces.push_back(interface);
        if (mode != "auto" && mode != "250000" && mode != "500000") {
            return std::string("bad bitrate");
        }
        return std::nullopt;
    }
    [[nodiscard]] canlog::FrameRing::Page frames(std::uint64_t after,
                                                 std::size_t limit) const override {
        const std::lock_guard lock(mutex_);
        state_.frame_asks.emplace_back(after, limit);
        return state_.ring.after(after, limit);
    }
    [[nodiscard]] std::size_t max_page_frames() const override {
        return 3;
    }
    [[nodiscard]] std::string port_name(std::uint8_t port) const override {
        return port == 0 ? "rec0" : "rec1";
    }
    std::vector<canlog::SelfTestCheck> self_test() override {
        return {{"Disk", true, "write ok"}, {"Request to the ECU", false, "hours: timeout"}};
    }

    canlog::RemoveResult remove_file(const std::string& name) override {
        const std::lock_guard lock(mutex_);
        state_.removed.push_back(name);
        return state_.remove_result;
    }

    // What the logger answers and what it was asked. Set by the test between
    // requests; read by the server's threads under the mutex.
    struct State {
        canlog::Status status;
        canlog::Requester::Ticket ticket;
        std::vector<std::pair<std::string, std::optional<std::uint8_t>>> submitted;
        std::map<std::uint32_t, RequestResult> results;
        std::vector<canlog::LogFileInfo> files;
        std::vector<std::string> removed;
        canlog::RemoveResult remove_result = canlog::RemoveResult::removed;
        std::vector<bool> record_commands;
        std::vector<std::int64_t> phone_times;
        std::vector<std::pair<std::string, std::optional<std::string>>> modes;
        ModeSwitch switch_result{true, std::nullopt};
        struct Command {
            std::optional<std::string> bus;
            canlog::Generators::Target target;
            std::string cmd;
        };
        std::vector<Command> emulator_commands;
        CommandResult emulator_result{CommandOutcome::sent, ""};
        std::vector<canlog::ReplayStart> replays;
        int replay_stops = 0;
        ReplayResult replay_result{ReplayOutcome::started, ""};
        bool request_port = true;
        std::vector<std::optional<std::string>> bitrate_interfaces;
        canlog::TimeKeeper::Report time_report;
        std::vector<std::string> bitrates;
        mutable std::vector<std::pair<std::uint64_t, std::size_t>> frame_asks;
        canlog::FrameRing ring{100};
        bool recording = true;
    };
    State& state() {
        return state_;
    }

private:
    mutable std::mutex mutex_;
    State state_;
    std::filesystem::path dir_;
};

// A server with its token file and a client that sends the token.
class Api {
public:
    explicit Api(const std::string& token = kToken) : logger_(dir_.path()) {
        if (!token.empty()) {
            std::ofstream(token_file()) << token << "\n";
        }
        server_ = std::make_unique<canlog::HttpServer>(
            canlog::HttpServer::Settings{.bind = "127.0.0.1",
                                         .port = 0,
                                         .token_file = token_file(),
                                         .threads = 2,
                                         .read_timeout = milliseconds(2000),
                                         .write_timeout = milliseconds(2000),
                                         .max_body_bytes = 256,
                                         .retry = milliseconds(100)},
            logger_);
        REQUIRE(support::wait_until(milliseconds(3000), [this] { return server_->port() != 0; }));
        client_ = std::make_unique<httplib::Client>("127.0.0.1", server_->port());
        client_->set_default_headers({{"X-Token", kToken}});
    }

    FakeLogger& logger() {
        return logger_;
    }
    httplib::Client& client() {
        return *client_;
    }
    [[nodiscard]] std::uint16_t port() const {
        return server_->port();
    }
    [[nodiscard]] const std::filesystem::path& dir() const {
        return dir_.path();
    }

private:
    [[nodiscard]] std::filesystem::path token_file() const {
        return dir_.path() / "token";
    }

    support::TempDir dir_{"canlog_http_"};
    FakeLogger logger_;
    std::unique_ptr<canlog::HttpServer> server_;
    std::unique_ptr<httplib::Client> client_;
};

json body_of(const httplib::Result& result) {
    REQUIRE(result);
    return json::parse(result->body);
}

void check_error(const httplib::Result& result, int status, const std::string& error_code) {
    REQUIRE(result);
    CHECK(result->status == status);
    const json body = json::parse(result->body);
    CHECK(body["error"] == error_code);
    CHECK_FALSE(body["message"].get<std::string>().empty());
}

RequestResult hours_ok() {
    RequestResult r;
    r.id = 17;
    r.kind = "hours";
    r.destination = 0;
    r.outcome = RequestOutcome::ok;
    r.pgn = 65253;
    r.value = {true, "12345.65", "h"};
    r.frames_sent = 1;
    r.t_ms = 1795900000123;
    return r;
}

}  // namespace

TEST_CASE("without the right token: 401 for every method") {
    Api api;
    httplib::Client stranger("127.0.0.1", api.port());
    check_error(stranger.Get("/status"), 401, "unauthorized");
    check_error(stranger.Get("/files"), 401, "unauthorized");
    check_error(stranger.Post("/request", R"({"what":"hours"})", "application/json"), 401,
                "unauthorized");
    stranger.set_default_headers({{"X-Token", kToken + "x"}});
    check_error(stranger.Get("/status"), 401, "unauthorized");
    stranger.set_default_headers({{"X-Token", "s3cret-tokeN"}});
    check_error(stranger.Get("/status"), 401, "unauthorized");
    CHECK(api.logger().state().submitted.empty());
}

TEST_CASE("no token on the logger: everything is refused, nothing breaks") {
    Api api("");
    check_error(api.client().Get("/status"), 401, "unauthorized");
    CHECK(json::parse(api.client().Get("/status")->body)["message"] ==
          "no token is set on the logger");
}

TEST_CASE("status: the documented shape") {
    Api api;
    canlog::Status s;
    s.state = canlog::LoggerState::recording;
    s.uptime_s = 5321;
    s.pi_ms = 1795900000000;
    s.clock = canlog::ClockSource::ntp;
    s.mode = "bench";
    s.modes = {{.name = "logger-2",
                .record = {"rec0", "rec1"},
                .request = "req0",
                .generators = {},
                .replay = {}},
               {.name = "bench",
                .record = {"rec0"},
                .request = "req0",
                .generators = {"B"},
                .replay = {}}};
    s.switching = false;
    s.scenario = "emulator";
    s.scenarios = {"emulator", "other"};
    s.buses = {{.interface = "rec0",
                .state = canlog::LoggerState::recording,
                .bitrate_mode = "auto",
                .bitrates = {250000, 500000},
                .frames_received = 123456,
                .frames_recognized = 120000,
                .bitrate = 250000,
                .frames_per_s = 612,
                .last_frame_age_ms = 4,
                .controller = canlog::CanState::error_active,
                .rx_overruns = 0}};
    s.request_port = canlog::RequestPortStatus{.interface = "req0", .logger_tx = 38};
    s.generators = {
        {.bus = "B",
         .bitrate = 250000,
         .programs = {
             {.program = "bus-gen", .interface = "rec1", .running = true, .restarts = 0},
             {.program = "ecu-sim", .interface = "req1", .running = false, .restarts = 2}}}};
    canlog::ReplayStatus replay;
    replay.file = "a.dump";
    replay.map = {{"rec0", "rec1"}};
    replay.state = canlog::ReplayState::ended;
    replay.progress = 1;
    replay.loops = 1;
    replay.sent = 10;
    replay.failed = 1;
    replay.skipped = 2;
    s.replay = replay;
    s.file = canlog::FileStatus{"20261127T153000_0012_001.dump", 48213504, 1795899000000};
    s.disk = {23100000000ULL, 31000000000ULL, false};
    s.requests_busy = false;
    RequestResult vin;
    vin.id = 18;
    vin.kind = "vin";
    vin.outcome = RequestOutcome::ok;
    vin.value = {true, "TESTVIN0123456789", ""};
    vin.t_ms = 1795900000500;
    s.requests = {hours_ok(), vin};
    s.last_request = vin;
    s.events = {{1795899000000, "bitrate bps=250000"}, {1795900000500, "request id=18"}};
    api.logger().state().status = s;

    const json body = body_of(api.client().Get("/status"));
    CHECK(body["state"] == "recording");
    CHECK(body["uptime_s"] == 5321);
    CHECK(body["pi_ms"] == 1795900000000);
    CHECK(body["clock"] == "ntp");
    CHECK(body["mode"] == "bench");
    CHECK(body["modes"][0] == json{{"name", "logger-2"},
                                   {"record", {"rec0", "rec1"}},
                                   {"request", "req0"},
                                   {"generators", json::array()},
                                   {"replay", json::array()}});
    CHECK(body["modes"][1]["generators"] == json::array({"B"}));
    CHECK(body["switching"] == false);
    CHECK(body["scenario"] == "emulator");
    CHECK(body["scenarios"] == json::array({"emulator", "other"}));
    REQUIRE(body["buses"].size() == 1);
    const json& bus = body["buses"][0];
    CHECK(bus["interface"] == "rec0");
    CHECK(bus["state"] == "recording");
    CHECK(bus["bitrate"] == 250000);
    CHECK(bus["frames_per_s"] == 612);
    CHECK(bus["last_frame_age_ms"] == 4);
    CHECK(bus["controller"] == "error-active");
    CHECK(bus["rx_overruns"] == 0);
    CHECK(body["request_port"] == json{{"interface", "req0"}, {"logger_tx", 38}});
    CHECK(body["generators"][0]["bus"] == "B");
    CHECK(body["generators"][0]["programs"][1] ==
          json{{"program", "ecu-sim"}, {"interface", "req1"}, {"running", false}, {"restarts", 2}});
    CHECK(body["replay"]["state"] == "ended");
    CHECK(body["replay"]["map"] == json::array({json{{"from", "rec0"}, {"to", "rec1"}}}));
    CHECK(body["replay"]["frames_failed"] == 1);
    CHECK(body["replay"]["frames_skipped"] == 2);
    CHECK(body["replay"]["error"].is_null());
    CHECK(body["file"]["name"] == "20261127T153000_0012_001.dump");
    CHECK(body["file"]["size"] == 48213504);
    CHECK(body["file"]["since_ms"] == 1795899000000);
    CHECK(body["disk"]["free"] == 23100000000ULL);
    CHECK(body["disk"]["total"] == 31000000000ULL);
    CHECK(bus["bitrate_mode"] == "auto");
    CHECK(bus["bitrates"] == json::array({250000, 500000}));
    CHECK(bus["frames_received"] == 123456);
    CHECK(bus["frames_recognized"] == 120000);
    CHECK(body["disk"]["low"] == false);
    CHECK(body["requests"]["busy"] == false);
    CHECK(body["requests"]["hours"]["value"] == 12345.65);
    CHECK(body["requests"]["hours"]["unit"] == "h");
    CHECK(body["requests"]["hours"]["result"] == "ok");
    CHECK(body["requests"]["hours"]["t_ms"] == 1795900000123);
    CHECK(body["requests"]["vin"]["value"] == "TESTVIN0123456789");
    CHECK_FALSE(body["requests"]["vin"].contains("unit"));
    CHECK(body["requests"]["last"] == json{{"id", 18}, {"what", "vin"}, {"result", "ok"}});
    CHECK(body["events"] ==
          json::array({json{{"t_ms", 1795899000000}, {"text", "bitrate bps=250000"}},
                       json{{"t_ms", 1795900000500}, {"text", "request id=18"}}}));
}

TEST_CASE("status before anything is known: nulls, not made-up values") {
    Api api;
    const json body = body_of(api.client().Get("/status"));
    CHECK(body["state"] == "detecting");
    CHECK(body["buses"] == json::array());
    CHECK(body["generators"] == json::array());
    CHECK(body["request_port"].is_null());
    CHECK(body["replay"].is_null());
    CHECK(body["scenario"].is_null());
    CHECK(body["file"].is_null());
    CHECK(body["requests"]["last"].is_null());
    CHECK_FALSE(body["requests"].contains("hours"));
    CHECK(body["events"] == json::array());
}

TEST_CASE("POST /request: accepted, busy, no bitrate, and bad bodies") {
    Api api;
    api.logger().state().ticket = {true, 17, RequestOutcome::busy};
    const auto accepted =
        api.client().Post("/request", R"({"what":"hours","dst":0})", "application/json");
    REQUIRE(accepted);
    CHECK(accepted->status == 200);
    CHECK(json::parse(accepted->body) == json{{"id", 17}});
    CHECK(body_of(api.client().Post("/request", R"({"what":"vin"})", "application/json")) ==
          json{{"id", 17}});
    REQUIRE(api.logger().state().submitted.size() == 2);
    CHECK(api.logger().state().submitted[0].first == "hours");
    CHECK(api.logger().state().submitted[0].second == std::optional<std::uint8_t>(0));
    CHECK_FALSE(api.logger().state().submitted[1].second);

    api.logger().state().ticket = {false, 0, RequestOutcome::busy};
    check_error(api.client().Post("/request", R"({"what":"hours"})", "application/json"), 409,
                "busy");
    api.logger().state().ticket = {false, 0, RequestOutcome::no_bitrate};
    check_error(api.client().Post("/request", R"({"what":"hours"})", "application/json"), 409,
                "no_bitrate");

    for (const char* bad : {"", "not json", "[]", R"({"dst":0})", R"({"what":5})",
                            R"({"what":"fuel"})", R"({"what":"hours","dst":256})",
                            R"({"what":"hours","dst":-1})", R"({"what":"hours","dst":"0"})"}) {
        INFO(bad);
        check_error(api.client().Post("/request", bad, "application/json"), 400, "bad_request");
    }
    CHECK(api.logger().state().submitted.size() == 4);
    // Over max_body_bytes.
    const auto big = api.client().Post("/request", std::string(1000, ' '), "application/json");
    REQUIRE(big);
    CHECK(big->status == 413);
}

TEST_CASE("GET /request/{id}: the result, or 404") {
    Api api;
    api.logger().state().results[17] = hours_ok();
    const json body = body_of(api.client().Get("/request/17"));
    CHECK(body == json{{"id", 17},
                       {"what", "hours"},
                       {"dst", 0},
                       {"result", "ok"},
                       {"value", 12345.65},
                       {"unit", "h"},
                       {"frames_sent", 1},
                       {"t_ms", 1795900000123}});
    check_error(api.client().Get("/request/18"), 404, "not_found");
    check_error(api.client().Get("/request/x"), 404, "not_found");
}

TEST_CASE("a request without a value: null, the outcome says why") {
    Api api;
    RequestResult r = hours_ok();
    r.outcome = RequestOutcome::timeout;
    r.value = {};
    api.logger().state().results[17] = r;
    const json body = body_of(api.client().Get("/request/17"));
    CHECK(body["result"] == "timeout");
    CHECK(body["value"].is_null());
}

TEST_CASE("GET /files: the list as the logger gives it") {
    Api api;
    api.logger().state().files = {{"20261127T160000_0012_002.dump", 1000, 1795900000000,
                                   1795900001000, false, std::nullopt, true},
                                  {"20261127T150000_0012_001.dump.zst", 200, 1795896400000,
                                   1795900000000, true, std::string(64, 'a'), false}};
    const json list = body_of(api.client().Get("/files"));
    REQUIRE(list.size() == 2);
    CHECK(list[0] == json{{"name", "20261127T160000_0012_002.dump"},
                          {"size", 1000},
                          {"start_ms", 1795900000000},
                          {"end_ms", 1795900001000},
                          {"compressed", false},
                          {"sha256", nullptr},
                          {"open", true}});
    CHECK(list[1]["sha256"] == std::string(64, 'a'));
    CHECK(list[1]["compressed"] == true);
}

TEST_CASE("GET /files/{name}: the whole file, a Range of it, and a resumed download") {
    Api api;
    std::string contents;
    for (int i = 0; i < 200000; ++i) {
        contents.push_back(static_cast<char>('a' + i % 26));
    }
    const std::string name = "20261127T150000_0012_001.dump.zst";
    std::ofstream(api.dir() / name, std::ios::binary) << contents;

    const auto whole = api.client().Get("/files/" + name);
    REQUIRE(whole);
    CHECK(whole->status == 200);
    CHECK(whole->body == contents);
    CHECK(whole->get_header_value("Content-Type") == "application/octet-stream");

    const auto part = api.client().Get("/files/" + name, {{"Range", "bytes=1000-1999"}});
    REQUIRE(part);
    CHECK(part->status == 206);
    CHECK(part->body == contents.substr(1000, 1000));
    CHECK(part->get_header_value("Content-Range") ==
          "bytes 1000-1999/" + std::to_string(contents.size()));

    // Broken off at 70000: the rest from there.
    const auto rest = api.client().Get("/files/" + name, {{"Range", "bytes=70000-"}});
    REQUIRE(rest);
    CHECK(rest->status == 206);
    CHECK(contents.substr(0, 70000) + rest->body == contents);

    const auto beyond = api.client().Get("/files/" + name, {{"Range", "bytes=300000-"}});
    REQUIRE(beyond);
    CHECK(beyond->status == 416);

    check_error(api.client().Get("/files/20261127T150000_0099_001.dump"), 404, "not_found");
}

TEST_CASE("DELETE /files/{name}: removed, open, or missing") {
    Api api;
    const std::string name = "20261127T150000_0012_001.dump.zst";
    CHECK(body_of(api.client().Delete("/files/" + name)) == json{{"ok", true}});
    api.logger().state().remove_result = canlog::RemoveResult::open;
    check_error(api.client().Delete("/files/" + name), 409, "file_open");
    api.logger().state().remove_result = canlog::RemoveResult::not_found;
    check_error(api.client().Delete("/files/" + name), 404, "not_found");
    CHECK(api.logger().state().removed == std::vector<std::string>(3, name));
}

TEST_CASE("unknown paths and methods are errors in the API's own format") {
    Api api;
    check_error(api.client().Get("/nothing"), 404, "not_found");
    check_error(api.client().Put("/status", "", "application/json"), 404, "not_found");
}

TEST_CASE("a port taken by another program: the server waits and takes it when it is free") {
    httplib::Server squatter;
    const int port = squatter.bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);
    std::thread holder([&squatter] { squatter.listen_after_bind(); });
    squatter.wait_until_ready();

    const support::TempDir dir("canlog_http_port_");
    std::ofstream(dir.path() / "token") << kToken << "\n";
    FakeLogger logger(dir.path());
    const canlog::HttpServer server({.bind = "127.0.0.1",
                                     .port = static_cast<std::uint16_t>(port),
                                     .token_file = dir.path() / "token",
                                     .threads = 1,
                                     .read_timeout = milliseconds(1000),
                                     .write_timeout = milliseconds(1000),
                                     .max_body_bytes = 64,
                                     .retry = milliseconds(100)},
                                    logger);
    std::this_thread::sleep_for(milliseconds(300));
    CHECK(server.port() == 0);
    squatter.stop();
    holder.join();
    REQUIRE(support::wait_until(milliseconds(3000), [&server] { return server.port() != 0; }));
    httplib::Client client("127.0.0.1", port);
    client.set_default_headers({{"X-Token", kToken}});
    const auto result = client.Get("/status");
    REQUIRE(result);
    CHECK(result->status == 200);
}

TEST_CASE("POST /record: stop and start, the state in the answer; bad bodies refused") {
    Api api;
    const auto stopped = api.client().Post("/record", R"({"action":"stop"})", "application/json");
    CHECK(body_of(stopped) == json{{"state", "stopped"}});
    CHECK(body_of(api.client().Post("/record", R"({"action":"start"})", "application/json")) ==
          json{{"state", "recording"}});
    CHECK(api.logger().state().record_commands == std::vector<bool>{false, true});
    for (const char* bad : {"", "{}", R"({"action":"pause"})", R"({"action":1})", "[]"}) {
        INFO(bad);
        check_error(api.client().Post("/record", bad, "application/json"), 400, "bad_request");
    }
    CHECK(api.logger().state().record_commands.size() == 2);
}

TEST_CASE("POST /time: the report of the logger; a time it does not believe is 400") {
    Api api;
    api.logger().state().time_report = {true, 1795900000000, -1500, canlog::ClockSource::phone};
    CHECK(
        body_of(api.client().Post("/time", R"({"phone_ms":1795899998500})", "application/json")) ==
        json{{"pi_ms", 1795900000000}, {"offset_ms", -1500}, {"clock", "phone"}});
    CHECK(api.logger().state().phone_times == std::vector<std::int64_t>{1795899998500});
    api.logger().state().time_report.accepted = false;
    check_error(api.client().Post("/time", R"({"phone_ms":5})", "application/json"), 400,
                "bad_request");
    for (const char* bad : {"", "{}", R"({"phone_ms":"1"})", R"({"phone_ms":1.5})"}) {
        INFO(bad);
        check_error(api.client().Post("/time", bad, "application/json"), 400, "bad_request");
    }
    CHECK(api.logger().state().phone_times.size() == 2);
}

TEST_CASE("POST /mode: switching, already there, an unknown mode or scenario") {
    Api api;
    CHECK(body_of(api.client().Post("/mode", R"({"mode":"logger-2"})", "application/json")) ==
          json{{"switching", true}});
    api.logger().state().switch_result = {false, std::nullopt};
    CHECK(body_of(api.client().Post("/mode", R"({"mode":"generator-2","scenario":"other"})",
                                    "application/json")) == json{{"switching", false}});
    api.logger().state().switch_result = {false, "no mode road"};
    check_error(api.client().Post("/mode", R"({"mode":"road"})", "application/json"), 400,
                "bad_request");
    using Asked = std::pair<std::string, std::optional<std::string>>;
    CHECK(api.logger().state().modes == std::vector<Asked>{{"logger-2", std::nullopt},
                                                           {"generator-2", "other"},
                                                           {"road", std::nullopt}});
    for (const char* bad : {"", "{}", R"({"mode":1})", R"({"mode":"bench","scenario":2})"}) {
        INFO(bad);
        check_error(api.client().Post("/mode", bad, "application/json"), 400, "bad_request");
    }
    CHECK(api.logger().state().modes.size() == 3);
}

TEST_CASE("POST /emulator: sent, no generator, a bad command, the emulator down") {
    using Outcome = canlog::LoggerView::CommandOutcome;
    Api api;
    const char* engine_off = R"({"target":"bus","cmd":"engine off"})";
    CHECK(body_of(api.client().Post("/emulator", engine_off, "application/json")) ==
          json{{"ok", true}});
    api.logger().state().emulator_result = {Outcome::no_generator, "no generator"};
    check_error(api.client().Post("/emulator", engine_off, "application/json"), 409,
                "no_generator");
    api.logger().state().emulator_result = {Outcome::bad_command, "bad command"};
    check_error(api.client().Post("/emulator", engine_off, "application/json"), 400, "bad_request");
    api.logger().state().emulator_result = {Outcome::not_running, "not listening"};
    check_error(api.client().Post("/emulator", R"({"target":"ecu","cmd":"mute","bus":"B"})",
                                  "application/json"),
                503, "emulator_down");
    const auto& commands = api.logger().state().emulator_commands;
    REQUIRE(commands.size() == 4);
    CHECK(commands[0].target == canlog::Generators::Target::bus);
    CHECK(commands[0].cmd == "engine off");
    CHECK_FALSE(commands[0].bus.has_value());
    CHECK(commands[3].bus == "B");
    CHECK(commands[3].target == canlog::Generators::Target::ecu);
    for (const char* bad :
         {"{}", R"({"target":"ecu"})", R"({"target":"car","cmd":"x"})",
          R"({"target":"ecu","cmd":5})", R"({"target":"ecu","cmd":"x","bus":1})"}) {
        INFO(bad);
        check_error(api.client().Post("/emulator", bad, "application/json"), 400, "bad_request");
    }
    CHECK(api.logger().state().emulator_commands.size() == 4);
}

TEST_CASE("POST /replay: started, defaults, no replay port, unknown file, bad bodies; stop") {
    using Outcome = canlog::LoggerView::ReplayOutcome;
    Api api;
    CHECK(body_of(api.client().Post("/replay", R"({"file":"a.dump"})", "application/json")) ==
          json{{"ok", true}});
    CHECK(
        body_of(api.client().Post(
            "/replay",
            R"({"file":"b.dump.zst","loop":true,"speed":2.5,"map":[{"from":"rec0","to":"rec1"}]})",
            "application/json")) == json{{"ok", true}});
    const auto& replays = api.logger().state().replays;
    REQUIRE(replays.size() == 2);
    CHECK(replays[0].file == "a.dump");
    CHECK_FALSE(replays[0].loop);
    CHECK(replays[0].speed == 1.0);
    CHECK(replays[0].map.empty());
    CHECK(replays[1].loop);
    CHECK(replays[1].speed == 2.5);
    REQUIRE(replays[1].map.size() == 1);
    CHECK(replays[1].map[0].to == "rec1");
    api.logger().state().replay_result = {Outcome::no_replay_port, "no replay ports"};
    check_error(api.client().Post("/replay", R"({"file":"a.dump"})", "application/json"), 409,
                "no_replay_port");
    api.logger().state().replay_result = {Outcome::not_found, "no file"};
    check_error(api.client().Post("/replay", R"({"file":"x.dump"})", "application/json"), 404,
                "not_found");
    api.logger().state().replay_result = {Outcome::bad_request, "speed"};
    check_error(api.client().Post("/replay", R"({"file":"a.dump","speed":99})", "application/json"),
                400, "bad_request");
    for (const char* bad :
         {"{}", R"({"file":1})", R"({"file":"a","loop":"yes"})",
          R"({"file":"a","map":[{"from":"rec0"}]})", R"({"file":"a","speed":"x"})"}) {
        INFO(bad);
        check_error(api.client().Post("/replay", bad, "application/json"), 400, "bad_request");
    }
    CHECK(replays.size() == 5);
    CHECK(body_of(api.client().Post("/replay/stop", "{}", "application/json")) ==
          json{{"ok", true}});
    CHECK(api.logger().state().replay_stops == 1);
}

TEST_CASE("POST /request: a mode without a request port refuses") {
    Api api;
    api.logger().state().request_port = false;
    check_error(api.client().Post("/request", R"({"what":"hours"})", "application/json"), 409,
                "no_request_port");
    CHECK(api.logger().state().submitted.empty());
}

TEST_CASE("GET /frames: candump lines, the next number, the frames missed; limit capped") {
    Api api;
    std::vector<canlog::CanRecord> frames(5);
    for (std::uint32_t i = 0; i < 5; ++i) {
        frames[i] = {.t_ns = 1795900000000000000 + i * 1000000LL,
                     .id = (0x18FEE500U + i) | CAN_EFF_FLAG,
                     .len = 2,
                     .data = {0x12, 0x34},
                     .port = static_cast<std::uint8_t>(i % 2)};
    }
    api.logger().state().ring.push(frames);
    const json first = body_of(api.client().Get("/frames?after=0&limit=50"));
    CHECK(first["next"] == 5);
    CHECK(first["dropped"] == 0);
    REQUIRE(first["lines"].size() == 3);  // max_page_frames of the logger
    CHECK(first["lines"][0] == "(1795900000.002000) rec0 18FEE502#1234");
    CHECK(first["lines"][1] == "(1795900000.003000) rec1 18FEE503#1234");
    CHECK(body_of(api.client().Get("/frames?after=5"))["lines"].empty());
    check_error(api.client().Get("/frames?after=x"), 400, "bad_request");
}

TEST_CASE("POST /bitrate: auto or a bitrate of the logger, as text or number") {
    Api api;
    CHECK(body_of(api.client().Post("/bitrate", R"({"bitrate":"auto"})", "application/json")) ==
          json{{"bitrate_mode", "auto"}});
    CHECK(body_of(api.client().Post("/bitrate", R"({"bitrate":500000})", "application/json")) ==
          json{{"bitrate_mode", "500000"}});
    check_error(api.client().Post("/bitrate", R"({"bitrate":"1000000"})", "application/json"), 400,
                "bad_request");
    check_error(api.client().Post("/bitrate", R"({"speed":1})", "application/json"), 400,
                "bad_request");
    CHECK(body_of(api.client().Post("/bitrate", R"({"bitrate":"auto","interface":"rec1"})",
                                    "application/json")) == json{{"bitrate_mode", "auto"}});
    check_error(
        api.client().Post("/bitrate", R"({"bitrate":"auto","interface":1})", "application/json"),
        400, "bad_request");
    CHECK(api.logger().state().bitrates ==
          std::vector<std::string>{"auto", "500000", "1000000", "auto"});
    CHECK(api.logger().state().bitrate_interfaces.back() == "rec1");
    CHECK_FALSE(api.logger().state().bitrate_interfaces.front().has_value());
}

TEST_CASE("POST /selftest: every check with its outcome") {
    Api api;
    const json body = body_of(api.client().Post("/selftest", "{}", "application/json"));
    REQUIRE(body["checks"].size() == 2);
    CHECK(body["checks"][0] == json{{"name", "Disk"}, {"ok", true}, {"detail", "write ok"}});
    CHECK(body["checks"][1]["ok"] == false);
}

TEST_CASE("a compressed file asked for decompressed: the original, with Range") {
    Api api;
    std::string original;
    for (int i = 0; i < 50000; ++i) {
        original += "(1795900000." + std::to_string(100000 + i % 900000) + ") rec0 18FEE500#81C4\n";
    }
    const auto raw = api.dir() / "20261127T150000_0012_001.dump";
    std::ofstream(raw, std::ios::binary) << original;
    const std::atomic<bool> cancel{false};
    REQUIRE(canlog::compress_file(raw, api.dir() / "20261127T150000_0012_001.dump.zst", 3, cancel));

    const auto whole = api.client().Get("/files/20261127T150000_0012_001.dump.zst?decompressed=1");
    REQUIRE(whole);
    CHECK(whole->status == 200);
    CHECK(whole->body == original);
    const auto part = api.client().Get("/files/20261127T150000_0012_001.dump.zst?decompressed=1",
                                       {{"Range", "bytes=700000-700099"}});
    REQUIRE(part);
    CHECK(part->status == 206);
    CHECK(part->body == original.substr(700000, 100));
    // Back to the start after reading ahead: the reader starts over.
    const auto again = api.client().Get("/files/20261127T150000_0012_001.dump.zst?decompressed=1",
                                        {{"Range", "bytes=10-19"}});
    REQUIRE(again);
    CHECK(again->body == original.substr(10, 10));
    // Without the parameter: the compressed bytes themselves.
    const auto compressed = api.client().Get("/files/20261127T150000_0012_001.dump.zst");
    REQUIRE(compressed);
    CHECK(compressed->body.size() < original.size() / 5);
}
