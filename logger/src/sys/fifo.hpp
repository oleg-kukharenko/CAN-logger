// Writing a command to a program that reads a FIFO (the bench emulator).
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace canlog {

// Writes `line` and a newline in one write (at most PIPE_BUF: never mixed
// with another writer's), without waiting for a reader. Returns what failed,
// empty on success; no reader is "not listening".
std::string write_fifo_line(const std::filesystem::path& fifo, std::string_view line);

}  // namespace canlog
