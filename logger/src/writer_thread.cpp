#include "writer_thread.hpp"

#include "clock.hpp"
#include "log.hpp"

#include <string>
#include <utility>
#include <variant>

namespace canlog {

WriterThread::WriterThread(LogWriter::Settings settings, std::optional<LogWriter> writer,
                           LogQueue& queue, Archiver& archiver,
                           std::chrono::nanoseconds sync_period)
    : settings_(std::move(settings)),
      writer_(std::move(writer)),
      queue_(queue),
      archiver_(archiver),
      sync_period_(sync_period),
      told_(writer_ ? writer_->file_name() : std::string()),
      thread_([this] { run(); }) {}

WriterThread::~WriterThread() {
    join();
}

std::optional<FileStatus> WriterThread::file() const {
    const std::lock_guard lock(file_mutex_);
    return file_;
}

void WriterThread::finish() {
    join();
    if (error_) {
        std::rethrow_exception(error_);
    }
}

void WriterThread::join() {
    queue_.close();
    if (thread_.joinable()) {
        thread_.join();
    }
}

void WriterThread::run() noexcept {
    try {
        write_until_closed();
    } catch (...) {
        error_ = std::current_exception();
        failed_.raise();
    }
}

void WriterThread::apply(const RecordCommand& command, std::int64_t mono_ns) {
    if (command.start && !writer_) {
        LogWriter::Settings settings = settings_;
        settings.interfaces = command.interfaces;
        writer_.emplace(std::move(settings), LogTime{command.t_ns, mono_ns});
        tell_archiver();
        log_line("recording started: session " + std::to_string(writer_->session()) + ", file " +
                 writer_->file_name());
    } else if (!command.start && writer_) {
        const std::string closed = writer_->file_name();
        writer_->stop(command.t_ns, command.reason);
        writer_.reset();
        archiver_.file_closed(closed);
        told_.clear();
        log_line("recording stopped (" + command.reason + ")");
    }
}

void WriterThread::write_until_closed() {
    LogQueue::Batch batch;
    std::int64_t synced_ns = monotonic_ns();
    publish_file();
    while (!batch.closed) {
        queue_.pop(batch, sync_period_);
        const std::int64_t now_ns = monotonic_ns();
        for (const LogItem& item : batch.items) {
            if (const auto* command = std::get_if<RecordCommand>(&item)) {
                apply(*command, now_ns);
            } else if (!writer_) {
                continue;  // stopped: nothing is written
            } else if (const auto* frame = std::get_if<CanRecord>(&item)) {
                writer_->frame(*frame, now_ns);
            } else {
                const auto& marker = std::get<Marker>(item);
                writer_->marker(marker.t_ns, marker.text);
            }
        }
        if (!writer_) {
            publish_file();
            continue;
        }
        if (batch.dropped_frames > 0) {  // the marker came with the batch
            log_line("disk overrun: frames lost " + std::to_string(batch.dropped_frames));
        }
        writer_->flush();
        publish_file();
        tell_archiver();  // a rotation within the batch
        if (now_ns - synced_ns >= sync_period_.count()) {
            writer_->sync();
            synced_ns = now_ns;
        }
    }
    if (writer_) {
        writer_->stop(realtime_ns(), "request");
    }
}

void WriterThread::tell_archiver() {
    if (writer_ && writer_->file_name() != told_) {
        told_ = writer_->file_name();
        archiver_.file_opened(told_);
    }
}

void WriterThread::publish_file() {
    const std::lock_guard lock(file_mutex_);
    if (writer_) {
        file_ = FileStatus{writer_->file_name(), writer_->file_size(),
                           writer_->file_started_ns() / kNsPerMs};
    } else {
        file_.reset();
    }
}

}  // namespace canlog
