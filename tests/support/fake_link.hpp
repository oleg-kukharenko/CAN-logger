// A CAN port that only remembers what was asked of it, for the parts of the
// logger that bring ports up and down.
#pragma once

#include "sys/can_link.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace support {

// What all the fake ports of a test were asked, in order: "hat1 up 250000",
// "hat1 down".
class PortLog {
public:
    void add(const std::string& line) {
        const std::lock_guard lock(mutex_);
        lines_.push_back(line);
    }
    [[nodiscard]] std::vector<std::string> lines() const {
        const std::lock_guard lock(mutex_);
        return lines_;
    }
    void clear() {
        const std::lock_guard lock(mutex_);
        lines_.clear();
    }
    // Ports whose start fails.
    void fail(const std::string& port) {
        const std::lock_guard lock(mutex_);
        failing_.push_back(port);
    }
    void heal() {
        const std::lock_guard lock(mutex_);
        failing_.clear();
    }
    [[nodiscard]] bool failing(const std::string& port) const {
        const std::lock_guard lock(mutex_);
        return std::ranges::any_of(failing_, [&port](const std::string& p) { return p == port; });
    }

private:
    mutable std::mutex mutex_;
    std::vector<std::string> lines_;
    std::vector<std::string> failing_;
};

class FakeLink final : public canlog::CanLink {
public:
    FakeLink(std::string name, PortLog& log) : name_(std::move(name)), log_(&log) {}

    void start(std::uint32_t bitrate, canlog::CanMode mode) override {
        check();
        log_->add(name_ + (mode == canlog::CanMode::ListenOnly ? " listen " : " up ") +
                  std::to_string(bitrate));
    }
    void start_transmitter(std::uint32_t bitrate, std::uint32_t restart_ms,
                           std::uint32_t tx_queue_len) override {
        check();
        log_->add(name_ + " up " + std::to_string(bitrate) + " restart " +
                  std::to_string(restart_ms) + " txq " + std::to_string(tx_queue_len));
    }
    void stop() override {
        log_->add(name_ + " down");
    }
    [[nodiscard]] canlog::CanState state() const override {
        return canlog::CanState::error_active;
    }
    [[nodiscard]] canlog::PortSetting setting() const override {
        return {.up = true, .mode = canlog::CanMode::Normal};
    }
    [[nodiscard]] std::uint64_t rx_overruns() const override {
        return 0;
    }

private:
    void check() const {
        if (log_->failing(name_)) {
            throw canlog::CanLinkError("port " + name_ + ": start failed");
        }
    }

    std::string name_;
    PortLog* log_;
};

inline canlog::LinkFactory fake_links(PortLog& log) {
    return [&log](const std::string& name) -> std::unique_ptr<canlog::CanLink> {
        return std::make_unique<FakeLink>(name, log);
    };
}

}  // namespace support
