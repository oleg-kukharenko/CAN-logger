#include "canlog/yaml_reader.hpp"

#include <cmath>
#include <fstream>
#include <sstream>
#include <utility>

namespace canlog {
namespace {

[[noreturn]] void fail_at(std::string_view origin, const YAML::Mark& mark, const std::string& key,
                          const std::string& what) {
    std::ostringstream msg;
    msg << origin;
    if (!mark.is_null()) {
        msg << ':' << mark.line + 1;
    }
    msg << ": ";
    if (!key.empty()) {
        msg << key << ": ";
    }
    msg << what;
    throw ConfigError(msg.str());
}

// A quoted scalar is a string even if it looks like a number or a boolean.
bool is_plain_scalar(const YAML::Node& value) {
    return value.IsScalar() && value.Tag() != "!";
}

std::string format_number(double value) {
    std::ostringstream out;
    out << value;
    return out.str();
}

}  // namespace

YamlSection::YamlSection(const YAML::Node& node, std::string path, std::string origin)
    : node_(node), path_(std::move(path)), origin_(std::move(origin)) {
    if (!node_.IsMap()) {
        fail_at(origin_, node_.Mark(), path_, "section with keys expected");
    }
    for (const auto& entry : node_) {
        if (!entry.first.IsScalar()) {
            fail_at(origin_, entry.first.Mark(), path_, "key must be a string");
        }
        const auto name = entry.first.as<std::string>();
        if (!present_.insert(name).second) {
            fail_at(origin_, entry.first.Mark(), full(name), "duplicate key");
        }
    }
}

YamlSection YamlSection::parse(std::string_view yaml, std::string_view origin) {
    YAML::Node root;
    try {
        root = YAML::Load(std::string(yaml));
    } catch (const YAML::Exception& e) {
        fail_at(origin, e.mark, "", std::string("YAML parse error: ") + e.msg);
    }
    return {root, "", std::string(origin)};
}

YamlSection YamlSection::load(const std::filesystem::path& file) {
    const std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw ConfigError(file.string() + ": cannot open settings file");
    }
    std::ostringstream text;
    text << in.rdbuf();
    return parse(text.str(), file.string());
}

std::string YamlSection::full(const std::string& key) const {
    return path_.empty() ? key : path_ + "." + key;
}

void YamlSection::fail(const std::string& key, const std::string& what) const {
    const YAML::Node value = present_.contains(key) ? node_[key] : node_;
    fail_at(origin_, value.Mark(), full(key), what);
}

YAML::Node YamlSection::required(const std::string& key) {
    used_.insert(key);
    if (!present_.contains(key)) {
        fail_at(origin_, node_.Mark(), full(key), "key not set");
    }
    return node_[key];
}

YAML::Node YamlSection::scalar(const std::string& key) {
    const YAML::Node value = required(key);
    if (!value.IsScalar()) {
        fail_at(origin_, value.Mark(), full(key), "single value expected");
    }
    return value;
}

YamlSection YamlSection::section(const std::string& key) {
    return {required(key), full(key), origin_};
}

YAML::Node YamlSection::list(const std::string& key, std::size_t min_count, std::size_t max_count,
                             const std::string& items) {
    const YAML::Node value = required(key);
    if (!value.IsSequence() || value.size() < min_count || value.size() > max_count) {
        fail_at(origin_, value.Mark(), full(key),
                "list of " + std::to_string(min_count) + " to " + std::to_string(max_count) + " " +
                    items + " expected");
    }
    return value;
}

std::vector<YamlSection> YamlSection::sections(const std::string& key, std::size_t max_count) {
    return sections(key, 1, max_count);
}

std::vector<YamlSection> YamlSection::sections(const std::string& key, std::size_t min_count,
                                               std::size_t max_count) {
    const YAML::Node items = list(key, min_count, max_count, "sections");
    std::vector<YamlSection> result;
    std::size_t index = 0;
    for (const auto& item : items) {
        if (!item.IsMap()) {
            fail_at(origin_, item.Mark(), full(key) + "[" + std::to_string(index) + "]",
                    "section expected");
        }
        result.push_back({item, full(key) + "[" + std::to_string(index++) + "]", origin_});
    }
    return result;
}

std::string YamlSection::text(const std::string& key, std::size_t max_len) {
    const YAML::Node value = scalar(key);
    auto result = value.as<std::string>();
    if (result.empty() || result.size() > max_len) {
        fail_at(origin_, value.Mark(), full(key),
                "string length must be 1 to " + std::to_string(max_len));
    }
    return result;
}

std::vector<std::string> YamlSection::texts(const std::string& key, std::size_t max_count,
                                            std::size_t max_len) {
    return texts(key, 1, max_count, max_len);
}

std::vector<std::string> YamlSection::texts(const std::string& key, std::size_t min_count,
                                            std::size_t max_count, std::size_t max_len) {
    const YAML::Node items = list(key, min_count, max_count, "strings");
    std::vector<std::string> result;
    for (const auto& item : items) {
        if (!item.IsScalar()) {
            fail_at(origin_, item.Mark(), full(key), "string expected");
        }
        auto text = item.as<std::string>();
        if (text.empty() || text.size() > max_len) {
            fail_at(origin_, item.Mark(), full(key),
                    "string length must be 1 to " + std::to_string(max_len));
        }
        result.push_back(std::move(text));
    }
    return result;
}

std::filesystem::path YamlSection::absolute_path(const std::string& key) {
    const YAML::Node value = scalar(key);
    std::filesystem::path result(value.as<std::string>());
    if (!result.is_absolute()) {
        fail_at(origin_, value.Mark(), full(key), "absolute path required");
    }
    return result;
}

bool YamlSection::boolean(const std::string& key) {
    const YAML::Node value = scalar(key);
    const auto text = value.as<std::string>();
    if (!is_plain_scalar(value) || (text != "true" && text != "false")) {
        fail_at(origin_, value.Mark(), full(key), "true or false expected");
    }
    return text == "true";
}

double YamlSection::number(const std::string& key, double min, double max) {
    const YAML::Node value = scalar(key);
    double result = 0;
    if (!is_plain_scalar(value) || !YAML::convert<double>::decode(value, result) ||
        !std::isfinite(result)) {
        fail_at(origin_, value.Mark(), full(key), "number expected");
    }
    if (result < min || result > max) {
        fail_at(origin_, value.Mark(), full(key),
                "value " + format_number(result) + " out of range " + format_number(min) + "…" +
                    format_number(max));
    }
    return result;
}

std::int64_t YamlSection::to_integer(const YAML::Node& value, const std::string& key,
                                     std::int64_t min, std::int64_t max) const {
    std::int64_t result = 0;
    if (!is_plain_scalar(value) || !YAML::convert<std::int64_t>::decode(value, result)) {
        fail_at(origin_, value.Mark(), key, "integer expected");
    }
    if (result < min || result > max) {
        fail_at(origin_, value.Mark(), key,
                "value " + std::to_string(result) + " out of range " + std::to_string(min) + "…" +
                    std::to_string(max));
    }
    return result;
}

std::int64_t YamlSection::read_integer(const std::string& key, std::int64_t min, std::int64_t max) {
    return to_integer(scalar(key), full(key), min, max);
}

std::vector<std::int64_t> YamlSection::read_values(const std::string& key, std::size_t min_count,
                                                   std::size_t max_count, std::int64_t min,
                                                   std::int64_t max) {
    const YAML::Node items = list(key, min_count, max_count, "values");
    std::vector<std::int64_t> result;
    for (const auto& item : items) {
        result.push_back(to_integer(item, full(key), min, max));
    }
    return result;
}

std::vector<std::int64_t> YamlSection::read_integers(const std::string& key, std::size_t max_count,
                                                     std::int64_t min, std::int64_t max) {
    const YAML::Node items = list(key, 1, max_count, "values");
    std::vector<std::int64_t> result;
    std::set<std::int64_t> seen;
    for (const auto& item : items) {
        const std::int64_t value = to_integer(item, full(key), min, max);
        if (!seen.insert(value).second) {
            fail_at(origin_, item.Mark(), full(key), "duplicate value");
        }
        result.push_back(value);
    }
    return result;
}

void YamlSection::finish() const {
    for (const auto& entry : node_) {
        const auto name = entry.first.as<std::string>();
        if (!used_.contains(name)) {
            fail_at(origin_, entry.first.Mark(), full(name), "unknown key");
        }
    }
}

}  // namespace canlog
