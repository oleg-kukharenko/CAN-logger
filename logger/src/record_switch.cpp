#include "record_switch.hpp"

#include <utility>

namespace canlog {

RecordSwitch::RecordSwitch(const std::filesystem::path& state_dir, std::string boot_id)
    : stopped_(state_dir / "record", "stopped", std::move(boot_id)),
      recording_(!stopped_.present()) {}

bool RecordSwitch::set(bool recording, const std::function<void()>& changed) {
    const std::lock_guard lock(mutex_);
    if (recording_.load() == recording) {
        return false;
    }
    if (recording) {
        stopped_.clear();
    } else {
        stopped_.set();
    }
    recording_ = recording;
    changed();
    return true;
}

}  // namespace canlog
