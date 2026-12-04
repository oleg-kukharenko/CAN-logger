#include "sys/fifo.hpp"

#include "sys/unique_fd.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#include <system_error>

namespace canlog {

std::string write_fifo_line(const std::filesystem::path& fifo, std::string_view line) {
    std::string text(line);
    text.push_back('\n');
    if (text.size() > PIPE_BUF) {
        return "command longer than " + std::to_string(PIPE_BUF) + " bytes";
    }
    struct stat info {};
    if (::stat(fifo.c_str(), &info) != 0 || !S_ISFIFO(info.st_mode)) {
        return "no FIFO " + fifo.string() + ": the emulator is not running";
    }
    // Without a reader, opening for writing fails at once with ENXIO.
    const UniqueFd fd(::open(fifo.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC));
    if (!fd.valid()) {
        return errno == ENXIO ? "the emulator is not listening on " + fifo.string()
                              : std::system_category().message(errno);
    }
    const ssize_t written = ::write(fd.get(), text.data(), text.size());
    if (written != static_cast<ssize_t>(text.size())) {
        return written < 0 ? std::system_category().message(errno) : "written only in part";
    }
    return {};
}

}  // namespace canlog
