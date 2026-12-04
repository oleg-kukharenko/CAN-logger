#include "log_queue.hpp"

#include "clock.hpp"

#include <algorithm>
#include <utility>

namespace canlog {

LogQueue::LogQueue(std::size_t capacity, EventFeed* events)
    : events_(events), capacity_(capacity) {}

void LogQueue::push(std::span<const CanRecord> frames) {
    if (frames.empty()) {
        return;
    }
    {
        const std::lock_guard lock(mutex_);
        const std::size_t taken = std::min(frames.size(), capacity_ - frames_);
        items_.insert(items_.end(), frames.begin(),
                      frames.begin() + static_cast<std::ptrdiff_t>(taken));
        frames_ += taken;
        dropped_ += frames.size() - taken;
    }
    ready_.notify_one();
}

void LogQueue::push(Marker marker) {
    if (events_ != nullptr) {
        events_->add(marker.t_ns, marker.text);
    }
    {
        const std::lock_guard lock(mutex_);
        items_.emplace_back(std::move(marker));
    }
    ready_.notify_one();
}

void LogQueue::push(RecordCommand command) {
    if (events_ != nullptr) {
        events_->add(command.t_ns,
                     std::string(command.start ? "start" : "stop") + " reason=" + command.reason);
    }
    {
        const std::lock_guard lock(mutex_);
        items_.emplace_back(command);
    }
    ready_.notify_one();
}

void LogQueue::close() {
    {
        const std::lock_guard lock(mutex_);
        closed_ = true;
    }
    ready_.notify_one();
}

void LogQueue::pop(Batch& batch, std::chrono::nanoseconds timeout) {
    batch.items.clear();
    std::unique_lock lock(mutex_);
    ready_.wait_for(lock, timeout, [this] { return !items_.empty() || dropped_ > 0 || closed_; });
    batch.items.swap(items_);
    batch.dropped_frames = std::exchange(dropped_, 0);
    batch.closed = closed_;
    frames_ = 0;
    lock.unlock();
    if (batch.dropped_frames > 0) {
        Marker lost{realtime_ns(),
                    "lost frames=" + std::to_string(batch.dropped_frames) + " where=queue"};
        if (events_ != nullptr) {
            events_->add(lost.t_ns, lost.text);
        }
        batch.items.emplace_back(std::move(lost));
    }
}

}  // namespace canlog
