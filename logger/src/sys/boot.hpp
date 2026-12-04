// Which boot of the Pi this is: tells a restart of the logger from a reboot.
#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace canlog {

// /proc/sys/kernel/random/boot_id: new at every boot. Throws
// std::runtime_error when the kernel does not give it.
std::string boot_id();

// A fact that holds until the Pi reboots, kept in a file "WORD BOOT_ID"
// (survives a restart of the logger, not a reboot).
class BootMark {
public:
    BootMark(std::filesystem::path file, std::string word, std::string boot_id);

    // The file names this boot.
    [[nodiscard]] bool present() const;
    // Both on the disk when they return. Throw std::system_error.
    void set() const;
    void clear() const;

private:
    std::filesystem::path file_;
    std::string word_;
    std::string boot_id_;
};

// A value that holds until the Pi reboots: a file "VALUE BOOT_ID".
class BootValue {
public:
    BootValue(std::filesystem::path file, std::string boot_id);

    // Nothing when not set in this boot.
    [[nodiscard]] std::optional<std::string> get() const;
    // On the disk when they return; the value is one word. Throw std::system_error.
    void set(const std::string& value) const;
    void clear() const;

private:
    std::filesystem::path file_;
    std::string boot_id_;
};

}  // namespace canlog
