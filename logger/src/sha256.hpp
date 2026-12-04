// SHA-256 (FIPS 180-4) of the files handed to the phone: the application
// checks a download against it.
//
// Our own: libssl on the Pi would pull an upgrade of the system OpenSSL.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace canlog {

class Sha256 {
public:
    using Digest = std::array<std::uint8_t, 32>;

    Sha256();

    void update(std::span<const std::byte> data);
    // The digest of everything given; the object is spent afterwards.
    [[nodiscard]] Digest finish();

    // Lower-case hex, as sha256sum prints it.
    [[nodiscard]] static std::string hex(const Digest& digest);

private:
    static constexpr std::size_t kBlock = 64;

    void compress(std::span<const std::uint8_t, kBlock> block);

    std::array<std::uint32_t, 8> state_{};
    std::array<std::uint8_t, kBlock> block_{};
    std::size_t used_ = 0;      // bytes in block_
    std::uint64_t length_ = 0;  // bytes in all
};

}  // namespace canlog
