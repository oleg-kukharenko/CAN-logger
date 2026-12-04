#include "generators.hpp"

#include "clock.hpp"
#include "log.hpp"

#include <algorithm>
#include <chrono>
#include <exception>
#include <system_error>
#include <utility>

namespace canlog {
namespace {

// The names of the programs, of their FIFOs and outputs: BUS-PROGRAM.ctl.
constexpr const char* kBusGen = "bus-gen";
constexpr const char* kEcuSim = "ecu-sim";
constexpr const char* kFifoSuffix = ".ctl";
constexpr const char* kOutputSuffix = ".log";
constexpr const char* kScenarioSuffix = ".yaml";

}  // namespace

Generators::Generators(GeneratorsConfig settings, const DeviceConfig& device, LogQueue& markers,
                       LinkFactory make_link)
    : settings_(std::move(settings)),
      restart_ms_(device.restart_ms),
      tx_queue_len_(device.tx_queue_len),
      markers_(&markers),
      make_link_(std::move(make_link)) {}

Generators::~Generators() {
    stop();
}

std::filesystem::path Generators::scenario_file(const std::string& scenario) const {
    return settings_.scenario_dir / (scenario + kScenarioSuffix);
}

std::vector<std::string> Generators::scenarios() const {
    std::vector<std::string> names;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(settings_.scenario_dir, error)) {
        if (entry.is_regular_file() && entry.path().extension() == kScenarioSuffix) {
            names.push_back(entry.path().stem().string());
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

void Generators::start(const std::vector<GeneratorRole>& roles, const std::string& scenario,
                       std::int64_t now_ns) {
    stop();
    if (roles.empty()) {
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(settings_.run_dir, error);
    const std::lock_guard lock(mutex_);
    scenario_ = scenario;
    for (const GeneratorRole& role : roles) {
        for (const auto& [name, path, interface] :
             {std::tuple{kBusGen, settings_.bus_gen, role.bus_gen},
              std::tuple{kEcuSim, settings_.ecu_sim, role.ecu_sim}}) {
            Program p;
            p.bus = role.bus;
            p.name = name;
            p.path = path;
            p.interface = interface;
            p.bitrate = role.bitrate;
            const std::string base = role.bus + "-" + name;
            p.fifo = settings_.run_dir / (base + kFifoSuffix);
            p.output = settings_.run_dir / (base + kOutputSuffix);
            p.start_at_ns = now_ns;
            programs_.push_back(std::move(p));
        }
    }
    // One after another, in the order of the settings: the ports first
    // (bringing up two MCP2515s of one SPI bus at once froze the Pi).
    for (Program& p : programs_) {
        run(p, now_ns);
    }
}

void Generators::run(Program& p, std::int64_t now_ns) {
    if (!p.port_up) {
        try {
            if (!p.link) {
                p.link = make_link_(p.interface);
            }
            p.link->start_transmitter(p.bitrate, restart_ms_, tx_queue_len_);
            p.port_up = true;
        } catch (const CanLinkError& e) {
            if (p.restarts == 0 || p.start_at_ns == now_ns) {
                log_line(e.what());
            }
            mark("generator_port_failed bus=" + p.bus + " interface=" + p.interface);
            p.start_at_ns = now_ns + std::int64_t{settings_.restart_delay_ms} * kNsPerMs;
            return;
        }
    }
    try {
        p.process = std::make_unique<ChildProcess>(
            std::vector<std::string>{p.path.string(), "--config",
                                     scenario_file(scenario_.value_or("")).string(), "--bus", p.bus,
                                     "--interface", p.interface, "--control-fifo", p.fifo.string()},
            p.output);
    } catch (const std::system_error& e) {
        log_line(e.what());
        p.start_at_ns = now_ns + std::int64_t{settings_.restart_delay_ms} * kNsPerMs;
        return;
    }
    mark("generator_start bus=" + p.bus + " program=" + p.name + " interface=" + p.interface +
         " scenario=" + scenario_.value_or(""));
    log_line("generator " + p.bus + ": " + p.name + " on " + p.interface + " started");
}

void Generators::poll(std::int64_t now_ns) {
    const std::lock_guard lock(mutex_);
    for (Program& p : programs_) {
        if (p.process) {
            const auto how = p.process->poll();
            if (!how) {
                continue;
            }
            mark("generator_end bus=" + p.bus + " program=" + p.name + " how=" + *how);
            log_line("generator " + p.bus + ": " + p.name + " ended (" + *how + "), again in " +
                     std::to_string(settings_.restart_delay_ms) + " ms");
            p.process.reset();
            p.start_at_ns = now_ns + std::int64_t{settings_.restart_delay_ms} * kNsPerMs;
            ++p.restarts;
        } else if (now_ns >= p.start_at_ns) {
            run(p, now_ns);
        }
    }
}

void Generators::stop() {
    const std::lock_guard lock(mutex_);
    for (Program& p : programs_) {
        if (p.process) {
            const std::string how =
                p.process->stop(std::chrono::milliseconds(settings_.stop_timeout_ms));
            log_line("generator " + p.bus + ": " + p.name + " stopped (" + how + ")");
            p.process.reset();
        }
    }
    for (Program& p : programs_) {
        if (p.link && p.port_up) {
            try {
                p.link->stop();
            } catch (const CanLinkError& e) {
                log_line(e.what());
            }
        }
    }
    if (!programs_.empty()) {
        mark("generator_stop scenario=" + scenario_.value_or(""));
    }
    programs_.clear();
    scenario_.reset();
}

std::vector<Generators::BusStatus> Generators::status() const {
    const std::lock_guard lock(mutex_);
    std::vector<BusStatus> result;
    for (const Program& p : programs_) {
        if (result.empty() || result.back().bus != p.bus) {
            result.push_back({.bus = p.bus, .bitrate = p.bitrate, .programs = {}});
        }
        result.back().programs.push_back({.program = p.name,
                                          .interface = p.interface,
                                          .running = p.process && p.process->running(),
                                          .restarts = p.restarts});
    }
    return result;
}

std::optional<std::string> Generators::scenario() const {
    const std::lock_guard lock(mutex_);
    return scenario_;
}

std::optional<std::filesystem::path> Generators::fifo(const std::string& bus, Target target) const {
    const std::lock_guard lock(mutex_);
    const char* name = target == Target::bus ? kBusGen : kEcuSim;
    for (const Program& p : programs_) {
        if (p.bus == bus && p.name == name) {
            return p.fifo;
        }
    }
    return std::nullopt;
}

std::vector<std::string> Generators::buses() const {
    const std::lock_guard lock(mutex_);
    std::vector<std::string> result;
    for (const Program& p : programs_) {
        if (result.empty() || result.back() != p.bus) {
            result.push_back(p.bus);
        }
    }
    return result;
}

void Generators::mark(const std::string& text) {
    markers_->push(Marker{realtime_ns(), text});
}

}  // namespace canlog
