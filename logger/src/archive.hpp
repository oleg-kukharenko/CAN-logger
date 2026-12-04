// The closed files of the log directory: compressed with zstd, given a
// SHA-256, and the oldest removed when the disk runs short.
//
// A file goes through these steps, each on the disk before the next:
//   X.log  ->  X.log.zst.tmp  ->  X.log.zst  ->  X.log.zst.sha256  ->  X.log removed
// so a power cut at any point leaves a state that tidy() completes: no file
// is lost and none is left half-made.
//
// The file being written is never touched: only files older than it (by
// session and part) are compressed, so a stale idea of which file is open
// errs on the safe side.
//
// The recorder runs it in a thread of its own. list() and remove() may be
// called from any thread (the HTTP API): changes of the directory are made
// under one mutex, and a compression whose file was removed meanwhile is
// dropped instead of renamed.
#pragma once

#include "log_files.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace canlog {

// A file of the log directory as the phone sees it (GET /files).
struct LogFileInfo {
    std::string name;  // X.dump or X.dump.zst
    std::uint64_t size = 0;
    std::int64_t start_ms = 0;  // the time in the name (the Pi's clock at the start)
    std::int64_t end_ms = 0;    // last modification
    bool compressed = false;
    std::optional<std::string> sha256;  // compressed files only
    bool open = false;                  // being written
};

enum class RemoveResult : std::uint8_t { removed, not_found, open };

class Archive {
public:
    struct Settings {
        LogNaming naming;
        std::filesystem::path log_dir;
        int zstd_level = 0;
        std::uint64_t min_free_bytes = 0;
        // Free bytes of the log directory's file system; statvfs when empty.
        std::function<std::uint64_t()> free_bytes;
    };

    explicit Archive(Settings settings);

    // Completes what a cut-off run left: removes half-made files and
    // digests without their file, gives a digest to every compressed file
    // without one, removes a .log whose compressed copy is complete.
    void tidy();

    // Compresses every .log older than `open`, oldest first. False when
    // `cancel` stopped it; the file it was on stays as it was.
    bool compress_closed(const LogFileName& open, const std::atomic<bool>& cancel);

    struct Space {
        std::uint64_t free_bytes = 0;  // after the removals
        bool low = false;              // still below the limit
        std::vector<std::string> removed;
    };
    // Removes the oldest compressed files while the free space is below the
    // limit.
    Space keep_free_space();

    // Every .log and .log.zst, the newest first (by session and part).
    [[nodiscard]] std::vector<LogFileInfo> list(const LogFileName& open) const;
    // A .log or .log.zst by its name (with its digest); never a .log that is
    // not older than `open`.
    RemoveResult remove(const std::string& name, const LogFileName& open);

    // A position after every log file there is: while nothing is being
    // written, everything is older than this, and a new session (its number
    // is higher than any in the directory) is not.
    [[nodiscard]] LogFileName after_last() const;

    [[nodiscard]] const LogNaming& naming() const {
        return settings_.naming;
    }

    [[nodiscard]] std::uint64_t free_bytes() const {
        return settings_.free_bytes();
    }

private:
    [[nodiscard]] std::vector<LogFileName> files() const;
    [[nodiscard]] std::filesystem::path path_of(const std::string& name) const;
    void make_digest(const std::string& base);
    bool compress(const std::string& base, const std::atomic<bool>& cancel);

    Settings settings_;
    mutable std::mutex files_mutex_;  // changes of the directory
};

}  // namespace canlog
