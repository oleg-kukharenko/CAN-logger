// Strict reading of a YAML settings file, shared by the logger and the bench
// emulator.
//
// A file is accepted only as a whole. Every key of a mapping must be read
// exactly once: a missing key, a key nobody asked for, a duplicate key, a
// wrong type or a value out of range is a ConfigError naming the file, the
// line and the full key ("section.key").
#pragma once

#include <yaml-cpp/yaml.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace canlog {

class ConfigError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class YamlSection {
public:
    // The root mapping of a document. Both throw ConfigError; `origin` is the
    // name shown in error messages.
    static YamlSection parse(std::string_view yaml, std::string_view origin);
    static YamlSection load(const std::filesystem::path& file);

    YamlSection section(const std::string& key);
    // A list of mappings with 1..max_count items.
    std::vector<YamlSection> sections(const std::string& key, std::size_t max_count);
    // A list of mappings with min_count..max_count items (min_count 0: "[]" allowed).
    std::vector<YamlSection> sections(const std::string& key, std::size_t min_count,
                                      std::size_t max_count);

    // A string of 1..max_len bytes.
    std::string text(const std::string& key, std::size_t max_len);
    // A list of 1..max_count strings of 1..max_len bytes each (repeats
    // allowed: a command line may repeat an argument).
    std::vector<std::string> texts(const std::string& key, std::size_t max_count,
                                   std::size_t max_len);
    // The same with min_count..max_count strings (min_count 0: "[]" allowed).
    std::vector<std::string> texts(const std::string& key, std::size_t min_count,
                                   std::size_t max_count, std::size_t max_len);
    std::filesystem::path absolute_path(const std::string& key);
    bool boolean(const std::string& key);
    double number(const std::string& key, double min, double max);

    // Decimal or 0x-prefixed.
    template <typename T>
    T integer(const std::string& key, std::int64_t min, std::int64_t max) {
        return static_cast<T>(read_integer(key, min, max));
    }

    // 1..max_count different values.
    template <typename T>
    std::vector<T> integers(const std::string& key, std::size_t max_count, std::int64_t min,
                            std::int64_t max) {
        std::vector<T> result;
        for (const std::int64_t value : read_integers(key, max_count, min, max)) {
            result.push_back(static_cast<T>(value));
        }
        return result;
    }

    // min_count..max_count values, repeats allowed (the bytes of a frame).
    template <typename T>
    std::vector<T> values(const std::string& key, std::size_t min_count, std::size_t max_count,
                          std::int64_t min, std::int64_t max) {
        std::vector<T> result;
        for (const std::int64_t value : read_values(key, min_count, max_count, min, max)) {
            result.push_back(static_cast<T>(value));
        }
        return result;
    }

    // Rejects the keys nobody asked for. Call when the section has been read.
    void finish() const;

    // For checks across keys: throws ConfigError located at `key`.
    [[noreturn]] void fail(const std::string& key, const std::string& what) const;

private:
    YamlSection(const YAML::Node& node, std::string path, std::string origin);

    std::string full(const std::string& key) const;
    YAML::Node required(const std::string& key);
    YAML::Node scalar(const std::string& key);
    std::int64_t to_integer(const YAML::Node& value, const std::string& key, std::int64_t min,
                            std::int64_t max) const;
    std::int64_t read_integer(const std::string& key, std::int64_t min, std::int64_t max);
    YAML::Node list(const std::string& key, std::size_t min_count, std::size_t max_count,
                    const std::string& items);
    std::vector<std::int64_t> read_values(const std::string& key, std::size_t min_count,
                                          std::size_t max_count, std::int64_t min,
                                          std::int64_t max);
    std::vector<std::int64_t> read_integers(const std::string& key, std::size_t max_count,
                                            std::int64_t min, std::int64_t max);

    YAML::Node node_;
    std::string path_;
    std::string origin_;
    std::set<std::string> present_;
    std::set<std::string> used_;
};

}  // namespace canlog
