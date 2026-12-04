#include "sys/request_socket.hpp"

#include "clock.hpp"

#include <linux/can.h>
#include <linux/can/error.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <system_error>

namespace canlog {
namespace {

[[noreturn]] void fail(const std::string& interface, const std::string& what) {
    throw std::system_error(errno, std::generic_category(), "port " + interface + ": " + what);
}

}  // namespace

RequestSocket::RequestSocket(const std::string& interface)
    : fd_(::socket(PF_CAN, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, CAN_RAW)),
      interface_(interface) {
    sockaddr_can address{};
    address.can_family = AF_CAN;
    address.can_ifindex = static_cast<int>(::if_nametoindex(interface.c_str()));
    if (!fd_.valid() || address.can_ifindex == 0) {
        fail(interface, "request socket");
    }
    const int on = 1;
    // Bus-off and controller problems end a request early.
    const can_err_mask_t errors = CAN_ERR_BUSOFF | CAN_ERR_CRTL;
    if (::setsockopt(fd_.get(), SOL_CAN_RAW, CAN_RAW_RECV_OWN_MSGS, &on, sizeof on) != 0 ||
        ::setsockopt(fd_.get(), SOL_CAN_RAW, CAN_RAW_ERR_FILTER, &errors, sizeof errors) != 0 ||
        ::setsockopt(fd_.get(), SOL_SOCKET, SO_TIMESTAMPNS, &on, sizeof on) != 0) {
        fail(interface, "request socket setup");
    }
    if (::bind(fd_.get(), reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
        fail(interface, "request socket");
    }
}

bool RequestSocket::send(std::uint32_t id, std::span<const std::uint8_t> data,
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
        // A full transmit queue: wait for room, as long as allowed.
        if (errno != ENOBUFS && errno != EAGAIN && errno != EINTR) {
            fail(interface_, "frame send");
        }
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0) {
            return false;
        }
        pollfd wait{.fd = fd_.get(), .events = POLLOUT, .revents = 0};
        if (::poll(&wait, 1, static_cast<int>(left.count())) < 0 && errno != EINTR) {
            fail(interface_, "wait for send");
        }
    }
}

void RequestSocket::read(std::vector<Frame>& out) {
    for (;;) {
        can_frame frame{};
        alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(timespec))> control{};
        iovec part{&frame, sizeof frame};
        msghdr message{};
        message.msg_iov = &part;
        message.msg_iovlen = 1;
        message.msg_control = control.data();
        message.msg_controllen = control.size();
        const ssize_t size = ::recvmsg(fd_.get(), &message, 0);
        if (size < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                return;
            }
            fail(interface_, "request frame receive");
        }
        if (size != static_cast<ssize_t>(sizeof frame)) {
            continue;
        }
        Frame received;
        received.own = (message.msg_flags & MSG_CONFIRM) != 0;
        received.record.t_ns = realtime_ns();
        for (cmsghdr* c = CMSG_FIRSTHDR(&message); c != nullptr; c = CMSG_NXTHDR(&message, c)) {
            if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SO_TIMESTAMPNS) {
                timespec time{};
                std::memcpy(&time, CMSG_DATA(c), sizeof time);
                received.record.t_ns =
                    static_cast<std::int64_t>(time.tv_sec) * kNsPerSecond + time.tv_nsec;
            }
        }
        received.record.id = frame.can_id;
        received.record.len = std::min<std::uint8_t>(frame.can_dlc, CAN_MAX_DLEN);
        std::copy_n(std::begin(frame.data), received.record.len, received.record.data.begin());
        out.push_back(received);
    }
}

}  // namespace canlog
