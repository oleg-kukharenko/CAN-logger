#include "archive.hpp"

#include "sha256.hpp"
#include "sys/file_io.hpp"
#include "zstd_file.hpp"

#include <algorithm>
#include <ctime>
#include <fstream>
#include <optional>
#include <set>
#include <system_error>
#include <utility>

namespace canlog {
namespace {

constexpr std::int64_t kMsPerSecond = 1000;
constexpr std::size_t kHexDigestLength = 64;

std::string zst_name(const std::string& base) {
    return base + std::string(kZstSuffix);
}

std::string digest_name(const std::string& base) {
    return zst_name(base) + std::string(kDigestSuffix);
}

std::string temporary_name(const std::string& name) {
    return name + std::string(kTemporarySuffix);
}

// The time in the name: "20261127T153000_..." is UTC.
std::int64_t start_ms_of(const std::string& base) {
    std::tm parts{};
    if (::strptime(base.c_str(), "%Y%m%dT%H%M%S", &parts) == nullptr) {
        return 0;
    }
    return static_cast<std::int64_t>(::timegm(&parts)) * kMsPerSecond;
}

// The hash of a digest file; nothing while it is not there yet.
std::optional<std::string> read_digest(const std::filesystem::path& file) {
    std::ifstream in(file);
    std::string hash;
    in >> hash;
    if (hash.size() != kHexDigestLength) {
        return std::nullopt;
    }
    return hash;
}

// "HASH  NAME\n": what sha256sum prints and `sha256sum -c` reads.
std::string digest_line(const Sha256::Digest& digest, const std::string& base) {
    return Sha256::hex(digest) + "  " + zst_name(base) + "\n";
}

}  // namespace

Archive::Archive(Settings settings) : settings_(std::move(settings)) {
    if (!settings_.free_bytes) {
        settings_.free_bytes = [dir = settings_.log_dir] { return canlog::free_bytes(dir); };
    }
}

std::filesystem::path Archive::path_of(const std::string& name) const {
    return settings_.log_dir / name;
}

// Log files in the order of recording; for one base: .log, .zst, digest.
std::vector<LogFileName> Archive::files() const {
    std::vector<LogFileName> result;
    for (const auto& entry : std::filesystem::directory_iterator(settings_.log_dir)) {
        if (auto file = settings_.naming.parse(entry.path().filename().string())) {
            result.push_back(std::move(*file));
        }
    }
    std::sort(result.begin(), result.end(), [](const LogFileName& a, const LogFileName& b) {
        return a != b ? a < b : a.kind < b.kind;
    });
    return result;
}

void Archive::make_digest(const std::string& base) {
    write_file_atomic(path_of(digest_name(base)),
                      digest_line(sha256_of_file(path_of(zst_name(base))), base));
}

void Archive::tidy() {
    const std::lock_guard lock(files_mutex_);
    // Half-made: a compressed file or a digest that never got its name.
    for (const auto& entry : std::filesystem::directory_iterator(settings_.log_dir)) {
        const std::string name = entry.path().filename().string();
        if (name.ends_with(kTemporarySuffix) &&
            settings_.naming.parse(name.substr(0, name.size() - kTemporarySuffix.size()))) {
            remove_file_synced(entry.path());
        }
    }

    std::set<std::string> logs;
    std::set<std::string> zsts;
    std::set<std::string> digests;
    for (const LogFileName& file : files()) {
        switch (file.kind) {
            case LogFileKind::log:
                logs.insert(file.base);
                break;
            case LogFileKind::zst:
                zsts.insert(file.base);
                break;
            case LogFileKind::digest:
                digests.insert(file.base);
                break;
        }
    }
    for (const std::string& base : digests) {
        if (!zsts.contains(base)) {
            remove_file_synced(path_of(digest_name(base)));
        }
    }
    for (const std::string& base : zsts) {
        if (!digests.contains(base)) {
            make_digest(base);
        }
        if (logs.contains(base)) {
            remove_file_synced(path_of(base));
        }
    }
}

bool Archive::compress(const std::string& base, const std::atomic<bool>& cancel) {
    const auto zst = path_of(zst_name(base));
    const auto temporary = path_of(temporary_name(zst_name(base)));
    std::optional<Compressed> result;
    try {
        result = compress_file(path_of(base), temporary, settings_.zstd_level, cancel);
    } catch (...) {
        // Out of space, most likely: the half-made file must not hold it.
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw;
    }
    if (!result) {
        remove_file_synced(temporary);
        return false;
    }
    const std::lock_guard lock(files_mutex_);
    if (!std::filesystem::exists(path_of(base))) {
        // Removed through the API while it was being compressed.
        remove_file_synced(temporary);
        return true;
    }
    rename_synced(temporary, zst);
    write_file_atomic(path_of(digest_name(base)), digest_line(result->sha256, base));
    remove_file_synced(path_of(base));
    return true;
}

bool Archive::compress_closed(const LogFileName& open, const std::atomic<bool>& cancel) {
    // Stops at the first cancelled one.
    return std::ranges::all_of(files(), [&](const LogFileName& file) {
        return file.kind != LogFileKind::log || !(file < open) || compress(file.base, cancel);
    });
}

Archive::Space Archive::keep_free_space() {
    Space space;
    space.free_bytes = settings_.free_bytes();
    for (const LogFileName& file : files()) {
        if (space.free_bytes >= settings_.min_free_bytes) {
            break;
        }
        if (file.kind != LogFileKind::zst) {
            continue;
        }
        {
            const std::lock_guard lock(files_mutex_);
            if (!std::filesystem::exists(path_of(zst_name(file.base)))) {
                continue;  // removed through the API meanwhile
            }
            // The file first: a digest without its file is removed by tidy().
            remove_file_synced(path_of(zst_name(file.base)));
            remove_file_synced(path_of(digest_name(file.base)));
        }
        space.removed.push_back(zst_name(file.base));
        space.free_bytes = settings_.free_bytes();
    }
    space.low = space.free_bytes < settings_.min_free_bytes;
    return space;
}

LogFileName Archive::after_last() const {
    LogFileName after;
    for (const LogFileName& file : files()) {
        after.session = std::max(after.session, file.session);
    }
    ++after.session;
    after.part = 0;
    return after;
}

std::vector<LogFileInfo> Archive::list(const LogFileName& open) const {
    std::vector<LogFileInfo> result;
    const std::lock_guard lock(files_mutex_);
    for (const LogFileName& file : files()) {
        if (file.kind == LogFileKind::digest) {
            continue;
        }
        LogFileInfo info;
        info.compressed = file.kind == LogFileKind::zst;
        info.name = info.compressed ? zst_name(file.base) : file.base;
        const auto stat = stat_file(path_of(info.name));
        if (!stat) {
            continue;  // gone since the directory was read
        }
        info.size = stat->size;
        info.end_ms = stat->modified_ms;
        info.start_ms = start_ms_of(file.base);
        info.open = !info.compressed && !(file < open);
        if (info.compressed) {
            info.sha256 = read_digest(path_of(digest_name(file.base)));
        }
        result.push_back(std::move(info));
    }
    std::reverse(result.begin(), result.end());
    return result;
}

RemoveResult Archive::remove(const std::string& name, const LogFileName& open) {
    const auto file = settings_.naming.parse(name);
    if (!file || file->kind == LogFileKind::digest) {
        return RemoveResult::not_found;
    }
    const std::lock_guard lock(files_mutex_);
    // Not older than the open one: being written, or about to be.
    if (file->kind == LogFileKind::log && !(*file < open)) {
        return RemoveResult::open;
    }
    if (!std::filesystem::exists(path_of(name))) {
        return RemoveResult::not_found;
    }
    remove_file_synced(path_of(name));
    if (file->kind == LogFileKind::zst) {
        remove_file_synced(path_of(digest_name(file->base)));
    }
    return RemoveResult::removed;
}

}  // namespace canlog
