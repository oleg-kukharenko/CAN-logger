// A test's own socket on the CAN interface under test.
#pragma once

#include <doctest.h>

#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace support {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Data = std::array<std::uint8_t, 8>;

struct Frame {
    std::uint32_t id = 0;
    std::uint8_t dlc = 0;
    Data data{};
};

class Bus {
public:
    explicit Bus(const std::string& interface) : fd_(::socket(PF_CAN, SOCK_RAW, CAN_RAW)) {
        sockaddr_can addr{};
        addr.can_family = AF_CAN;
        addr.can_ifindex = static_cast<int>(::if_nametoindex(interface.c_str()));
        if (fd_ < 0 || addr.can_ifindex == 0 ||
            ::bind(fd_, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) < 0) {
            throw std::runtime_error("CAN interface " + interface + " is not usable");
        }
    }
    ~Bus() {
        ::close(fd_);
    }
    Bus(const Bus&) = delete;
    Bus& operator=(const Bus&) = delete;
    Bus(Bus&&) = delete;
    Bus& operator=(Bus&&) = delete;

    // An extended frame of 8 bytes.
    void send(std::uint32_t id, const Data& data) const {
        send_raw(id | CAN_EFF_FLAG, data, 8);
    }

    // `can_id` with its flags, as SocketCAN takes it.
    void send_raw(std::uint32_t can_id, const Data& data, std::uint8_t dlc) const {
        can_frame frame{};
        frame.can_id = can_id;
        frame.can_dlc = dlc;
        std::memcpy(frame.data, data.data(), data.size());
        REQUIRE(::write(fd_, &frame, sizeof frame) == static_cast<ssize_t>(sizeof frame));
    }

    // The next extended frame, or nothing when the deadline passes.
    [[nodiscard]] std::optional<Frame> next(Clock::time_point deadline) const {
        for (;;) {
            const auto left =
                std::chrono::duration_cast<milliseconds>(deadline - Clock::now()).count();
            pollfd p{fd_, POLLIN, 0};
            if (left <= 0 || ::poll(&p, 1, static_cast<int>(left)) <= 0) {
                return std::nullopt;
            }
            can_frame raw{};
            if (::read(fd_, &raw, sizeof raw) != static_cast<ssize_t>(sizeof raw) ||
                (raw.can_id & CAN_EFF_FLAG) == 0) {
                continue;
            }
            Frame frame;
            frame.id = raw.can_id & CAN_EFF_MASK;
            frame.dlc = raw.can_dlc;
            std::memcpy(frame.data.data(), raw.data, frame.data.size());
            return frame;
        }
    }

    [[nodiscard]] std::vector<Frame> collect(milliseconds window) const {
        std::vector<Frame> frames;
        const auto deadline = Clock::now() + window;
        while (auto frame = next(deadline)) {
            frames.push_back(*frame);
        }
        return frames;
    }

    // The first frame accepted by `want` within the timeout.
    [[nodiscard]] std::optional<Frame> wait(milliseconds timeout,
                                            const std::function<bool(const Frame&)>& want) const {
        const auto deadline = Clock::now() + timeout;
        while (auto frame = next(deadline)) {
            if (want(*frame)) {
                return frame;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<Frame> wait_id(milliseconds timeout, std::uint32_t id) const {
        return wait(timeout, [id](const Frame& f) { return f.id == id; });
    }

    void drain() const {
        static_cast<void>(collect(milliseconds(0)));
    }

private:
    int fd_;
};

}  // namespace support
