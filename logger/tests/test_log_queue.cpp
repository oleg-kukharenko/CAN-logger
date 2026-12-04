#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "log_queue.hpp"

#include <chrono>
#include <cstdint>
#include <thread>
#include <variant>
#include <vector>

namespace {

using canlog::CanRecord;
using canlog::LogQueue;
using canlog::Marker;
using namespace std::chrono_literals;

std::vector<CanRecord> frames(std::uint32_t first_id, std::size_t count) {
    std::vector<CanRecord> result(count);
    for (std::size_t i = 0; i < count; ++i) {
        result[i].id = first_id + static_cast<std::uint32_t>(i);
    }
    return result;
}

}  // namespace

TEST_CASE("items come out in the order they went in") {
    LogQueue queue(10);
    queue.push(frames(1, 2));
    queue.push(Marker{7, "bus_silent"});
    queue.push(frames(3, 1));

    LogQueue::Batch batch;
    queue.pop(batch, 0ns);
    REQUIRE(batch.items.size() == 4);
    CHECK(std::get<CanRecord>(batch.items[0]).id == 1);
    CHECK(std::get<CanRecord>(batch.items[1]).id == 2);
    CHECK(std::get<Marker>(batch.items[2]).text == "bus_silent");
    CHECK(std::get<Marker>(batch.items[2]).t_ns == 7);
    CHECK(std::get<CanRecord>(batch.items[3]).id == 3);
    CHECK(batch.dropped_frames == 0);
    CHECK_FALSE(batch.closed);
}

TEST_CASE("frames over the capacity are dropped and counted; markers always fit") {
    LogQueue queue(3);
    queue.push(frames(1, 2));
    queue.push(frames(10, 5));  // one fits
    queue.push(Marker{0, "kept"});
    queue.push(frames(20, 1));

    LogQueue::Batch batch;
    queue.pop(batch, 0ns);
    REQUIRE(batch.items.size() == 5);
    CHECK(std::get<CanRecord>(batch.items[2]).id == 10);
    CHECK(std::get<Marker>(batch.items[3]).text == "kept");
    CHECK(std::get<Marker>(batch.items[4]).text == "lost frames=5 where=queue");
    CHECK(batch.dropped_frames == 5);

    // The count is reported once, and the space is free again.
    queue.push(frames(30, 3));
    queue.pop(batch, 0ns);
    CHECK(batch.items.size() == 3);
    CHECK(batch.dropped_frames == 0);
}

TEST_CASE("a batch that only reports dropped frames") {
    LogQueue queue(1);
    queue.push(frames(1, 1));
    LogQueue::Batch batch;
    queue.pop(batch, 0ns);
    queue.push(frames(2, 1));
    queue.push(frames(3, 1));
    queue.pop(batch, 0ns);
    queue.push(frames(4, 2));
    queue.pop(batch, 0ns);
    REQUIRE(batch.items.size() == 2);
    CHECK(std::get<Marker>(batch.items[1]).text == "lost frames=1 where=queue");
    CHECK(batch.dropped_frames == 1);
}

TEST_CASE("markers and losses go to the event feed, the last ones kept, oldest first") {
    canlog::EventFeed events(2);
    LogQueue queue(1, &events);
    queue.push(Marker{1'000'000, "bitrate bps=250000"});
    queue.push(frames(1, 2));  // one dropped
    queue.push(Marker{3'000'000, "bus_silent"});
    LogQueue::Batch batch;
    queue.pop(batch, 0ns);
    const auto last = events.last();
    REQUIRE(last.size() == 2);
    CHECK(last[0].text == "bus_silent");
    CHECK(last[0].t_ms == 3);
    CHECK(last[1].text == "lost frames=1 where=queue");
    CHECK(last[1].t_ms > 3);
}

TEST_CASE("pop waits for the timeout and returns an empty batch") {
    LogQueue queue(1);
    LogQueue::Batch batch;
    const auto start = std::chrono::steady_clock::now();
    queue.pop(batch, 50ms);
    CHECK(std::chrono::steady_clock::now() - start >= 50ms);
    CHECK(batch.items.empty());
    CHECK_FALSE(batch.closed);
}

TEST_CASE("pop wakes when another thread pushes or closes") {
    LogQueue queue(1);
    LogQueue::Batch batch;
    {
        std::thread producer([&queue] {
            std::this_thread::sleep_for(20ms);
            queue.push(Marker{0, "late"});
        });
        queue.pop(batch, 10s);
        producer.join();
        CHECK(batch.items.size() == 1);
    }
    {
        std::thread producer([&queue] {
            std::this_thread::sleep_for(20ms);
            queue.close();
        });
        queue.pop(batch, 10s);
        producer.join();
        CHECK(batch.items.empty());
        CHECK(batch.closed);
    }
}

TEST_CASE("what was pushed before close is still delivered") {
    LogQueue queue(4);
    queue.push(frames(1, 2));
    queue.close();
    LogQueue::Batch batch;
    queue.pop(batch, 0ns);
    CHECK(batch.items.size() == 2);
    CHECK(batch.closed);
}
