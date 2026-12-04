// Text of the log file.
//
// Frames are lines of `candump -l` ("(seconds.microseconds) interface
// ID#DATA"), so canplayer, cantools and the like read the file as is. What
// the logger itself has to say (start, stop, bitrate, lost frames...) goes
// into marker lines, "# (seconds.microseconds) canlog TEXT": readers of the
// candump format skip every line that does not start with "(".
#pragma once

#include "can_record.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace canlog {

void append_frame_line(std::string& out, std::string_view interface, const CanRecord& record);
void append_marker_line(std::string& out, std::int64_t t_ns, std::string_view text);

}  // namespace canlog
