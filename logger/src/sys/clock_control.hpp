// Setting the Pi's clock: needs CAP_SYS_TIME (the service grants it).
#pragma once

#include <cstdint>
#include <string>

namespace canlog {

// Sets CLOCK_REALTIME. Returns what failed (EPERM: no CAP_SYS_TIME), empty
// on success.
std::string set_realtime_ns(std::int64_t ns);

}  // namespace canlog
