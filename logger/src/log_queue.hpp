// Between the receiving thread and the writing thread: the receiver must
// never wait for the disk (an fdatasync on an SD card can take hundreds of
// milliseconds, the socket buffer of the kernel holds far less).
#pragma once

#include "can_record.hpp"
#include "event_feed.hpp"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace canlog {

struct Marker {
    std::int64_t t_ns = 0;  // CLOCK_REALTIME
    std::string text;
};

// Recording stopped or started (from the phone, or by a change of mode): in
// the queue, so that what came before the command is written before it takes
// effect. A start begins a session recording `interfaces`.
struct RecordCommand {
    bool start = false;
    std::int64_t t_ns = 0;                // CLOCK_REALTIME
    std::string reason;                   // of a stop: "app", "mode"
    std::vector<std::string> interfaces;  // of a start
};

using LogItem = std::variant<CanRecord, Marker, RecordCommand>;

class LogQueue {
public:
    // `capacity` frames; frames that do not fit are dropped and counted.
    // Markers are always taken, and go to `events` as well (when given).
    explicit LogQueue(std::size_t capacity, EventFeed* events = nullptr);

    void push(std::span<const CanRecord> frames);
    void push(Marker marker);
    void push(RecordCommand command);  // always taken, like markers; an event too
    // No more items will come.
    void close();

    struct Batch {
        // In the order they were pushed; frames dropped since the previous
        // batch are told by a marker "lost frames=N where=queue" at the end.
        std::vector<LogItem> items;
        std::uint64_t dropped_frames = 0;  // since the previous batch
        bool closed = false;               // and everything has been taken
    };
    // Waits until there is something to take, the queue is closed or the
    // timeout passes; replaces the contents of `batch`.
    void pop(Batch& batch, std::chrono::nanoseconds timeout);

private:
    EventFeed* events_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::vector<LogItem> items_;
    std::size_t capacity_;
    std::size_t frames_ = 0;
    std::uint64_t dropped_ = 0;
    bool closed_ = false;
};

}  // namespace canlog
