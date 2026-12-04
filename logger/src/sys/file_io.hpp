// File operations of the log writer. Every failure is a std::system_error
// naming the file.
#pragma once

#include "sys/unique_fd.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

namespace canlog {

// A new file opened for appending; fails when the file exists. The directory
// entry is on the disk when the call returns.
UniqueFd create_log_file(const std::filesystem::path& file);

UniqueFd open_for_reading(const std::filesystem::path& file);
// Created, or emptied when it exists.
UniqueFd create_for_writing(const std::filesystem::path& file);

// Fills `buffer` as far as the file goes; returns the number of bytes, 0 at
// the end of the file.
std::size_t read_some(int fd, std::span<std::byte> buffer, const std::filesystem::path& file);
// Reads at `offset` without moving the file position (several readers may
// share the descriptor); returns the bytes read, fewer only at the end.
std::size_t read_at(int fd, std::uint64_t offset, std::span<std::byte> buffer,
                    const std::filesystem::path& file);
void write_all(int fd, std::span<const std::byte> data, const std::filesystem::path& file);
void write_all(int fd, std::string_view data, const std::filesystem::path& file);
void sync_data(int fd, const std::filesystem::path& file);
void sync_all(int fd, const std::filesystem::path& file);
void sync_directory(const std::filesystem::path& directory);

// Within one directory; the new name is on the disk when the call returns.
void rename_synced(const std::filesystem::path& from, const std::filesystem::path& to);

struct FileStat {
    std::uint64_t size = 0;
    std::int64_t modified_ms = 0;  // CLOCK_REALTIME
};
// Nothing when the file does not exist; throws for other failures.
std::optional<FileStat> stat_file(const std::filesystem::path& file);
std::uint64_t file_size(int fd, const std::filesystem::path& file);

// Bytes an unprivileged process may still write on the file system of `path`.
std::uint64_t free_bytes(const std::filesystem::path& path);
// The size of that file system.
std::uint64_t total_bytes(const std::filesystem::path& path);

// Replaces the file as a whole: after a power cut it holds either the old or
// the new contents, never a part.
void write_file_atomic(const std::filesystem::path& file, std::string_view contents);
// The removal is on the disk when the call returns. A missing file is fine.
void remove_file_synced(const std::filesystem::path& file);

}  // namespace canlog
