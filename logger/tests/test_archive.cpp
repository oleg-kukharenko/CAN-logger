#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "archive.hpp"
#include "sha256.hpp"
#include "support/process.hpp"

#include <zstd.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using canlog::Archive;
using canlog::LogFileName;
const canlog::LogNaming kNaming("dump");

std::optional<canlog::LogFileName> parse_log_file_name(std::string_view name) {
    return kNaming.parse(name);
}

constexpr int kLevel = 3;

class Dir {
public:
    [[nodiscard]] const std::filesystem::path& path() const {
        return dir_.path();
    }

    void put(const std::string& name, const std::string& contents) const {
        std::ofstream(path() / name, std::ios::binary) << contents;
    }

    [[nodiscard]] std::string get(const std::string& name) const {
        return support::read_file(path() / name);
    }

    [[nodiscard]] bool has(const std::string& name) const {
        return std::filesystem::exists(path() / name);
    }

    [[nodiscard]] std::vector<std::string> names() const {
        std::vector<std::string> result;
        for (const auto& entry : std::filesystem::directory_iterator(path())) {
            result.push_back(entry.path().filename().string());
        }
        std::sort(result.begin(), result.end());
        return result;
    }

    [[nodiscard]] std::size_t count_zst() const {
        const auto all = names();
        return static_cast<std::size_t>(std::count_if(
            all.begin(), all.end(), [](const auto& n) { return n.ends_with(".zst"); }));
    }

    [[nodiscard]] Archive archive(std::uint64_t min_free_bytes = 0,
                                  std::function<std::uint64_t()> free_bytes = {}) const {
        if (!free_bytes) {
            free_bytes = [] { return std::uint64_t{1} << 40U; };
        }
        return Archive({.naming = kNaming,
                        .log_dir = path(),
                        .zstd_level = kLevel,
                        .min_free_bytes = min_free_bytes,
                        .free_bytes = std::move(free_bytes)});
    }

private:
    support::TempDir dir_{"canlog_archive_"};
};

std::vector<std::string> sorted(std::vector<std::string> names) {
    std::sort(names.begin(), names.end());
    return names;
}

std::string text_of(std::size_t lines, char seed) {
    std::string text;
    for (std::size_t i = 0; i < lines; ++i) {
        text += "(1764257400." + std::to_string(100000 + i) + ") rec0 18FF00F0#" +
                std::string(16, static_cast<char>(seed + static_cast<char>(i % 10))) + "\n";
    }
    return text;
}

std::string decompressed(const std::string& compressed) {
    const auto size = ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    REQUIRE(size != ZSTD_CONTENTSIZE_ERROR);
    // The compressor streams: the size may be absent from the frame header.
    std::string out(size == ZSTD_CONTENTSIZE_UNKNOWN ? 64U << 20U : size, '\0');
    const auto got = ZSTD_decompress(out.data(), out.size(), compressed.data(), compressed.size());
    REQUIRE(ZSTD_isError(got) == 0U);
    out.resize(got);
    return out;
}

std::string sha256_hex(const std::string& data) {
    canlog::Sha256 sha;
    sha.update(std::as_bytes(std::span(data.data(), data.size())));
    return canlog::Sha256::hex(sha.finish());
}

LogFileName name(const std::string& text) {
    return *parse_log_file_name(text);
}

const std::string kS1P1 = "20261127T100000_0001_001.dump";
const std::string kS1P2 = "20261127T110000_0001_002.dump";
const std::string kS2P1 = "20261127T090000_0002_001.dump";  // clock set back in between
const std::string kS2P2 = "20261127T093000_0002_002.dump";

}  // namespace

TEST_CASE("closed files are compressed with a digest; the open one and newer are left") {
    const Dir dir;
    const std::string first = text_of(20000, 'a');
    const std::string second = text_of(10, 'b');
    dir.put(kS1P1, first);
    dir.put(kS1P2, second);
    dir.put(kS2P1, "open");
    dir.put(kS2P2, "newer than the open one: just created by the writer");

    auto archive = dir.archive();
    const std::atomic<bool> cancel{false};
    CHECK(archive.compress_closed(name(kS2P1), cancel));

    CHECK(dir.names() == sorted({kS1P1 + ".zst", kS1P1 + ".zst.sha256", kS1P2 + ".zst",
                                 kS1P2 + ".zst.sha256", kS2P1, kS2P2}));
    const std::string zst = dir.get(kS1P1 + ".zst");
    CHECK(decompressed(zst) == first);
    CHECK(zst.size() * 5 < first.size());
    CHECK(decompressed(dir.get(kS1P2 + ".zst")) == second);
    CHECK(dir.get(kS1P1 + ".zst.sha256") == sha256_hex(zst) + "  " + kS1P1 + ".zst\n");
    CHECK(dir.get(kS2P1) == "open");
}

TEST_CASE("an empty closed file is compressed too") {
    const Dir dir;
    dir.put(kS1P1, "");
    auto archive = dir.archive();
    const std::atomic<bool> cancel{false};
    CHECK(archive.compress_closed(name(kS2P1), cancel));
    CHECK(decompressed(dir.get(kS1P1 + ".zst")).empty());
}

TEST_CASE("a cancelled compression leaves the file as it was") {
    const Dir dir;
    dir.put(kS1P1, text_of(100, 'a'));
    auto archive = dir.archive();
    const std::atomic<bool> cancel{true};
    CHECK_FALSE(archive.compress_closed(name(kS2P1), cancel));
    CHECK(dir.names() == std::vector<std::string>{kS1P1});
}

TEST_CASE("tidy completes whatever a power cut interrupted") {
    const Dir dir;
    // Cut while compressing: the half-made file goes, the log stays.
    dir.put(kS1P1, "first");
    dir.put(kS1P1 + ".zst.tmp", "half");
    // Cut after the rename: the digest is made, the log goes.
    const std::string zst = ZSTD_versionString();
    dir.put(kS1P2, "second");
    dir.put(kS1P2 + ".zst", zst);
    // Cut while writing the digest.
    dir.put(kS2P1 + ".zst", zst);
    dir.put(kS2P1 + ".zst.sha256.tmp", "half");
    // Cut while removing for space: the digest has lost its file.
    dir.put(kS2P2 + ".zst.sha256", "orphan");
    // Not ours.
    dir.put("notes.txt.tmp", "kept");

    dir.archive().tidy();

    CHECK(dir.names() == sorted({kS1P1, kS1P2 + ".zst", kS1P2 + ".zst.sha256", kS2P1 + ".zst",
                                 kS2P1 + ".zst.sha256", "notes.txt.tmp"}));
    CHECK(dir.get(kS1P2 + ".zst.sha256") == sha256_hex(zst) + "  " + kS1P2 + ".zst\n");
    CHECK(dir.get(kS1P1) == "first");
}

TEST_CASE("short of space: the oldest compressed files go first, logs never") {
    const Dir dir;
    for (const auto& file : {kS1P1, kS1P2, kS2P1, kS2P2}) {
        dir.put(file + ".zst", "z");
        dir.put(file + ".zst.sha256", "d");
    }
    dir.put("20261127T120000_0003_001.dump", "closed, not yet compressed");
    dir.put("20261127T130000_0003_002.dump", "open");

    // Each compressed file takes 100 bytes of 1000.
    const auto free_bytes = [&dir] { return 1000 - 100 * dir.count_zst(); };

    SUBCASE("removed until the limit is met") {
        auto archive = dir.archive(800, free_bytes);
        const auto space = archive.keep_free_space();
        CHECK(space.removed == std::vector<std::string>{kS1P1 + ".zst", kS1P2 + ".zst"});
        CHECK(space.free_bytes == 800);
        CHECK_FALSE(space.low);
        CHECK_FALSE(dir.has(kS1P2 + ".zst.sha256"));
        CHECK(dir.has(kS2P1 + ".zst"));
        CHECK(dir.archive(800, free_bytes).keep_free_space().removed.empty());
    }
    SUBCASE("everything compressed goes, and still not enough") {
        auto archive = dir.archive(2000, free_bytes);
        const auto space = archive.keep_free_space();
        CHECK(space.removed.size() == 4);
        CHECK(space.low);
        CHECK(dir.names() == std::vector<std::string>{"20261127T120000_0003_001.dump",
                                                      "20261127T130000_0003_002.dump"});
    }
}

TEST_CASE("the list: newest first, compressed with their digest, the open one marked") {
    const Dir dir;
    dir.put(kS1P1, text_of(100, 'a'));
    dir.put(kS1P2, "closed");
    dir.put(kS2P1, "open");
    auto archive = dir.archive();
    const std::atomic<bool> cancel{false};
    // Only the oldest is compressed.
    REQUIRE(archive.compress_closed(name(kS1P2), cancel));

    const auto list = archive.list(name(kS2P1));
    REQUIRE(list.size() == 3);
    CHECK(list[0].name == kS2P1);
    CHECK(list[0].open);
    CHECK_FALSE(list[0].compressed);
    CHECK_FALSE(list[0].sha256);
    CHECK(list[0].size == 4);
    CHECK(list[0].start_ms == 1795770000000);  // 2026-11-27 09:00:00 UTC
    CHECK(list[1].name == kS1P2);
    CHECK_FALSE(list[1].open);
    CHECK(list[2].name == kS1P1 + ".zst");
    CHECK(list[2].compressed);
    CHECK(list[2].sha256 == sha256_hex(dir.get(kS1P1 + ".zst")));
    CHECK(list[2].size == dir.get(kS1P1 + ".zst").size());
    CHECK(list[2].start_ms == 1795773600000);  // 2026-11-27 10:00:00 UTC
    CHECK(list[2].end_ms > 1795773600000);
}

TEST_CASE("removal: closed files with their digest; never the open file or a newer one") {
    const Dir dir;
    dir.put(kS1P1 + ".zst", "z");
    dir.put(kS1P1 + ".zst.sha256", "d");
    dir.put(kS1P2, "closed");
    dir.put(kS2P1, "open");
    dir.put(kS2P2, "newer: the writer has just opened it");
    auto archive = dir.archive();
    const auto open = name(kS2P1);

    CHECK(archive.remove(kS2P1, open) == canlog::RemoveResult::open);
    CHECK(archive.remove(kS2P2, open) == canlog::RemoveResult::open);
    CHECK(archive.remove(kS1P1 + ".zst.sha256", open) == canlog::RemoveResult::not_found);
    CHECK(archive.remove("../etc/passwd", open) == canlog::RemoveResult::not_found);
    CHECK(archive.remove("20261127T100000_0009_001.dump", open) == canlog::RemoveResult::open);
    CHECK(archive.remove("20261127T100000_0001_009.dump", open) == canlog::RemoveResult::not_found);
    CHECK(archive.remove(kS1P1 + ".zst", open) == canlog::RemoveResult::removed);
    CHECK(archive.remove(kS1P2, open) == canlog::RemoveResult::removed);
    CHECK(archive.remove(kS1P2, open) == canlog::RemoveResult::not_found);
    CHECK(dir.names() == sorted({kS2P1, kS2P2}));
}
