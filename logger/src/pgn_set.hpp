// The PGNs of the J1939 database (config/j1939.yaml): a frame of one of them
// counts as "recognized" in the statistics of the bus. The application
// decodes the SPNs; the logger needs only the PGN numbers.
#pragma once

#include <cstdint>
#include <filesystem>
#include <set>

namespace canlog {

class PgnSet {
public:
    // Throws std::runtime_error naming the file when it cannot be read.
    static PgnSet load(const std::filesystem::path& file);

    // A SocketCAN identifier (with its flags): extended data frames only.
    [[nodiscard]] bool recognizes(std::uint32_t can_id) const;
    [[nodiscard]] std::size_t size() const {
        return pgns_.size();
    }

    // J1939: the PGN of a 29-bit identifier; for PDU1 without the destination.
    static std::uint32_t pgn_of(std::uint32_t id29);

private:
    std::set<std::uint32_t> pgns_;
};

}  // namespace canlog
