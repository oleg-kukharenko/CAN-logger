// One file compressed into another with zstd, piece by piece: a log file of
// 100 MB never sits in memory.
#pragma once

#include "sha256.hpp"
#include "sys/unique_fd.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>

namespace canlog {

struct Compressed {
    std::uint64_t size = 0;  // of the compressed file
    Sha256::Digest sha256{};
};

// Writes `to` (created or emptied) and brings it to the disk. Nothing when
// `cancel` became true on the way: `to` is then incomplete. Throws
// std::system_error for the files, std::runtime_error for zstd itself.
std::optional<Compressed> compress_file(const std::filesystem::path& from,
                                        const std::filesystem::path& to, int level,
                                        const std::atomic<bool>& cancel);

// The digest of a file as it is.
Sha256::Digest sha256_of_file(const std::filesystem::path& file);

// Reads a compressed file as if it were the original, at any offset: the
// HTTP API serves compressed files decompressed, with Range. Reading forward
// continues; reading back starts over (a download goes forward).
class ZstdReader {
public:
    // Throws std::system_error for the file, std::runtime_error when it is
    // not a zstd file that records its size (older files did not).
    ZstdReader(UniqueFd fd, std::filesystem::path file);
    ~ZstdReader();
    ZstdReader(const ZstdReader&) = delete;
    ZstdReader& operator=(const ZstdReader&) = delete;
    ZstdReader(ZstdReader&&) = delete;
    ZstdReader& operator=(ZstdReader&&) = delete;

    [[nodiscard]] std::uint64_t size() const {
        return size_;
    }
    // Fills `out` from `offset` of the original; fewer bytes only at its end.
    std::size_t read_at(std::uint64_t offset, std::span<std::byte> out);

private:
    void restart();
    std::size_t produce(std::span<std::byte> out);

    UniqueFd fd_;
    std::filesystem::path file_;
    std::uint64_t size_ = 0;
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace canlog
