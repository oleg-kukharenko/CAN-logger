// The value in the answer to a request, read as the settings say
// (RequestPgn): engine hours, VIN, distance.
#pragma once

#include "canlog/config.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace canlog {

struct RequestValue {
    // False when the ECU answered "not available" (J1939-71: a number above
    // 0xFA..FF) or the answer is too short for the value.
    bool available = false;
    std::string text;  // "12345.65", "TESTVIN0123456789"
    std::string unit;  // empty for a text
};

RequestValue decode_request_value(const RequestPgn& how, std::span<const std::uint8_t> payload);

}  // namespace canlog
