#include "sys/boot.hpp"

#include "sys/file_io.hpp"

#include <fstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace canlog {
namespace {

constexpr std::string_view kBootId =
    "/proc/sys/kernel/random/boot_id";  // the kernel's, not a setting

}  // namespace

BootMark::BootMark(std::filesystem::path file, std::string word, std::string boot_id)
    : file_(std::move(file)), word_(std::move(word)), boot_id_(std::move(boot_id)) {}

bool BootMark::present() const {
    std::ifstream in(file_);
    std::string word;
    std::string boot;
    in >> word >> boot;
    return word == word_ && boot == boot_id_;
}

void BootMark::set() const {
    std::filesystem::create_directories(file_.parent_path());
    write_file_atomic(file_, word_ + " " + boot_id_ + "\n");
}

void BootMark::clear() const {
    remove_file_synced(file_);
}

BootValue::BootValue(std::filesystem::path file, std::string boot_id)
    : file_(std::move(file)), boot_id_(std::move(boot_id)) {}

std::optional<std::string> BootValue::get() const {
    std::ifstream in(file_);
    std::string value;
    std::string boot;
    in >> value >> boot;
    if (value.empty() || boot != boot_id_) {
        return std::nullopt;
    }
    return value;
}

void BootValue::set(const std::string& value) const {
    std::filesystem::create_directories(file_.parent_path());
    write_file_atomic(file_, value + " " + boot_id_ + "\n");
}

void BootValue::clear() const {
    remove_file_synced(file_);
}

std::string boot_id() {
    std::ifstream in{std::string(kBootId)};
    std::string id;
    std::getline(in, id);
    if (id.empty()) {
        throw std::runtime_error("the kernel gives no boot id: " + std::string(kBootId));
    }
    return id;
}

}  // namespace canlog
