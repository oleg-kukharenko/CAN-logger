#include "frame_ring.hpp"

#include <algorithm>

namespace canlog {

FrameRing::FrameRing(std::size_t capacity) : capacity_(capacity) {}

void FrameRing::push(std::span<const CanRecord> frames) {
    const std::lock_guard lock(mutex_);
    for (const CanRecord& frame : frames) {
        frames_.push_back(frame);
        ++last_;
    }
    while (frames_.size() > capacity_) {
        frames_.pop_front();
    }
}

FrameRing::Page FrameRing::after(std::uint64_t after, std::size_t limit) const {
    const std::lock_guard lock(mutex_);
    Page page;
    // A number from before a restart of the logger: a new reader.
    if (after > last_) {
        after = 0;
    }
    const std::uint64_t first = last_ + 1 - frames_.size();  // the number of frames_.front()
    std::uint64_t from = after + 1;
    if (after == 0) {
        from = last_ >= limit ? last_ - limit + 1 : 1;
    }
    if (from < first) {
        page.dropped = after == 0 ? 0 : first - from;
        from = first;
    }
    if (from > last_) {
        page.next = last_;
        return page;
    }
    const std::uint64_t count = std::min<std::uint64_t>(limit, last_ - from + 1);
    const auto begin = frames_.begin() + static_cast<std::ptrdiff_t>(from - first);
    page.frames.assign(begin, begin + static_cast<std::ptrdiff_t>(count));
    page.next = from + count - 1;
    return page;
}

}  // namespace canlog
