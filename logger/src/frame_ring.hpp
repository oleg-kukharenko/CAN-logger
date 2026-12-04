// The newest frames of the bus for the live stream (GET /frames). Every frame
// gets a sequence number; a reader asks for those after the last it saw and
// learns how many it missed when it was too slow.
//
// Thread-safe: the receiver pushes, the HTTP threads read.
#pragma once

#include "can_record.hpp"

#include <cstdint>
#include <deque>
#include <mutex>
#include <span>
#include <vector>

namespace canlog {

class FrameRing {
public:
    explicit FrameRing(std::size_t capacity);

    void push(std::span<const CanRecord> frames);

    struct Page {
        std::uint64_t next = 0;     // ask with after = next for the following ones
        std::uint64_t dropped = 0;  // frames after `after` already gone from the ring
        std::vector<CanRecord> frames;
    };
    // Frames with numbers > after, oldest first, at most `limit`. after = 0:
    // only the newest `limit` ones (a reader that just came).
    [[nodiscard]] Page after(std::uint64_t after, std::size_t limit) const;

private:
    mutable std::mutex mutex_;
    std::deque<CanRecord> frames_;
    std::size_t capacity_;
    std::uint64_t last_ = 0;  // the number of the newest frame; 0: none yet
};

}  // namespace canlog
