// The last events of the logger, for the status: every marker of the
// log goes here as well, also while the recording is stopped (nothing is
// written then, but the phone still sees what happens).
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace canlog {

class EventFeed {
public:
    struct Event {
        std::int64_t t_ms = 0;  // CLOCK_REALTIME
        std::string text;       // as in the log, after "canlog "
    };

    // Keeps the last `keep` events (at least one).
    explicit EventFeed(std::size_t keep);

    void add(std::int64_t t_ns, std::string text);
    // Oldest first.
    [[nodiscard]] std::vector<Event> last() const;

private:
    mutable std::mutex mutex_;
    std::deque<Event> events_;  // guarded by mutex_
    std::size_t keep_;
};

}  // namespace canlog
