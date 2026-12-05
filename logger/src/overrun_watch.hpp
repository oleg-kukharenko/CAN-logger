// Frames a CAN controller lost because its receive buffers were full, told
// once per growth of the kernel's counter (statistics/rx_over_errors). The
// counter keeps its history across port restarts, so a watch starts from the
// value the counter has when the port is started.
#pragma once

#include <cstdint>

namespace canlog {

class OverrunWatch {
public:
    // The counter now; losses before this are not reported.
    void reset(std::uint64_t count) {
        last_ = count;
    }

    // Frames lost since the last call (or reset); 0 when none. A counter
    // that went down (the interface was made anew) starts a new count.
    [[nodiscard]] std::uint64_t grew(std::uint64_t count) {
        const std::uint64_t lost = count > last_ ? count - last_ : 0;
        last_ = count;
        return lost;
    }

private:
    std::uint64_t last_ = 0;
};

}  // namespace canlog
