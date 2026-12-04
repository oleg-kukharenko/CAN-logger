// canlog-recorder: the CAN logger daemon.
//
//   canlog-recorder --config FILE [--check-config]
//
// Every setting comes from FILE. --check-config validates the file and exits:
// 0 the file is accepted, 2 it is rejected (the reason goes to stderr).
// Without it the program records until SIGTERM or SIGINT; 1 means that the
// port or the disk failed.
#include "canlog/config.hpp"
#include "log.hpp"
#include "recorder.hpp"
#include "sys/can_link.hpp"
#include "sys/wake_fd.hpp"

#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace {

constexpr int kExitUsage = 64;  // EX_USAGE
constexpr int kExitConfig = 2;

struct Options {
    std::string config_file;
    bool check_only = false;
};

std::optional<Options> parse_args(std::span<const char* const> args) {
    Options options;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        if (arg == "--config" && i + 1 < args.size()) {
            options.config_file = args[++i];
        } else if (arg == "--check-config") {
            options.check_only = true;
        } else {
            return std::nullopt;
        }
    }
    if (options.config_file.empty()) {
        return std::nullopt;
    }
    return options;
}

int record(const canlog::Config& config) {
    try {
        const canlog::StopSignal stop;  // before the threads of the recorder
        canlog::record(config, &canlog::make_can_link, CANLOG_VERSION, stop.fd());
        return EXIT_SUCCESS;
    } catch (const std::exception& e) {
        canlog::log_line(e.what());
        return EXIT_FAILURE;
    }
}

}  // namespace

int main(int argc, char** argv) {
    const auto options = parse_args({argv, static_cast<std::size_t>(argc)});
    if (!options) {
        std::cerr << "canlog-recorder " CANLOG_VERSION
                     "\n"
                     "usage: canlog-recorder --config FILE [--check-config]\n";
        return kExitUsage;
    }
    try {
        const auto config = canlog::Config::load(options->config_file);
        if (options->check_only) {
            std::cout << options->config_file << ": settings accepted\n";
            return EXIT_SUCCESS;
        }
        return record(config);
    } catch (const canlog::ConfigError& e) {
        std::cerr << e.what() << '\n';
        return kExitConfig;
    }
}
