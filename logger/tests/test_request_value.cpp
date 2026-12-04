#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "request_value.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace {

using canlog::RequestPgn;
using canlog::ValueKind;
using Bytes = std::vector<std::uint8_t>;

RequestPgn number(std::uint32_t offset, std::uint32_t bytes, std::uint32_t units, int decimals,
                  const std::string& unit) {
    RequestPgn how;
    how.kind = ValueKind::number;
    how.offset = offset;
    how.bytes = bytes;
    how.scale_units = units;
    how.scale_decimals = decimals;
    how.unit = unit;
    return how;
}

RequestPgn text(char delimiter) {
    RequestPgn how;
    how.kind = ValueKind::text;
    how.delimiter = delimiter;
    return how;
}

const RequestPgn kHours = number(0, 4, 5, 2, "h");  // 0.05 h/bit
const RequestPgn kVdhr = number(0, 4, 5, 3, "km");  // 5 m/bit
const RequestPgn kVd = number(4, 4, 125, 3, "km");  // 0.125 km/bit

}  // namespace

TEST_CASE("engine hours of the bench emulator: 12345.65 h") {
    const auto value =
        canlog::decode_request_value(kHours, Bytes{0x81, 0xC4, 0x03, 0x00, 0xFF, 0xFF, 0xFF, 0xFF});
    CHECK(value.available);
    CHECK(value.text == "12345.65");
    CHECK(value.unit == "h");
}

TEST_CASE("distance: the same 123456 km from VDHR and from VD") {
    // 123456 km = 24691200 x 5 m = 987648 x 0.125 km.
    const auto vdhr =
        canlog::decode_request_value(kVdhr, Bytes{0x00, 0xC2, 0x78, 0x01, 0xFF, 0xFF, 0xFF, 0xFF});
    CHECK(vdhr.text == "123456.000");
    const auto vd =
        canlog::decode_request_value(kVd, Bytes{0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x12, 0x0F, 0x00});
    CHECK(vd.text == "123456.000");
    CHECK(vd.unit == "km");
}

TEST_CASE("small values keep their leading zero, whole scales have no point") {
    CHECK(canlog::decode_request_value(kHours, Bytes{1, 0, 0, 0}).text == "0.05");
    CHECK(canlog::decode_request_value(kHours, Bytes{0, 0, 0, 0}).text == "0.00");
    CHECK(canlog::decode_request_value(number(0, 2, 3, 0, "rpm"), Bytes{0x10, 0x27}).text ==
          "30000");
}

TEST_CASE("the largest valid raw value does not overflow") {
    const auto value = canlog::decode_request_value(number(0, 4, 4294967295U, 9, "x"),
                                                    Bytes{0xFF, 0xFF, 0xFF, 0xFA});
    CHECK(value.available);
    // 0xFAFFFFFF x (2^32 - 1) = 18086456095013863425, nine decimals.
    CHECK(value.text == "18086456095.013863425");
}

TEST_CASE("not available: above 0xFA..FF, or an answer too short") {
    CHECK_FALSE(canlog::decode_request_value(kHours, Bytes{0xFF, 0xFF, 0xFF, 0xFF}).available);
    CHECK_FALSE(canlog::decode_request_value(kHours, Bytes{0x00, 0x00, 0x00, 0xFB}).available);
    CHECK(canlog::decode_request_value(kHours, Bytes{0xFF, 0xFF, 0xFF, 0xFA}).available);
    CHECK_FALSE(canlog::decode_request_value(number(0, 1, 1, 0, "x"), Bytes{0xFB}).available);
    CHECK(canlog::decode_request_value(number(0, 1, 1, 0, "x"), Bytes{0xFA}).text == "250");
    CHECK_FALSE(canlog::decode_request_value(kVd, Bytes{1, 2, 3, 4, 5, 6, 7}).available);
    CHECK_FALSE(canlog::decode_request_value(kHours, Bytes{}).available);
}

TEST_CASE("VIN: up to the delimiter, or the whole answer without one") {
    const std::string vin = "TESTVIN0123456789";
    Bytes payload(vin.begin(), vin.end());
    CHECK(canlog::decode_request_value(text('*'), payload).text == vin);
    payload.push_back('*');
    payload.push_back('X');
    const auto value = canlog::decode_request_value(text('*'), payload);
    CHECK(value.available);
    CHECK(value.text == vin);
    CHECK(value.unit.empty());
}

TEST_CASE("VIN: bytes that are not printable ASCII are shown as '?'; empty is not a value") {
    CHECK(canlog::decode_request_value(text('*'), Bytes{'A', 0x00, 0xFF, 'B', ' ', '~'}).text ==
          "A??B ~");
    CHECK_FALSE(canlog::decode_request_value(text('*'), Bytes{'*', 'A'}).available);
    CHECK_FALSE(canlog::decode_request_value(text('*'), Bytes{}).available);
}
