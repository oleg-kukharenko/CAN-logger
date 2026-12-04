// The logger: the device in its mode (device.hpp) and what every mode
// shares — the log queue and its writer thread, the archiver, the clock, the
// live stream and the HTTP API.
#pragma once

#include "canlog/config.hpp"
#include "generators.hpp"

#include <string>

namespace canlog {

// Runs until `stop_fd` becomes readable, then ends the session cleanly and
// takes the ports down. `make_link` controls the ports by name. Throws when
// the disk fails.
void record(const Config& config, const LinkFactory& make_link, const std::string& version,
            int stop_fd);

}  // namespace canlog
