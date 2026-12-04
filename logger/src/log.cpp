#include "log.hpp"

#include <iostream>
#include <string>

namespace canlog {

void log_line(std::string_view text) {
    // One insertion per line: lines of different threads do not mix.
    std::string line = "canlog-recorder: ";
    line.append(text);
    line.push_back('\n');
    std::cerr << line;
}

}  // namespace canlog
