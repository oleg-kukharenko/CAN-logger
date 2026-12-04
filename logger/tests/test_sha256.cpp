#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "sha256.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace {

std::span<const std::byte> bytes(std::string_view text) {
    return std::as_bytes(std::span(text.data(), text.size()));
}

std::string sha256(std::string_view text) {
    canlog::Sha256 sha;
    sha.update(bytes(text));
    return canlog::Sha256::hex(sha.finish());
}

}  // namespace

// FIPS 180-4 examples (NIST CSRC, SHA256.pdf) and sha256sum.
TEST_CASE("known digests") {
    CHECK(sha256("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(sha256(std::string(1'000'000, 'a')) ==
          "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

// The padding takes one block or two: lengths around 55, 56 and 64 bytes.
TEST_CASE("every length at the block border") {
    CHECK(sha256(std::string(55, 'x')) ==
          "d5e285683cd4efc02d021a5c62014694958901005d6f71e89e0989fac77e4072");
    CHECK(sha256(std::string(56, 'x')) ==
          "04c26261370ee7541549d16dee320c723e3fd14671e66a099afe0a377c16888e");
    CHECK(sha256(std::string(64, 'x')) ==
          "7ce100971f64e7001e8fe5a51973ecdfe1ced42befe7ee8d5fd6219506b5393c");
}

TEST_CASE("pieces of any size give the digest of the whole") {
    std::string text;
    for (int i = 0; i < 1000; ++i) {
        text.push_back(static_cast<char>('a' + i % 26));
    }
    const std::string whole = sha256(text);
    for (const std::size_t piece : {1U, 7U, 63U, 64U, 65U, 999U}) {
        canlog::Sha256 sha;
        for (std::size_t at = 0; at < text.size(); at += piece) {
            sha.update(bytes(std::string_view(text).substr(at, piece)));
        }
        CHECK(canlog::Sha256::hex(sha.finish()) == whole);
    }
}
