#include "http_server.hpp"

#include "log.hpp"
#include "log_format.hpp"
#include "sys/file_io.hpp"

#include <httplib.h>
#include <sys/socket.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <fstream>
#include <limits>
#include <memory>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace canlog {
namespace {

using nlohmann::json;

constexpr std::string_view kTokenHeader = "X-Token";
constexpr const char* kJson = "application/json; charset=utf-8";
constexpr const char* kBinary = "application/octet-stream";
constexpr std::size_t kChunk = std::size_t{64} * 1024;  // of a download, per write to the socket
constexpr std::uint64_t kMaxAddress = 0xFF;
constexpr std::chrono::milliseconds kStopPoll{10};  // J1939: one byte

// The codes of the API and those of plain HTTP use.
namespace code {
constexpr const char* unauthorized = "unauthorized";
constexpr const char* busy = "busy";
constexpr const char* no_bitrate = "no_bitrate";
constexpr const char* file_open = "file_open";
constexpr const char* no_generator = "no_generator";
constexpr const char* no_request_port = "no_request_port";
constexpr const char* no_replay_port = "no_replay_port";
constexpr const char* emulator_down = "emulator_down";
constexpr const char* bad_request = "bad_request";
constexpr const char* not_found = "not_found";
constexpr const char* internal = "internal";
}  // namespace code

void error(httplib::Response& res, int status, const char* error_code, const std::string& message) {
    res.status = status;
    res.set_content(json{{"error", error_code}, {"message", message}}.dump(), kJson);
}

void reply(httplib::Response& res, const json& body) {
    res.status = httplib::StatusCode::OK_200;
    res.set_content(body.dump(), kJson);
}

// A comparison that takes as long whatever the first different byte is.
bool same_token(const std::string& expected, const std::string& given) {
    if (expected.empty() || expected.size() != given.size()) {
        return false;
    }
    unsigned char difference = 0;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        difference |= static_cast<unsigned char>(expected[i] ^ given[i]);
    }
    return difference == 0;
}

std::string read_token(const std::filesystem::path& file) {
    std::ifstream in(file);
    std::string token;
    std::getline(in, token);
    while (!token.empty() && (token.back() == '\r' || token.back() == ' ')) {
        token.pop_back();
    }
    return token;
}

// "error-active", as ip(8) prints the states.
std::string controller_name(CanState state) {
    std::string name = can_state_name(state);
    for (char& c : name) {
        if (c == '_') {
            c = '-';
        }
    }
    return name;
}

// A number stays a number in JSON; a text a string; no value, null.
json value_of(const RequestValue& value) {
    if (!value.available) {
        return nullptr;
    }
    if (value.unit.empty()) {
        return value.text;
    }
    return json::parse(value.text);
}

json request_json(const RequestResult& r) {
    json body{{"id", r.id},
              {"what", r.kind},
              {"dst", r.destination},
              {"result", request_outcome_name(r.outcome)},
              {"value", value_of(r.value)},
              {"frames_sent", r.frames_sent},
              {"t_ms", r.t_ms}};
    if (!r.value.unit.empty()) {
        body["unit"] = r.value.unit;
    }
    return body;
}

json optional_text(const std::optional<std::string>& text) {
    return text ? json(*text) : json(nullptr);
}

json map_json(const std::vector<ReplayMap>& map) {
    json out = json::array();
    for (const auto& m : map) {
        out.push_back({{"from", m.from}, {"to", m.to}});
    }
    return out;
}

json status_json(const Status& s) {
    json buses = json::array();
    for (const BusStatus& b : s.buses) {
        json bus{{"interface", b.interface},
                 {"state", logger_state_name(b.state)},
                 {"bitrate", b.bitrate},
                 {"bitrate_mode", b.bitrate_mode},
                 {"bitrates", b.bitrates},
                 {"frames_received", b.frames_received},
                 {"frames_recognized", b.frames_recognized},
                 {"frames_per_s", b.frames_per_s},
                 {"last_frame_age_ms", nullptr},
                 {"controller", controller_name(b.controller)},
                 {"rx_overruns", b.rx_overruns}};
        if (b.last_frame_age_ms) {
            bus["last_frame_age_ms"] = *b.last_frame_age_ms;
        }
        buses.push_back(std::move(bus));
    }
    json modes = json::array();
    for (const ModeInfo& m : s.modes) {
        modes.push_back({{"name", m.name},
                         {"record", m.record},
                         {"request", optional_text(m.request)},
                         {"generators", m.generators},
                         {"replay", m.replay}});
    }
    json generators = json::array();
    for (const auto& g : s.generators) {
        json programs = json::array();
        for (const auto& p : g.programs) {
            programs.push_back({{"program", p.program},
                                {"interface", p.interface},
                                {"running", p.running},
                                {"restarts", p.restarts}});
        }
        generators.push_back({{"bus", g.bus}, {"bitrate", g.bitrate}, {"programs", programs}});
    }
    json replay = nullptr;
    if (s.replay) {
        const ReplayStatus& r = *s.replay;
        replay = {{"file", r.file},
                  {"loop", r.loop},
                  {"speed", r.speed},
                  {"map", map_json(r.map)},
                  {"state", replay_state_name(r.state)},
                  {"error", r.error.empty() ? json(nullptr) : json(r.error)},
                  {"progress", r.progress},
                  {"loops", r.loops},
                  {"frames_sent", r.sent},
                  {"frames_failed", r.failed},
                  {"frames_skipped", r.skipped}};
    }
    json request_port = nullptr;
    if (s.request_port) {
        request_port = {{"interface", s.request_port->interface},
                        {"logger_tx", s.request_port->logger_tx}};
    }
    json requests{{"busy", s.requests_busy}};
    for (const RequestResult& r : s.requests) {
        json last{{"value", value_of(r.value)},
                  {"t_ms", r.t_ms},
                  {"result", request_outcome_name(r.outcome)}};
        if (!r.value.unit.empty()) {
            last["unit"] = r.value.unit;
        }
        requests[r.kind] = std::move(last);
    }
    requests["last"] = nullptr;
    if (s.last_request) {
        requests["last"] = {{"id", s.last_request->id},
                            {"what", s.last_request->kind},
                            {"result", request_outcome_name(s.last_request->outcome)}};
    }
    json body{{"mode", s.mode},
              {"modes", std::move(modes)},
              {"switching", s.switching},
              {"scenario", optional_text(s.scenario)},
              {"scenarios", s.scenarios},
              {"state", logger_state_name(s.state)},
              {"uptime_s", s.uptime_s},
              {"pi_ms", s.pi_ms},
              {"clock", clock_source_name(s.clock)},
              {"buses", std::move(buses)},
              {"request_port", std::move(request_port)},
              {"generators", std::move(generators)},
              {"replay", std::move(replay)},
              {"file", nullptr},
              {"disk", {{"free", s.disk.free}, {"total", s.disk.total}, {"low", s.disk.low}}},
              {"requests", std::move(requests)},
              {"events", json::array()}};
    for (const EventFeed::Event& e : s.events) {
        body["events"].push_back({{"t_ms", e.t_ms}, {"text", e.text}});
    }
    if (s.file) {
        body["file"] = {
            {"name", s.file->name}, {"size", s.file->size}, {"since_ms", s.file->since_ms}};
    }
    return body;
}

json files_json(const std::vector<LogFileInfo>& files) {
    json list = json::array();
    for (const LogFileInfo& f : files) {
        list.push_back({{"name", f.name},
                        {"size", f.size},
                        {"start_ms", f.start_ms},
                        {"end_ms", f.end_ms},
                        {"compressed", f.compressed},
                        {"sha256", f.sha256 ? json(*f.sha256) : json(nullptr)},
                        {"open", f.open}});
    }
    return list;
}

}  // namespace

HttpServer::HttpServer(const Settings& settings, LoggerView& logger)
    : settings_(settings), logger_(logger), token_(read_token(settings.token_file)) {
    if (token_.empty()) {
        log_line("HTTP: no token in " + settings_.token_file.string() +
                 ": every request will get 401");
    }
    thread_ = std::thread([this] { run(); });
}

HttpServer::~HttpServer() {
    std::unique_lock lock(mutex_);
    stop_ = true;
    wake_.notify_all();
    // stop() does nothing to a server that is bound but not yet listening,
    // so it waits until the server listens; and it is given once: a second
    // stop() while the server still finishes its connections closes a closed
    // socket (the library asserts on that).
    std::shared_ptr<httplib::Server> stopped;
    while (!finished_) {
        if (server_ && server_ != stopped && server_->is_running()) {
            server_->stop();
            stopped = server_;
        }
        wake_.wait_for(lock, kStopPoll);
    }
    lock.unlock();
    thread_.join();
}

std::shared_ptr<httplib::Server> HttpServer::make_server() {
    auto server = std::make_shared<httplib::Server>();
    const std::size_t threads = settings_.threads;
    // The library takes ownership of the queue it is handed.
    server->new_task_queue = [threads] {
        return new httplib::ThreadPool(threads);  // NOLINT(cppcoreguidelines-owning-memory)
    };
    // The library's default adds SO_REUSEPORT: a second process of the same
    // user could then share the port, and the kernel would hand the phone's
    // connections to either. SO_REUSEADDR alone: a restart takes the port at
    // once, a running program keeps it to itself.
    server->set_socket_options([](socket_t socket) {
        const int on = 1;
        ::setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    });
    server->set_read_timeout(settings_.read_timeout);
    server->set_write_timeout(settings_.write_timeout);
    server->set_payload_max_length(settings_.max_body_bytes);
    routes(*server);
    return server;
}

void HttpServer::run() noexcept {
    std::unique_lock lock(mutex_);
    bool reported = false;
    while (!stop_) {
        // A server whose bind failed is spent (the library decommissions it):
        // every attempt has a new one.
        server_ = make_server();
        const std::shared_ptr<httplib::Server> server = server_;
        lock.unlock();
        int port = settings_.port;
        bool bound = false;
        if (port == 0) {
            port = server->bind_to_any_port(settings_.bind);
            bound = port > 0;
        } else {
            bound = server->bind_to_port(settings_.bind, port);
        }
        if (bound) {
            port_ = static_cast<std::uint16_t>(port);
            log_line("HTTP: listening on " + settings_.bind + ":" + std::to_string(port));
            server->listen_after_bind();  // until stop()
            lock.lock();
            break;
        }
        if (!reported) {
            log_line("HTTP: port " + std::to_string(settings_.port) + " is busy, retrying every " +
                     std::to_string(settings_.retry.count()) + " ms");
            reported = true;
        }
        lock.lock();
        server_.reset();
        wake_.wait_for(lock, settings_.retry, [this] { return stop_; });
    }
    finished_ = true;
    wake_.notify_all();
}

void HttpServer::routes(httplib::Server& server) {
    server.set_pre_routing_handler([this](const httplib::Request& req, httplib::Response& res) {
        return check_token(req, res);
    });
    server.set_error_handler(&on_error);
    server.set_exception_handler(&on_exception);
    server.Get("/status", [this](const httplib::Request& req, httplib::Response& res) {
        get_status(req, res);
    });
    server.Get("/frames", [this](const httplib::Request& req, httplib::Response& res) {
        get_frames(req, res);
    });
    server.Post("/bitrate", [this](const httplib::Request& req, httplib::Response& res) {
        post_bitrate(req, res);
    });
    server.Post("/selftest", [this](const httplib::Request& req, httplib::Response& res) {
        post_selftest(req, res);
    });
    server.Post("/mode", [this](const httplib::Request& req, httplib::Response& res) {
        post_mode(req, res);
    });
    server.Post("/emulator", [this](const httplib::Request& req, httplib::Response& res) {
        post_emulator(req, res);
    });
    server.Post("/replay", [this](const httplib::Request& req, httplib::Response& res) {
        post_replay(req, res);
    });
    server.Post("/replay/stop", [this](const httplib::Request& req, httplib::Response& res) {
        post_replay_stop(req, res);
    });
    server.Post("/time", [this](const httplib::Request& req, httplib::Response& res) {
        post_time(req, res);
    });
    server.Post("/record", [this](const httplib::Request& req, httplib::Response& res) {
        post_record(req, res);
    });
    server.Post("/request", [this](const httplib::Request& req, httplib::Response& res) {
        post_request(req, res);
    });
    server.Get(R"(/request/(\d{1,9}))", [this](const httplib::Request& req,
                                               httplib::Response& res) { get_request(req, res); });
    server.Get("/files", [this](const httplib::Request& req, httplib::Response& res) {
        get_files(req, res);
    });
    server.Get(R"(/files/([^/]+))",
               [this](const httplib::Request& req, httplib::Response& res) { get_file(req, res); });
    server.Delete(R"(/files/([^/]+))", [this](const httplib::Request& req, httplib::Response& res) {
        delete_file(req, res);
    });
}

httplib::Server::HandlerResponse HttpServer::check_token(const httplib::Request& req,
                                                         httplib::Response& res) const {
    if (same_token(token_, req.get_header_value(std::string(kTokenHeader)))) {
        return httplib::Server::HandlerResponse::Unhandled;
    }
    error(res, httplib::StatusCode::Unauthorized_401, code::unauthorized,
          token_.empty() ? "no token is set on the logger" : "wrong token");
    return httplib::Server::HandlerResponse::Handled;
}

// Only what no handler has answered: an unknown path or method, a body over
// the limit.
void HttpServer::on_error(const httplib::Request& /*req*/, httplib::Response& res) {
    if (!res.body.empty()) {
        return;
    }
    if (res.status == httplib::StatusCode::NotFound_404) {
        error(res, res.status, code::not_found, "no such API method");
    } else {
        error(res, res.status, code::bad_request, "request not accepted");
    }
}

void HttpServer::on_exception(const httplib::Request& /*req*/, httplib::Response& res,
                              const std::exception_ptr& failure) {
    std::string what;
    try {
        std::rethrow_exception(failure);
    } catch (const std::exception& e) {
        what = e.what();
    } catch (...) {
        what = "unknown error";
    }
    log_line("HTTP: " + what);
    error(res, httplib::StatusCode::InternalServerError_500, code::internal, what);
}

void HttpServer::get_status(const httplib::Request& /*req*/, httplib::Response& res) const {
    reply(res, status_json(logger_.status()));
}

void HttpServer::post_time(const httplib::Request& req, httplib::Response& res) {
    const json body = json::parse(req.body, nullptr, false);
    if (!body.is_object() || !body.contains("phone_ms") || !body["phone_ms"].is_number_integer()) {
        error(res, httplib::StatusCode::BadRequest_400, code::bad_request,
              R"(expected {"phone_ms": MILLISECONDS})");
        return;
    }
    const auto report = logger_.phone_time(body["phone_ms"].get<std::int64_t>());
    if (!report.accepted) {
        error(res, httplib::StatusCode::BadRequest_400, code::bad_request,
              "the phone time is not plausible: is the phone clock set?");
        return;
    }
    reply(res, {{"pi_ms", report.pi_ms},
                {"offset_ms", report.offset_ms},
                {"clock", clock_source_name(report.clock)}});
}

void HttpServer::get_frames(const httplib::Request& req, httplib::Response& res) const {
    std::uint64_t after = 0;
    std::size_t limit = logger_.max_page_frames();
    try {
        if (req.has_param("after")) {
            after = std::stoull(req.get_param_value("after"));
        }
        if (req.has_param("limit")) {
            limit = std::min<std::size_t>(limit, std::stoul(req.get_param_value("limit")));
        }
    } catch (const std::logic_error&) {
        error(res, httplib::StatusCode::BadRequest_400, code::bad_request,
              "after and limit are non-negative integers");
        return;
    }
    const auto page = logger_.frames(after, limit);
    json lines = json::array();
    std::string line;
    for (const CanRecord& frame : page.frames) {
        line.clear();
        append_frame_line(line, logger_.port_name(frame.port), frame);
        line.pop_back();  // the newline
        lines.push_back(line);
    }
    reply(res, {{"next", page.next}, {"dropped", page.dropped}, {"lines", std::move(lines)}});
}

void HttpServer::post_bitrate(const httplib::Request& req, httplib::Response& res) {
    const json body = json::parse(req.body, nullptr, false);
    std::string mode;
    if (body.is_object() && body.contains("bitrate")) {
        const json& b = body["bitrate"];
        if (b.is_string()) {
            mode = b.get<std::string>();
        } else if (b.is_number_unsigned()) {
            mode = std::to_string(b.get<std::uint64_t>());
        }
    }
    std::optional<std::string> interface;
    if (body.is_object() && body.contains("interface")) {
        if (body["interface"].is_string()) {
            interface = body["interface"].get<std::string>();
        } else {
            mode.clear();
        }
    }
    if (mode.empty()) {
        error(res, httplib::StatusCode::BadRequest_400, code::bad_request,
              R"(expected {"bitrate": "auto" | BITRATE, "interface": PORT (optional)})");
        return;
    }
    if (const auto failed = logger_.set_bitrate(mode, interface)) {
        error(res, httplib::StatusCode::BadRequest_400, code::bad_request, *failed);
        return;
    }
    reply(res, {{"bitrate_mode", mode}});
}

void HttpServer::post_selftest(const httplib::Request& /*req*/, httplib::Response& res) {
    json checks = json::array();
    for (const SelfTestCheck& c : logger_.self_test()) {
        checks.push_back({{"name", c.name}, {"ok", c.ok}, {"detail", c.detail}});
    }
    reply(res, {{"checks", std::move(checks)}});
}

void HttpServer::post_mode(const httplib::Request& req, httplib::Response& res) {
    const json body = json::parse(req.body, nullptr, false);
    const bool valid = body.is_object() && body.contains("mode") && body["mode"].is_string() &&
                       (!body.contains("scenario") || body["scenario"].is_string());
    if (!valid) {
        error(res, httplib::StatusCode::BadRequest_400, code::bad_request,
              R"(expected {"mode": NAME, "scenario": NAME (optional)})");
        return;
    }
    std::optional<std::string> scenario;
    if (body.contains("scenario")) {
        scenario = body["scenario"].get<std::string>();
    }
    const auto result = logger_.switch_mode(body["mode"].get<std::string>(), scenario);
    if (result.error) {
        error(res, httplib::StatusCode::BadRequest_400, code::bad_request, *result.error);
        return;
    }
    reply(res, {{"switching", result.switching}});
}

void HttpServer::post_emulator(const httplib::Request& req, httplib::Response& res) {
    const json body = json::parse(req.body, nullptr, false);
    const bool valid = body.is_object() && body.contains("target") && body["target"].is_string() &&
                       (body["target"] == "bus" || body["target"] == "ecu") &&
                       body.contains("cmd") && body["cmd"].is_string() &&
                       (!body.contains("bus") || body["bus"].is_string());
    if (!valid) {
        error(res, httplib::StatusCode::BadRequest_400, code::bad_request,
              R"(expected {"target": "bus" | "ecu", "cmd": COMMAND, "bus": NAME (optional)})");
        return;
    }
    const auto target = body["target"] == "bus" ? Generators::Target::bus : Generators::Target::ecu;
    std::optional<std::string> bus;
    if (body.contains("bus")) {
        bus = body["bus"].get<std::string>();
    }
    const auto result = logger_.emulator_command(bus, target, body["cmd"].get<std::string>());
    switch (result.outcome) {
        case LoggerView::CommandOutcome::sent:
            reply(res, {{"ok", true}});
            break;
        case LoggerView::CommandOutcome::no_generator:
            error(res, httplib::StatusCode::Conflict_409, code::no_generator, result.message);
            break;
        case LoggerView::CommandOutcome::bad_command:
            error(res, httplib::StatusCode::BadRequest_400, code::bad_request, result.message);
            break;
        case LoggerView::CommandOutcome::not_running:
            error(res, httplib::StatusCode::ServiceUnavailable_503, code::emulator_down,
                  result.message);
            break;
    }
}

// {"file": NAME, "loop": BOOL, "speed": NUMBER, "map": [{"from": IF, "to": PORT}]}; all
// but the file optional.
void HttpServer::post_replay(const httplib::Request& req, httplib::Response& res) {
    const json body = json::parse(req.body, nullptr, false);
    ReplayStart replay;
    bool valid = body.is_object() && body.contains("file") && body["file"].is_string() &&
                 (!body.contains("loop") || body["loop"].is_boolean()) &&
                 (!body.contains("speed") || body["speed"].is_number()) &&
                 (!body.contains("map") || body["map"].is_array());
    if (valid) {
        replay.file = body["file"].get<std::string>();
        replay.loop = body.value("loop", false);
        replay.speed = body.value("speed", 1.0);
        for (const json& m : body.value("map", json::array())) {
            if (!m.is_object() || !m.contains("from") || !m["from"].is_string() ||
                !m.contains("to") || !m["to"].is_string()) {
                valid = false;
                break;
            }
            replay.map.push_back({m["from"].get<std::string>(), m["to"].get<std::string>()});
        }
    }
    if (!valid) {
        error(
            res, httplib::StatusCode::BadRequest_400, code::bad_request,
            R"(expected {"file": NAME, "loop": BOOL, "speed": NUMBER, "map": [{"from": IF, "to": PORT}]})");
        return;
    }
    const auto result = logger_.start_replay(replay);
    switch (result.outcome) {
        case LoggerView::ReplayOutcome::started:
            reply(res, {{"ok", true}});
            break;
        case LoggerView::ReplayOutcome::no_replay_port:
            error(res, httplib::StatusCode::Conflict_409, code::no_replay_port, result.message);
            break;
        case LoggerView::ReplayOutcome::not_found:
            error(res, httplib::StatusCode::NotFound_404, code::not_found, result.message);
            break;
        case LoggerView::ReplayOutcome::bad_request:
            error(res, httplib::StatusCode::BadRequest_400, code::bad_request, result.message);
            break;
    }
}

void HttpServer::post_replay_stop(const httplib::Request& /*req*/, httplib::Response& res) {
    logger_.stop_replay();
    reply(res, {{"ok", true}});
}

void HttpServer::post_record(const httplib::Request& req, httplib::Response& res) {
    const json body = json::parse(req.body, nullptr, false);
    const bool valid = body.is_object() && body.contains("action") && body["action"].is_string() &&
                       (body["action"] == "start" || body["action"] == "stop");
    if (!valid) {
        error(res, httplib::StatusCode::BadRequest_400, code::bad_request,
              R"(expected {"action": "start" | "stop"})");
        return;
    }
    const bool recording = logger_.set_recording(body["action"] == "start");
    reply(res, {{"state", recording ? "recording" : "stopped"}});
}

void HttpServer::post_request(const httplib::Request& req, httplib::Response& res) {
    const json body = json::parse(req.body, nullptr, false);
    if (!body.is_object() || !body.contains("what") || !body["what"].is_string()) {
        error(res, httplib::StatusCode::BadRequest_400, code::bad_request,
              R"(expected {"what": KIND, "dst": ADDRESS})");
        return;
    }
    const auto what = body["what"].get<std::string>();
    if (!logger_.has_request_port()) {
        error(res, httplib::StatusCode::Conflict_409, code::no_request_port,
              "the mode makes no requests");
        return;
    }
    if (!logger_.knows_request(what)) {
        error(res, httplib::StatusCode::BadRequest_400, code::bad_request,
              "unknown request kind: " + what);
        return;
    }
    std::optional<std::uint8_t> destination;
    if (body.contains("dst")) {
        const json& dst = body["dst"];
        if (!dst.is_number_unsigned() || dst.get<std::uint64_t>() > kMaxAddress) {
            error(res, httplib::StatusCode::BadRequest_400, code::bad_request,
                  "dst is a bus address, 0..255");
            return;
        }
        destination = dst.get<std::uint8_t>();
    }
    const auto ticket = logger_.submit_request(what, destination);
    if (ticket.accepted) {
        reply(res, {{"id", ticket.id}});
    } else if (ticket.refusal == RequestOutcome::no_bitrate) {
        error(res, httplib::StatusCode::Conflict_409, code::no_bitrate,
              "the bus bitrate is not known yet");
    } else {
        error(res, httplib::StatusCode::Conflict_409, code::busy,
              "another request is running, or the last one was just now");
    }
}

void HttpServer::get_request(const httplib::Request& req, httplib::Response& res) const {
    const auto id = static_cast<std::uint32_t>(std::stoul(req.matches[1].str()));
    const auto result = logger_.request(id);
    if (!result) {
        error(res, httplib::StatusCode::NotFound_404, code::not_found,
              "no request " + std::to_string(id));
        return;
    }
    reply(res, request_json(*result));
}

void HttpServer::get_files(const httplib::Request& /*req*/, httplib::Response& res) const {
    reply(res, files_json(logger_.files()));
}

void HttpServer::get_file(const httplib::Request& req, httplib::Response& res) const {
    const std::string name = req.matches[1].str();
    const bool decompressed = req.get_param_value("decompressed") == "1";
    std::optional<Download> download;
    try {
        download = logger_.open_file(name, decompressed);
    } catch (const std::runtime_error& e) {
        error(res, httplib::StatusCode::Conflict_409, code::bad_request, e.what());
        return;
    }
    if (!download) {
        error(res, httplib::StatusCode::NotFound_404, code::not_found, "no file " + name);
        return;
    }
    if (download->size > std::numeric_limits<std::size_t>::max()) {
        error(res, httplib::StatusCode::InternalServerError_500, code::internal,
              "the file is too large for this platform");
        return;
    }
    // Shared: the provider is copied by the library and lives until the
    // response is sent. Range requests are the library's: it asks for the
    // part they want.
    auto file = std::make_shared<Download>(std::move(*download));
    res.set_header("Content-Disposition", "attachment; filename=\"" + name + "\"");
    res.set_content_provider(
        static_cast<std::size_t>(file->size), kBinary,
        [file, name](std::size_t offset, std::size_t length, httplib::DataSink& sink) {
            std::vector<char> buffer(std::min(length, kChunk));
            const auto bytes = std::as_writable_bytes(std::span(buffer));
            const std::size_t got = file->decompressed
                                        ? file->decompressed->read_at(offset, bytes)
                                        : read_at(file->fd.get(), offset, bytes, name);
            if (got == 0) {
                return false;  // shorter than at the start: give up the response
            }
            return sink.write(buffer.data(), got);
        });
}

void HttpServer::delete_file(const httplib::Request& req, httplib::Response& res) {
    const std::string name = req.matches[1].str();
    switch (logger_.remove_file(name)) {
        case RemoveResult::removed:
            reply(res, {{"ok", true}});
            break;
        case RemoveResult::open:
            error(res, httplib::StatusCode::Conflict_409, code::file_open,
                  "the file is being written: it can be deleted after rotation");
            break;
        case RemoveResult::not_found:
            error(res, httplib::StatusCode::NotFound_404, code::not_found, "no file " + name);
            break;
    }
}

}  // namespace canlog
