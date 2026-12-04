#include "request_value.hpp"

#include <cstddef>
#include <string>

namespace canlog {
namespace {

constexpr unsigned kByteBits = 8;
constexpr std::uint64_t kLastValidByte =
    0xFA;  // J1939-71: 0xFB..0xFF of the top byte are not values
constexpr char kFirstPrintable = ' ';
constexpr char kLastPrintable = '~';
constexpr char kUnprintable = '?';
constexpr std::uint64_t kDecimalBase = 10;

RequestValue number(const RequestPgn& how, std::span<const std::uint8_t> payload) {
    RequestValue value;
    value.unit = how.unit;
    if (how.bytes == 0 || payload.size() < how.offset + how.bytes) {
        return value;
    }
    std::uint64_t raw = 0;
    for (std::uint32_t i = 0; i < how.bytes; ++i) {
        raw |= std::uint64_t{payload[how.offset + i]} << (kByteBits * i);
    }
    const unsigned low_bits = kByteBits * (how.bytes - 1);
    const std::uint64_t last_valid = (kLastValidByte << low_bits) | ((1ULL << low_bits) - 1);
    if (raw > last_valid) {
        return value;
    }
    // Both below 2^32 (the settings check the units): exact in 64 bits.
    const std::uint64_t scaled = raw * how.scale_units;
    std::uint64_t divisor = 1;
    for (int i = 0; i < how.scale_decimals; ++i) {
        divisor *= kDecimalBase;
    }
    value.text = std::to_string(scaled / divisor);
    if (how.scale_decimals > 0) {
        // The fraction digit by digit, leading zeros included.
        value.text.push_back('.');
        std::uint64_t fraction = scaled % divisor;
        for (int i = 0; i < how.scale_decimals; ++i) {
            divisor /= kDecimalBase;
            value.text.push_back(static_cast<char>('0' + fraction / divisor));
            fraction %= divisor;
        }
    }
    value.available = true;
    return value;
}

RequestValue text(const RequestPgn& how, std::span<const std::uint8_t> payload) {
    RequestValue value;
    for (const std::uint8_t byte : payload) {
        const auto c = static_cast<char>(byte);
        if (c == how.delimiter) {
            break;
        }
        value.text.push_back(c >= kFirstPrintable && c <= kLastPrintable ? c : kUnprintable);
    }
    value.available = !value.text.empty();
    return value;
}

}  // namespace

RequestValue decode_request_value(const RequestPgn& how, std::span<const std::uint8_t> payload) {
    return how.kind == ValueKind::number ? number(how, payload) : text(how, payload);
}

}  // namespace canlog
