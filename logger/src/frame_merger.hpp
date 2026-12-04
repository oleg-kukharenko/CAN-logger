// Frames of several recording ports into one stream in time order.
//
// Each turn the receiving thread reads every socket; a frame received by
// the kernel before the turn began is then in one of them, so the frames up
// to that moment (the cutoff) can go out sorted. Later ones wait for the next
// turn: another port may still deliver an earlier frame. A socket read only
// up to its batch limit lowers the cutoff to its last frame, because it may
// hold more.
#pragma once

#include "can_record.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace canlog {

class FrameMerger {
public:
    // Frames of one port, in the order the socket gave them (its own order
    // is that of the kernel). `complete`: the socket was read to the end.
    void add(std::span<const CanRecord> frames, bool complete);

    // The frames up to `cutoff_ns` (CLOCK_REALTIME of the start of the turn,
    // lowered by add()), sorted by time; ties keep the order of add().
    // Replaces the contents of `out`.
    void take(std::int64_t cutoff_ns, std::vector<CanRecord>& out);

    // Everything still held, sorted: when the ports go away.
    void flush(std::vector<CanRecord>& out);

    [[nodiscard]] std::size_t held() const {
        return held_.size();
    }

private:
    std::vector<CanRecord> held_;
    std::int64_t limit_ns_ = INT64_MAX;  // lowered by an incomplete read in this turn
};

}  // namespace canlog
