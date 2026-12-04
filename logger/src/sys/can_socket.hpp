// Receiving side of a CAN interface: a raw SocketCAN socket that delivers
// data frames and error frames with the receive time of the kernel.
//
// The class has no way to transmit: the recording port never sends.
#pragma once

#include "can_record.hpp"
#include "sys/unique_fd.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace canlog {

class CanSocket {
public:
    // `receive_buffer` bytes of kernel buffer: what the socket holds while
    // the reader is busy. More than net.core.rmem_max needs CAP_NET_ADMIN;
    // without it the kernel's limit is taken (receive_buffer() tells).
    // Throws std::system_error when the interface does not exist.
    CanSocket(const std::string& interface, std::uint32_t receive_buffer);

    // For poll().
    [[nodiscard]] int fd() const {
        return fd_.get();
    }

    // Frames taken by one read() at most.
    static constexpr std::size_t kBatch = 256;

    // Appends the frames waiting in the socket, at most one batch; returns
    // their number (kBatch: more may be waiting). Never blocks.
    std::size_t read(std::vector<CanRecord>& out);

    // Bytes, as the kernel reports them (it doubles the asked size for its
    // bookkeeping).
    [[nodiscard]] std::uint32_t receive_buffer() const;

    // Frames the kernel dropped because this socket's buffer was full, since
    // the socket was opened.
    [[nodiscard]] std::uint64_t dropped() const {
        return dropped_;
    }

private:
    UniqueFd fd_;
    std::uint32_t kernel_dropped_ = 0;  // the kernel's 32-bit counter, wraps
    std::uint64_t dropped_ = 0;
};

}  // namespace canlog
