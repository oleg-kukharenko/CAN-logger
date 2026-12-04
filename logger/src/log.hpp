// The daemon's own messages: one line on stderr (journald keeps them).
#pragma once

#include <string_view>

namespace canlog {

// Safe to call from any thread.
void log_line(std::string_view text);

}  // namespace canlog
