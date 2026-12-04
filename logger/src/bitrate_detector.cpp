#include "bitrate_detector.hpp"

#include "clock.hpp"

#include <stdexcept>
#include <utility>

namespace canlog {

BitrateDetector::BitrateDetector(Settings settings, CanLink& link)
    : settings_(std::move(settings)), link_(&link) {
    if (settings_.bitrates.empty()) {
        throw std::invalid_argument("BitrateDetector: no bitrate");
    }
    if (settings_.bitrates.size() == 1) {
        link_->start(settings_.bitrates.front(), CanMode::ListenOnly);
        bitrate_ = settings_.bitrates.front();
        return;
    }
    try_bitrate(0);
}

void BitrateDetector::try_bitrate(std::size_t index) {
    index_ = index;
    run_ = 0;
    in_window_ = 0;
    link_->start(settings_.bitrates[index_], CanMode::ListenOnly);
}

void BitrateDetector::on_frame(const CanRecord& /*frame*/, std::int64_t /*mono_ns*/) {
    if (bitrate_ != 0) {
        return;
    }
    ++in_window_;
    if (++run_ >= settings_.frames) {
        bitrate_ = settings_.bitrates[index_];
    }
}

void BitrateDetector::on_bus_error() {
    if (bitrate_ == 0) {
        run_ = 0;
    }
}

void BitrateDetector::on_tick(std::int64_t mono_ns) {
    if (bitrate_ != 0) {
        return;
    }
    if (!since_) {
        since_ = mono_ns;
        return;
    }
    if (mono_ns - *since_ < std::int64_t{settings_.window_ms} * kNsPerMs) {
        return;
    }
    // A window without a single valid frame: the wrong bitrate (or a silent
    // bus). Only frames of the current window count: one left from before
    // the switch must not pin the detector to this bitrate.
    since_ = mono_ns;
    if (in_window_ == 0) {
        try_bitrate((index_ + 1) % settings_.bitrates.size());
    } else {
        in_window_ = 0;
    }
}

}  // namespace canlog
