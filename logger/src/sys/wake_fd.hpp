// Descriptors that wake a poll() loop: one raised by code (WakeFd), one
// raised by SIGINT and SIGTERM (StopSignal).
#pragma once

#include "sys/unique_fd.hpp"

namespace canlog {

class WakeFd {
public:
    WakeFd();
    [[nodiscard]] int fd() const {
        return fd_.get();
    }
    // Makes fd() readable until clear(). Safe to call from any thread.
    void raise() const;
    void clear() const;

private:
    UniqueFd fd_;
};

// Blocks SIGINT and SIGTERM for the calling thread and the threads it starts
// later; fd() becomes readable when one of them arrives. Create it before
// any other thread.
class StopSignal {
public:
    StopSignal();
    [[nodiscard]] int fd() const {
        return fd_.get();
    }

private:
    UniqueFd fd_;
};

}  // namespace canlog
