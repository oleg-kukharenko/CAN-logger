#include "pgn_set.hpp"

#include <linux/can.h>
#include <yaml-cpp/yaml.h>

#include <stdexcept>
#include <string>

namespace canlog {
namespace {

constexpr std::uint32_t kPduFormatShift = 16;
constexpr std::uint32_t kByte = 0xFF;
constexpr std::uint32_t kPdu2First = 240;  // PF from 240: the PS byte is part of the PGN
constexpr std::uint32_t kDataPageMask = 0x3;
constexpr std::uint32_t kDataPageShift = 24;
constexpr std::uint32_t kPsShift = 8;

}  // namespace

std::uint32_t PgnSet::pgn_of(std::uint32_t id29) {
    const std::uint32_t pf = (id29 >> kPduFormatShift) & kByte;
    const std::uint32_t dp = (id29 >> kDataPageShift) & kDataPageMask;
    std::uint32_t pgn = (dp << kPduFormatShift) | (pf << kPsShift);
    if (pf >= kPdu2First) {
        pgn |= (id29 >> kPsShift) & kByte;
    }
    return pgn;
}

PgnSet PgnSet::load(const std::filesystem::path& file) {
    PgnSet set;
    try {
        const YAML::Node root = YAML::LoadFile(file.string());
        const YAML::Node list = root["pgns"];
        if (!list.IsSequence()) {
            throw std::runtime_error("no pgns list");
        }
        for (const auto& item : list) {
            set.pgns_.insert(item["pgn"].as<std::uint32_t>());
        }
    } catch (const YAML::Exception& e) {
        throw std::runtime_error("J1939 database " + file.string() + ": " + e.what());
    } catch (const std::runtime_error& e) {
        throw std::runtime_error("J1939 database " + file.string() + ": " + e.what());
    }
    return set;
}

bool PgnSet::recognizes(std::uint32_t can_id) const {
    if ((can_id & CAN_EFF_FLAG) == 0 || (can_id & (CAN_RTR_FLAG | CAN_ERR_FLAG)) != 0) {
        return false;
    }
    return pgns_.contains(pgn_of(can_id & CAN_EFF_MASK));
}

}  // namespace canlog
