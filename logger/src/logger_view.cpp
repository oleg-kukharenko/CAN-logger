#include "logger_view.hpp"

namespace canlog {

const char* logger_state_name(LoggerState state) {
    switch (state) {
        case LoggerState::detecting:
            return "detecting";
        case LoggerState::stopped:
            return "stopped";
        case LoggerState::recording:
            return "recording";
        case LoggerState::bus_silent:
            return "bus_silent";
        case LoggerState::bus_off:
            return "bus_off";
        case LoggerState::error_passive:
            return "error_passive";
        case LoggerState::disk_low:
            return "disk_low";
        case LoggerState::port_down:
            return "port_down";
        case LoggerState::off:
            return "off";
    }
    return "detecting";
}

}  // namespace canlog
