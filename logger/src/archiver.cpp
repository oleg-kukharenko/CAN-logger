#include "archiver.hpp"

#include "clock.hpp"
#include "log.hpp"
#include "sys/thread_priority.hpp"

#include <exception>
#include <stdexcept>
#include <utility>

namespace canlog {
namespace {

constexpr std::uint64_t kBytesPerMb = 1024ULL * 1024ULL;

LogFileName parsed(const LogNaming& naming, const std::string& name) {
    auto file = naming.parse(name);
    if (!file || file->kind != LogFileKind::log) {
        throw std::invalid_argument("not a recording file name: " + name);
    }
    return std::move(*file);
}

std::string megabytes(std::uint64_t bytes) {
    return std::to_string(bytes / kBytesPerMb);
}

}  // namespace

Archiver::Archiver(Settings settings, LogQueue& markers,
                   const std::optional<std::string>& open_file)
    : archive_(std::move(settings.archive)),
      markers_(markers),
      check_period_(settings.check_period),
      open_(open_file ? parsed(archive_.naming(), *open_file) : archive_.after_last()),
      thread_([this] { run(); }) {}

Archiver::~Archiver() {
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_one();
    thread_.join();
}

void Archiver::file_opened(const std::string& name) {
    std::uint64_t free_bytes = 0;
    {
        const std::lock_guard lock(mutex_);
        open_ = parsed(archive_.naming(), name);
        rotated_ = true;
        free_bytes = free_bytes_;
    }
    // Every file says it: the one that said it first may be removed for space.
    if (space_low_.load()) {
        mark("space_low free_mb=" + megabytes(free_bytes));
    }
    wake_.notify_one();
}

std::uint64_t Archiver::free_bytes() const {
    const std::lock_guard lock(mutex_);
    return free_bytes_;
}

std::vector<LogFileInfo> Archiver::list() const {
    LogFileName open;
    {
        const std::lock_guard lock(mutex_);
        open = open_;
    }
    return archive_.list(open);
}

RemoveResult Archiver::remove(const std::string& name) {
    LogFileName open;
    {
        const std::lock_guard lock(mutex_);
        open = open_;
    }
    return archive_.remove(name, open);
}

void Archiver::file_closed(const std::string& name) {
    {
        const std::lock_guard lock(mutex_);
        // Just after the closed file: it may be compressed, the file of the
        // next session may not, even before file_opened() tells of it.
        open_ = parsed(archive_.naming(), name);
        ++open_.part;
        rotated_ = true;
    }
    wake_.notify_one();
}

void Archiver::run() noexcept {
    if (const std::string failed = make_current_thread_idle(); !failed.empty()) {
        log_line("compression: priority not lowered: " + failed);
    }
    std::unique_lock lock(mutex_);
    while (!stop_) {
        lock.unlock();
        try {
            work();
            last_error_.clear();
        } catch (const std::exception& e) {
            // Once per kind of failure: it is tried again every period.
            if (last_error_ != e.what()) {
                last_error_ = e.what();
                log_line(std::string("compression: ") + e.what());
            }
        }
        lock.lock();
        wake_.wait_for(lock, check_period_, [this] { return stop_ || rotated_; });
        rotated_ = false;
    }
}

void Archiver::work() {
    if (!tidied_) {
        archive_.tidy();
        tidied_ = true;
    }
    // Space first: with a full disk not even the compressed copy fits.
    report(archive_.keep_free_space());
    LogFileName open;
    {
        const std::lock_guard lock(mutex_);
        open = open_;
    }
    if (archive_.compress_closed(open, stop_)) {
        report(archive_.keep_free_space());
    }
}

void Archiver::report(const Archive::Space& space) {
    for (const std::string& name : space.removed) {
        mark("removed file=" + name + " reason=space");
        log_line("low on space: removed " + name);
    }
    {
        const std::lock_guard lock(mutex_);
        free_bytes_ = space.free_bytes;
    }
    if (space.low != space_low_.load()) {
        space_low_ = space.low;
        const std::string free_mb = megabytes(space.free_bytes);
        mark((space.low ? "space_low free_mb=" : "space_ok free_mb=") + free_mb);
        log_line((space.low ? "low on space, free MB: " : "space is sufficient again, free MB: ") +
                 free_mb);
    }
}

void Archiver::mark(std::string text) {
    markers_.push(Marker{realtime_ns(), std::move(text)});
}

}  // namespace canlog
