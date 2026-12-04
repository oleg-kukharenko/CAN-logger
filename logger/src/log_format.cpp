#include "log_format.hpp"

#include "clock.hpp"

#include <linux/can.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <span>

namespace canlog {
namespace {

constexpr std::string_view kHexDigits = "0123456789ABCDEF";

void append_hex(std::string& out, std::uint32_t value, unsigned digits) {
    for (unsigned i = digits; i > 0; --i) {
        out.push_back(kHexDigits.at((value >> ((i - 1) * 4)) & 0xFU));
    }
}

void append_decimal(std::string& out, std::int64_t value, std::size_t width) {
    std::array<char, 20> text{};
    auto* const end = std::to_chars(text.begin(), text.end(), value).ptr;
    const auto length = static_cast<std::size_t>(end - text.begin());
    if (length < width) {
        out.append(width - length, '0');
    }
    out.append(text.begin(), end);
}

// "(1795793400.123456)": ten digits of seconds, as candump writes them.
void append_time(std::string& out, std::int64_t t_ns) {
    const std::int64_t t = std::max<std::int64_t>(t_ns, 0);
    out.push_back('(');
    append_decimal(out, t / kNsPerSecond, 10);
    out.push_back('.');
    append_decimal(out, t % kNsPerSecond / 1000, 6);
    out.push_back(')');
}

}  // namespace

void append_frame_line(std::string& out, std::string_view interface, const CanRecord& record) {
    append_time(out, record.t_ns);
    out.push_back(' ');
    out.append(interface);
    out.push_back(' ');
    if ((record.id & CAN_ERR_FLAG) != 0) {
        append_hex(out, record.id & (CAN_ERR_MASK | CAN_ERR_FLAG), 8);
    } else if ((record.id & CAN_EFF_FLAG) != 0) {
        append_hex(out, record.id & CAN_EFF_MASK, 8);
    } else {
        append_hex(out, record.id & CAN_SFF_MASK, 3);
    }
    out.push_back('#');
    const std::size_t length = std::min<std::size_t>(record.len, record.data.size());
    if ((record.id & CAN_RTR_FLAG) != 0) {
        out.push_back('R');
        if (length > 0) {
            out.push_back(kHexDigits.at(length));
        }
    } else {
        for (const std::uint8_t byte : std::span(record.data).first(length)) {
            append_hex(out, byte, 2);
        }
    }
    out.push_back('\n');
}

void append_marker_line(std::string& out, std::int64_t t_ns, std::string_view text) {
    out.append("# ");
    append_time(out, t_ns);
    out.append(" canlog ");
    out.append(text);
    out.push_back('\n');
}

}  // namespace canlog
