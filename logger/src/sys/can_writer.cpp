#include "sys/can_writer.hpp"

#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <iterator>
#include <system_error>

namespace canlog {

CanWriter::CanWriter(const std::string& interface)
    : fd_(::socket(PF_CAN, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, CAN_RAW)) {
    sockaddr_can address{};
    address.can_family = AF_CAN;
    address.can_ifindex = static_cast<int>(::if_nametoindex(interface.c_str()));
    if (!fd_.valid() || address.can_ifindex == 0) {
        throw std::system_error(errno, std::generic_category(), "port " + interface + ": socket");
    }
    // No filter: nothing is received.
    if (::setsockopt(fd_.get(), SOL_CAN_RAW, CAN_RAW_FILTER, nullptr, 0) != 0 ||
        ::bind(fd_.get(), reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
        throw std::system_error(errno, std::generic_category(), "port " + interface + ": socket");
    }
}

bool CanWriter::send(std::uint32_t id, std::span<const std::uint8_t> data,
                     std::chrono::milliseconds timeout) {
    can_frame frame{};
    frame.can_id = id;
    frame.can_dlc = static_cast<std::uint8_t>(std::min<std::size_t>(data.size(), CAN_MAX_DLEN));
    std::copy_n(data.begin(), frame.can_dlc, std::begin(frame.data));
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        if (::write(fd_.get(), &frame, sizeof frame) == static_cast<ssize_t>(sizeof frame)) {
            return true;
        }
        if (errno != ENOBUFS && errno != EAGAIN && errno != EINTR) {
            return false;  // the port is down or gone
        }
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0) {
            return false;
        }
        pollfd wait{.fd = fd_.get(), .events = POLLOUT, .revents = 0};
        if (::poll(&wait, 1, static_cast<int>(left.count())) < 0 && errno != EINTR) {
            return false;
        }
    }
}

}  // namespace canlog
