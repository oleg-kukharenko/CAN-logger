#include "sys/can_socket.hpp"

#include "clock.hpp"

#include <linux/can.h>
#include <linux/can/error.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <sys/socket.h>
#include <sys/uio.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <system_error>

namespace canlog {
namespace {

// Frames taken per call: bounds the time between two looks at the clock and
// at the other descriptors.

void set_option(int fd, int level, int option, const void* value, socklen_t size,
                const std::string& interface) {
    if (::setsockopt(fd, level, option, value, size) != 0) {
        throw std::system_error(errno, std::generic_category(),
                                "port " + interface + ": socket setup");
    }
}

}  // namespace

CanSocket::CanSocket(const std::string& interface, std::uint32_t receive_buffer)
    : fd_(::socket(PF_CAN, SOCK_RAW | SOCK_CLOEXEC, CAN_RAW)) {
    sockaddr_can address{};
    address.can_family = AF_CAN;
    address.can_ifindex = static_cast<int>(::if_nametoindex(interface.c_str()));
    if (!fd_.valid() || address.can_ifindex == 0) {
        throw std::system_error(errno, std::generic_category(), "port " + interface);
    }
    const can_err_mask_t errors = CAN_ERR_MASK;
    const int on = 1;
    set_option(fd_.get(), SOL_CAN_RAW, CAN_RAW_ERR_FILTER, &errors, sizeof errors, interface);
    set_option(fd_.get(), SOL_SOCKET, SO_TIMESTAMPNS, &on, sizeof on, interface);
    set_option(fd_.get(), SOL_SOCKET, SO_RXQ_OVFL, &on, sizeof on, interface);
    const int buffer = static_cast<int>(receive_buffer);
    if (::setsockopt(fd_.get(), SOL_SOCKET, SO_RCVBUFFORCE, &buffer, sizeof buffer) != 0) {
        set_option(fd_.get(), SOL_SOCKET, SO_RCVBUF, &buffer, sizeof buffer, interface);
    }
    if (::bind(fd_.get(), reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
        throw std::system_error(errno, std::generic_category(), "port " + interface);
    }
}

std::uint32_t CanSocket::receive_buffer() const {
    int size = 0;
    socklen_t length = sizeof size;
    if (::getsockopt(fd_.get(), SOL_SOCKET, SO_RCVBUF, &size, &length) != 0) {
        throw std::system_error(errno, std::generic_category(), "SO_RCVBUF");
    }
    return static_cast<std::uint32_t>(size);
}

std::size_t CanSocket::read(std::vector<CanRecord>& out) {
    std::size_t count = 0;
    while (count < kBatch) {
        can_frame frame{};
        alignas(cmsghdr)
            std::array<char, CMSG_SPACE(sizeof(timespec)) + CMSG_SPACE(sizeof(std::uint32_t))>
                control{};
        iovec part{&frame, sizeof frame};
        msghdr message{};
        message.msg_iov = &part;
        message.msg_iovlen = 1;
        message.msg_control = control.data();
        message.msg_controllen = control.size();
        const ssize_t size = ::recvmsg(fd_.get(), &message, MSG_DONTWAIT);
        if (size < 0) {
            // ENETDOWN is reported once when the port is restarted (bitrate
            // detection does that); the socket stays usable.
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ENETDOWN) {
                break;
            }
            throw std::system_error(errno, std::generic_category(), "CAN frame receive");
        }
        if (size != static_cast<ssize_t>(sizeof frame)) {
            continue;
        }
        CanRecord record;
        record.t_ns = realtime_ns();
        for (cmsghdr* c = CMSG_FIRSTHDR(&message); c != nullptr; c = CMSG_NXTHDR(&message, c)) {
            if (c->cmsg_level != SOL_SOCKET) {
                continue;
            }
            if (c->cmsg_type == SO_TIMESTAMPNS) {
                timespec time{};
                std::memcpy(&time, CMSG_DATA(c), sizeof time);
                record.t_ns = static_cast<std::int64_t>(time.tv_sec) * kNsPerSecond + time.tv_nsec;
            } else if (c->cmsg_type == SO_RXQ_OVFL) {
                std::uint32_t total = 0;
                std::memcpy(&total, CMSG_DATA(c), sizeof total);
                dropped_ += static_cast<std::uint32_t>(total - kernel_dropped_);
                kernel_dropped_ = total;
            }
        }
        record.id = frame.can_id;
        record.len = std::min<std::uint8_t>(frame.can_dlc, CAN_MAX_DLEN);
        std::copy_n(std::begin(frame.data), record.len, record.data.begin());
        out.push_back(record);
        ++count;
    }
    return count;
}

}  // namespace canlog
