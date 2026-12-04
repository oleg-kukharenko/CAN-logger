#include "frame_merger.hpp"

#include <algorithm>
#include <cstddef>

namespace canlog {

void FrameMerger::add(std::span<const CanRecord> frames, bool complete) {
    held_.insert(held_.end(), frames.begin(), frames.end());
    if (!complete && !frames.empty()) {
        limit_ns_ = std::min(limit_ns_, frames.back().t_ns);
    }
}

void FrameMerger::take(std::int64_t cutoff_ns, std::vector<CanRecord>& out) {
    const std::int64_t limit = std::min(cutoff_ns, limit_ns_);
    limit_ns_ = INT64_MAX;
    std::stable_sort(held_.begin(), held_.end(),
                     [](const CanRecord& a, const CanRecord& b) { return a.t_ns < b.t_ns; });
    const auto split =
        std::upper_bound(held_.begin(), held_.end(), limit,
                         [](std::int64_t t, const CanRecord& frame) { return t < frame.t_ns; });
    out.assign(held_.begin(), split);
    held_.erase(held_.begin(), split);
}

void FrameMerger::flush(std::vector<CanRecord>& out) {
    take(INT64_MAX, out);
}

}  // namespace canlog
