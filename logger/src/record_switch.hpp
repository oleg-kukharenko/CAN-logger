// Recording on or off, as the phone set it (POST /record): kept
// until the Pi reboots. A restart of the logger keeps "stopped"; a reboot
// starts recording again (in the logger's profiles recording starts at boot).
//
// The state is a file of the state directory, "stopped BOOT_ID": stopped in
// the boot it names, recording in any other.
#pragma once

#include "sys/boot.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>

namespace canlog {

class RecordSwitch {
public:
    // Reads the state. Throws std::system_error for the disk.
    RecordSwitch(const std::filesystem::path& state_dir, std::string boot_id);

    [[nodiscard]] bool recording() const {
        return recording_.load();
    }
    // Remembers the new state (on the disk when it returns) and, under the
    // same lock, calls `changed`: two commands at once take effect in the
    // order they were remembered. False when it was so already.
    bool set(bool recording, const std::function<void()>& changed);

private:
    BootMark stopped_;
    std::mutex mutex_;
    std::atomic<bool> recording_{true};
};

}  // namespace canlog
