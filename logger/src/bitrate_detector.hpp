// Bitrate of a bus, found without transmitting: the port stays listen-only
// and is tried on each bitrate in turn until valid frames arrive.
//
// The algorithm is that of libcancore (libs/cancore, core_on_frame /
// core_on_tick), kept per object so that every recording port has its own
// detection: a bus whose bitrate is not found yet does not hold up another.
#pragma once

#include "can_record.hpp"
#include "sys/can_link.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace canlog {

class BitrateDetector {
public:
    struct Settings {
        std::vector<std::uint32_t> bitrates;  // one: no detection, the port starts on it
        std::uint32_t window_ms = 0;          // without valid frames: try the next bitrate
        std::uint32_t frames = 0;             // valid frames in a row that settle the bitrate
    };

    // Starts the port, listen-only, on the first bitrate. Throws CanLinkError.
    BitrateDetector(Settings settings, CanLink& link);

    // Feed these while bitrate() is 0. on_tick may restart the port on the
    // next bitrate and throws CanLinkError when that fails.
    void on_frame(const CanRecord& frame, std::int64_t mono_ns);
    void on_bus_error();
    void on_tick(std::int64_t mono_ns);

    // 0 while detecting.
    [[nodiscard]] std::uint32_t bitrate() const {
        return bitrate_;
    }

private:
    void try_bitrate(std::size_t index);

    Settings settings_;
    CanLink* link_;
    std::size_t index_ = 0;              // of the bitrate being tried
    std::optional<std::int64_t> since_;  // of the current window; set by the first tick
    std::uint32_t run_ = 0;              // valid frames in a row
    std::uint32_t in_window_ = 0;        // valid frames in the current window
    std::uint32_t bitrate_ = 0;
};

}  // namespace canlog
