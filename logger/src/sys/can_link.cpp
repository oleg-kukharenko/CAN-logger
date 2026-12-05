#include "sys/can_link.hpp"

#include "sys/unique_fd.hpp"

#include <libsocketcan.h>
#include <linux/can.h>
#include <linux/can/netlink.h>
#include <linux/sockios.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>

namespace canlog {
namespace {

// Kernel interfaces (sysfs), not settings.
constexpr std::string_view kNetDevices = "/sys/class/net";
constexpr std::string_view kVirtualDevices = "/sys/devices/virtual";

// IFF_UP of the interface; CanLinkError when it is gone.
bool interface_up(const std::string& interface) {
    std::ifstream file(std::filesystem::path(kNetDevices) / interface / "flags");
    unsigned flags = 0;
    file >> std::hex >> flags;
    if (!file) {
        throw CanLinkError("no port " + interface);
    }
    return (flags & IFF_UP) != 0;
}

class NetlinkCanLink final : public CanLink {
public:
    explicit NetlinkCanLink(std::string interface) : interface_(std::move(interface)) {}

    void start(std::uint32_t bitrate, CanMode mode) override {
        const char* name = interface_.c_str();
        step(can_do_stop(name), "stop");
        step(can_set_bitrate(name, bitrate), "bitrate " + std::to_string(bitrate) + " bit/s");
        can_ctrlmode wanted{};
        wanted.mask = CAN_CTRLMODE_LISTENONLY;
        wanted.flags = mode == CanMode::ListenOnly ? CAN_CTRLMODE_LISTENONLY : 0;
        step(can_set_ctrlmode(name, &wanted), "mode");
        // The port is started only in the mode that was asked for: a
        // recording port that came up able to transmit would acknowledge the
        // frames of the vehicle.
        can_ctrlmode actual{};
        step(can_get_ctrlmode(name, &actual), "read mode");
        if ((actual.flags & CAN_CTRLMODE_LISTENONLY) != wanted.flags) {
            throw CanLinkError("port " + interface_ + ": the controller did not accept the mode");
        }
        step(can_do_start(name), "start");
    }

    void start_transmitter(std::uint32_t bitrate, std::uint32_t restart_ms,
                           std::uint32_t tx_queue_len) override {
        const char* name = interface_.c_str();
        step(can_do_stop(name), "stop");
        step(can_set_bitrate(name, bitrate), "bitrate " + std::to_string(bitrate) + " bit/s");
        can_ctrlmode wanted{};
        wanted.mask = CAN_CTRLMODE_LISTENONLY;
        step(can_set_ctrlmode(name, &wanted), "mode");
        step(can_set_restart_ms(name, restart_ms), "restart-ms");
        set_tx_queue_len(tx_queue_len);
        step(can_do_start(name), "start");
    }

    void stop() override {
        step(can_do_stop(interface_.c_str()), "stop");
    }

    [[nodiscard]] CanState state() const override {
        int state = 0;
        step(can_get_state(interface_.c_str(), &state), "read state");
        switch (state) {
            case CAN_STATE_ERROR_ACTIVE:
                return CanState::error_active;
            case CAN_STATE_ERROR_WARNING:
                return CanState::error_warning;
            case CAN_STATE_ERROR_PASSIVE:
                return CanState::error_passive;
            case CAN_STATE_BUS_OFF:
                return CanState::bus_off;
            default:
                return CanState::stopped;
        }
    }

    [[nodiscard]] PortSetting setting() const override {
        if (!interface_up(interface_)) {
            return {};
        }
        can_ctrlmode actual{};
        step(can_get_ctrlmode(interface_.c_str(), &actual), "read mode");
        return {.up = true,
                .mode = (actual.flags & CAN_CTRLMODE_LISTENONLY) != 0 ? CanMode::ListenOnly
                                                                      : CanMode::Normal};
    }

    [[nodiscard]] std::uint64_t rx_overruns() const override {
        return canlog::rx_overruns(interface_);
    }

private:
    void set_tx_queue_len(std::uint32_t frames) const {
        const UniqueFd fd(::socket(AF_CAN, SOCK_RAW | SOCK_CLOEXEC, CAN_RAW));
        ifreq request{};
        interface_.copy(request.ifr_name, IFNAMSIZ - 1);
        request.ifr_qlen = static_cast<int>(frames);
        if (fd.get() < 0 || ::ioctl(fd.get(), SIOCSIFTXQLEN, &request) != 0) {
            throw CanLinkError("port " + interface_ + ": transmit queue length failed");
        }
    }

    void step(int result, const std::string& what) const {
        if (result != 0) {
            throw CanLinkError("port " + interface_ + ": " + what + " failed");
        }
    }

    std::string interface_;
};

class VirtualCanLink final : public CanLink {
public:
    explicit VirtualCanLink(std::string interface) : interface_(std::move(interface)) {}

    void start(std::uint32_t /*bitrate*/, CanMode /*mode*/) override {
        if (!interface_up(interface_)) {
            throw CanLinkError("virtual port " + interface_ + " is down");
        }
    }

    void start_transmitter(std::uint32_t /*bitrate*/, std::uint32_t /*restart_ms*/,
                           std::uint32_t /*tx_queue_len*/) override {
        start(0, CanMode::Normal);
    }

    void stop() override {}

    [[nodiscard]] CanState state() const override {
        return CanState::error_active;
    }

    [[nodiscard]] PortSetting setting() const override {
        return {.up = interface_up(interface_), .mode = CanMode::ListenOnly};
    }

    [[nodiscard]] std::uint64_t rx_overruns() const override {
        return canlog::rx_overruns(interface_);
    }

private:
    std::string interface_;
};

}  // namespace

const char* can_state_name(CanState state) {
    switch (state) {
        case CanState::error_active:
            return "error_active";
        case CanState::error_warning:
            return "error_warning";
        case CanState::error_passive:
            return "error_passive";
        case CanState::bus_off:
            return "bus_off";
        case CanState::stopped:
            return "stopped";
    }
    return "stopped";
}

std::uint64_t rx_overruns(const std::string& interface) {
    std::ifstream file(std::filesystem::path(kNetDevices) / interface / "statistics" /
                       "rx_over_errors");
    std::uint64_t count = 0;
    file >> count;
    return file ? count : 0;
}

std::unique_ptr<CanLink> make_can_link(const std::string& interface) {
    std::error_code error;
    const auto device =
        std::filesystem::canonical(std::filesystem::path(kNetDevices) / interface, error);
    if (error) {
        throw CanLinkError("no port " + interface);
    }
    const std::filesystem::path virtual_devices(kVirtualDevices);
    const auto [end, _] =
        std::mismatch(virtual_devices.begin(), virtual_devices.end(), device.begin(), device.end());
    if (end == virtual_devices.end()) {
        return std::make_unique<VirtualCanLink>(interface);
    }
    return std::make_unique<NetlinkCanLink>(interface);
}

}  // namespace canlog
