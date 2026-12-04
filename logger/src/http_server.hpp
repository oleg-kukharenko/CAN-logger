// The HTTP API of the logger: HTTP/1.1 and JSON over the Wi-Fi
// link with the phone.
//
// Every request carries "X-Token"; without the right one the answer is 401.
// Errors are an HTTP status and {"error": CODE, "message": TEXT}.
//
// The server runs in threads of its own and never touches the recording: it
// only calls the LoggerView. When its port cannot be taken (another program
// holds it) it says so in the log and tries again; the recording does not
// wait for it.
#pragma once

#include "logger_view.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <httplib.h>

namespace canlog {

class HttpServer {
public:
    struct Settings {
        std::string bind;
        std::uint16_t port = 0;  // 0: any free one (tests); see port()
        std::filesystem::path token_file;
        std::uint32_t threads = 0;
        std::chrono::milliseconds read_timeout{};
        std::chrono::milliseconds write_timeout{};
        std::uint32_t max_body_bytes = 0;
        std::chrono::milliseconds retry{};
    };

    // Starts serving in the background. The token is read once, here: a
    // missing or empty file leaves the API answering 401 to everything (and
    // the log says why), while the recording goes on.
    HttpServer(const Settings& settings, LoggerView& logger);
    ~HttpServer();
    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;
    HttpServer(HttpServer&&) = delete;
    HttpServer& operator=(HttpServer&&) = delete;

    // The port it listens on, once it does; 0 before.
    [[nodiscard]] std::uint16_t port() const {
        return port_.load();
    }

private:
    std::shared_ptr<httplib::Server> make_server();
    void routes(httplib::Server& server);
    void run() noexcept;

    // One per method of the API.
    httplib::Server::HandlerResponse check_token(const httplib::Request& req,
                                                 httplib::Response& res) const;
    static void on_error(const httplib::Request& req, httplib::Response& res);
    static void on_exception(const httplib::Request& req, httplib::Response& res,
                             const std::exception_ptr& failure);
    void get_status(const httplib::Request& req, httplib::Response& res) const;
    void post_record(const httplib::Request& req, httplib::Response& res);
    void post_time(const httplib::Request& req, httplib::Response& res);
    void post_mode(const httplib::Request& req, httplib::Response& res);
    void get_frames(const httplib::Request& req, httplib::Response& res) const;
    void post_bitrate(const httplib::Request& req, httplib::Response& res);
    void post_selftest(const httplib::Request& req, httplib::Response& res);
    void post_emulator(const httplib::Request& req, httplib::Response& res);
    void post_replay(const httplib::Request& req, httplib::Response& res);
    void post_replay_stop(const httplib::Request& req, httplib::Response& res);
    void post_request(const httplib::Request& req, httplib::Response& res);
    void get_request(const httplib::Request& req, httplib::Response& res) const;
    void get_files(const httplib::Request& req, httplib::Response& res) const;
    void get_file(const httplib::Request& req, httplib::Response& res) const;
    void delete_file(const httplib::Request& req, httplib::Response& res);

    Settings settings_;
    LoggerView& logger_;
    std::string token_;  // empty: none could be read
    std::atomic<std::uint16_t> port_{0};
    std::mutex mutex_;
    std::condition_variable wake_;
    std::shared_ptr<httplib::Server> server_;  // guarded by mutex_: the current attempt
    bool stop_ = false;                        // guarded by mutex_
    bool finished_ = false;                    // guarded by mutex_: the thread is done
    std::thread thread_;                       // the last member: starts when the rest is ready
};

}  // namespace canlog
