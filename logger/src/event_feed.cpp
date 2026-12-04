#include "event_feed.hpp"

#include "clock.hpp"

#include <algorithm>
#include <utility>

namespace canlog {

EventFeed::EventFeed(std::size_t keep) : keep_(std::max<std::size_t>(keep, 1)) {}

void EventFeed::add(std::int64_t t_ns, std::string text) {
    const std::lock_guard lock(mutex_);
    events_.push_back({t_ns / kNsPerMs, std::move(text)});
    while (events_.size() > keep_) {
        events_.pop_front();
    }
}

std::vector<EventFeed::Event> EventFeed::last() const {
    const std::lock_guard lock(mutex_);
    return {events_.begin(), events_.end()};
}

}  // namespace canlog
