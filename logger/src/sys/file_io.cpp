#include "sys/file_io.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <string>
#include <system_error>

namespace canlog {
namespace {

constexpr mode_t kFileMode = 0644;

[[noreturn]] void fail(const std::string& what, const std::filesystem::path& file) {
    throw std::system_error(errno, std::generic_category(), what + " " + file.string());
}

UniqueFd open_file(const std::filesystem::path& file, int flags) {
    UniqueFd fd(::open(file.c_str(), flags | O_CLOEXEC, kFileMode));
    if (!fd.valid()) {
        fail("cannot open", file);
    }
    return fd;
}

}  // namespace

void UniqueFd::reset() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

UniqueFd create_log_file(const std::filesystem::path& file) {
    UniqueFd fd = open_file(file, O_WRONLY | O_CREAT | O_EXCL | O_APPEND);
    sync_directory(file.parent_path());
    return fd;
}

UniqueFd open_for_reading(const std::filesystem::path& file) {
    return open_file(file, O_RDONLY);
}

UniqueFd create_for_writing(const std::filesystem::path& file) {
    return open_file(file, O_WRONLY | O_CREAT | O_TRUNC);
}

std::size_t read_some(int fd, std::span<std::byte> buffer, const std::filesystem::path& file) {
    std::size_t total = 0;
    while (total < buffer.size()) {
        const ssize_t got = ::read(fd, buffer.data() + total, buffer.size() - total);
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            fail("cannot read", file);
        }
        if (got == 0) {
            break;
        }
        total += static_cast<std::size_t>(got);
    }
    return total;
}

std::size_t read_at(int fd, std::uint64_t offset, std::span<std::byte> buffer,
                    const std::filesystem::path& file) {
    std::size_t total = 0;
    while (total < buffer.size()) {
        const ssize_t got = ::pread(fd, buffer.data() + total, buffer.size() - total,
                                    static_cast<off_t>(offset + total));
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            fail("cannot read", file);
        }
        if (got == 0) {
            break;
        }
        total += static_cast<std::size_t>(got);
    }
    return total;
}

void sync_all(int fd, const std::filesystem::path& file) {
    if (::fsync(fd) != 0) {
        fail("cannot sync to disk", file);
    }
}

void rename_synced(const std::filesystem::path& from, const std::filesystem::path& to) {
    if (::rename(from.c_str(), to.c_str()) != 0) {
        fail("cannot rename", from);
    }
    sync_directory(to.parent_path());
}

std::optional<FileStat> stat_file(const std::filesystem::path& file) {
    struct stat info {};
    if (::stat(file.c_str(), &info) != 0) {
        if (errno == ENOENT) {
            return std::nullopt;
        }
        fail("cannot stat", file);
    }
    constexpr std::int64_t kMsPerSecond = 1000;
    constexpr std::int64_t kNsPerMs = 1'000'000;
    return FileStat{static_cast<std::uint64_t>(info.st_size),
                    static_cast<std::int64_t>(info.st_mtim.tv_sec) * kMsPerSecond +
                        info.st_mtim.tv_nsec / kNsPerMs};
}

std::uint64_t file_size(int fd, const std::filesystem::path& file) {
    struct stat info {};
    if (::fstat(fd, &info) != 0) {
        fail("cannot stat", file);
    }
    return static_cast<std::uint64_t>(info.st_size);
}

std::uint64_t total_bytes(const std::filesystem::path& path) {
    struct statvfs fs {};
    if (::statvfs(path.c_str(), &fs) != 0) {
        fail("cannot read the disk size", path);
    }
    return static_cast<std::uint64_t>(fs.f_blocks) * fs.f_frsize;
}

std::uint64_t free_bytes(const std::filesystem::path& path) {
    struct statvfs fs {};
    if (::statvfs(path.c_str(), &fs) != 0) {
        fail("cannot read the free space", path);
    }
    return static_cast<std::uint64_t>(fs.f_bavail) * fs.f_frsize;
}

void write_all(int fd, std::span<const std::byte> data, const std::filesystem::path& file) {
    while (!data.empty()) {
        const ssize_t written = ::write(fd, data.data(), data.size());
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            fail("cannot write", file);
        }
        data = data.subspan(static_cast<std::size_t>(written));
    }
}

void write_all(int fd, std::string_view data, const std::filesystem::path& file) {
    write_all(fd, std::as_bytes(std::span(data.data(), data.size())), file);
}

void sync_data(int fd, const std::filesystem::path& file) {
    if (::fdatasync(fd) != 0) {
        fail("cannot sync to disk", file);
    }
}

void sync_directory(const std::filesystem::path& directory) {
    const UniqueFd fd = open_file(directory, O_RDONLY | O_DIRECTORY);
    if (::fsync(fd.get()) != 0) {
        fail("cannot sync to disk", directory);
    }
}

void write_file_atomic(const std::filesystem::path& file, std::string_view contents) {
    std::filesystem::path temporary = file;
    temporary += ".tmp";
    {
        const UniqueFd fd = open_file(temporary, O_WRONLY | O_CREAT | O_TRUNC);
        write_all(fd.get(), contents, temporary);
        sync_all(fd.get(), temporary);
    }
    rename_synced(temporary, file);
}

void remove_file_synced(const std::filesystem::path& file) {
    if (::unlink(file.c_str()) != 0) {
        if (errno == ENOENT) {
            return;
        }
        fail("cannot remove", file);
    }
    sync_directory(file.parent_path());
}

}  // namespace canlog
