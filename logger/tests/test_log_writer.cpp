// Log files of a session in a temporary directory: names, markers, rotation,
// what a restart finds after a clean stop and after a cut-off.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "log_writer.hpp"

#include "support/process.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using canlog::CanRecord;
using canlog::kNsPerSecond;
using canlog::LogWriter;

// 2026-11-27 15:30:00 UTC.
constexpr std::int64_t kStart = 1'795'793'400 * kNsPerSecond;
constexpr std::uint64_t kNoSizeLimit = 1ULL << 40;
constexpr std::int64_t kHour = 3600 * kNsPerSecond;
constexpr std::string_view kHex = "0123456789ABCDEF";

struct Dirs {
    support::TempDir root{"canlog_writer_"};
    std::filesystem::path logs = root.path() / "logs";
    std::filesystem::path state = root.path() / "state";

    [[nodiscard]] LogWriter::Settings settings(std::uint64_t rotate_bytes = kNoSizeLimit) const {
        return {canlog::LogNaming("dump"), logs,     state,  rotate_bytes, kHour,
                {"hat0", "hat1"},          {"hat0"}, "1.2.3"};
    }

    [[nodiscard]] std::vector<std::string> files() const {
        std::vector<std::string> names;
        for (const auto& entry : std::filesystem::directory_iterator(logs)) {
            names.push_back(entry.path().filename().string());
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    [[nodiscard]] std::string text(const std::string& name) const {
        return support::read_file(logs / name);
    }
};

CanRecord frame(std::int64_t t_ns, std::uint8_t first_byte = 0) {
    return {t_ns, 0x98FEF100U, 8, {first_byte, 2, 3, 4, 5, 6, 7, 8}};
}

}  // namespace

TEST_CASE("first session: name, header, frames, clean stop") {
    const Dirs dirs;
    LogWriter writer(dirs.settings(), {kStart, 0});
    CHECK(writer.session() == 1);
    CHECK(writer.file_name() == "20261127T153000_0001_001.dump");

    writer.frame(frame(kStart + 1'000'000), 1'000'000);
    writer.marker(kStart + 2'000'000, "bitrate bps=250000");
    writer.stop(kStart + 3'000'000, "request");

    CHECK(dirs.files() == std::vector<std::string>{"20261127T153000_0001_001.dump"});
    CHECK(dirs.text("20261127T153000_0001_001.dump") ==
          "# (1795793400.000000) canlog file session=1 part=1 interfaces=hat0 version=1.2.3\n"
          "# (1795793400.000000) canlog start\n"
          "(1795793400.001000) hat0 18FEF100#0002030405060708\n"
          "# (1795793400.002000) canlog bitrate bps=250000\n"
          "# (1795793400.003000) canlog stop reason=request\n");
    CHECK(writer.file_size() == std::filesystem::file_size(dirs.logs / writer.file_name()));
}

TEST_CASE("two recorded ports: each line names its port, the file marker both") {
    const Dirs dirs;
    LogWriter::Settings settings = dirs.settings();
    settings.interfaces = {"hat0", "hat1"};
    LogWriter writer(settings, {kStart, 0});
    CanRecord on_b = frame(kStart + 2'000'000, 9);
    on_b.port = 1;
    writer.frame(frame(kStart + 1'000'000), 1'000'000);
    writer.frame(on_b, 2'000'000);
    writer.stop(kStart + 3'000'000, "mode");
    CHECK(dirs.text(writer.file_name()) ==
          "# (1795793400.000000) canlog file session=1 part=1 interfaces=hat0,hat1 version=1.2.3\n"
          "# (1795793400.000000) canlog start\n"
          "(1795793400.001000) hat0 18FEF100#0002030405060708\n"
          "(1795793400.002000) hat1 18FEF100#0902030405060708\n"
          "# (1795793400.003000) canlog stop reason=mode\n");
}

TEST_CASE("lines reach the file on flush, not before") {
    const Dirs dirs;
    LogWriter writer(dirs.settings(), {kStart, 0});
    writer.frame(frame(kStart), 0);
    CHECK(dirs.text(writer.file_name()).empty());
    writer.flush();
    CHECK(dirs.text(writer.file_name()).size() == writer.file_size());
    writer.frame(frame(kStart), 0);
    writer.sync();
    CHECK(dirs.text(writer.file_name()).size() == writer.file_size());
}

TEST_CASE("the session number grows with every start") {
    const Dirs dirs;
    for (std::uint32_t expected = 1; expected <= 3; ++expected) {
        LogWriter writer(dirs.settings(), {kStart + expected * kNsPerSecond, 0});
        CHECK(writer.session() == expected);
        writer.stop(kStart, "request");
    }
    CHECK(dirs.files() == std::vector<std::string>{"20261127T153001_0001_001.dump",
                                                   "20261127T153002_0002_001.dump",
                                                   "20261127T153003_0003_001.dump"});
}

TEST_CASE("after a clean stop the next session says start") {
    const Dirs dirs;
    LogWriter(dirs.settings(), {kStart, 0}).stop(kStart, "request");
    LogWriter second(dirs.settings(), {kStart + kNsPerSecond, 0});
    second.flush();
    CHECK(dirs.text(second.file_name()).find("canlog start\n") != std::string::npos);
    CHECK(dirs.text(second.file_name()).find("resumed") == std::string::npos);
}

TEST_CASE("after a cut-off the next session names the file that was open") {
    const Dirs dirs;
    {
        LogWriter cut(dirs.settings(150), {kStart, 0});  // the header fits, two frames do not
        cut.frame(frame(kStart), 0);
        cut.frame(frame(kStart + 5 * kNsPerSecond), 0);  // over the size: part 2
        cut.flush();
        CHECK(cut.file_name() == "20261127T153005_0001_002.dump");
    }  // no stop(): as after a power cut
    LogWriter next(dirs.settings(), {kStart + 60 * kNsPerSecond, 0});
    next.stop(kStart + 61 * kNsPerSecond, "request");
    CHECK(next.session() == 2);
    CHECK(dirs.text(next.file_name()) ==
          "# (1795793460.000000) canlog file session=2 part=1 interfaces=hat0 version=1.2.3\n"
          "# (1795793460.000000) canlog resumed previous=20261127T153005_0001_002.dump\n"
          "# (1795793461.000000) canlog stop reason=request\n");
    // The cut-off file is left as it was.
    CHECK(dirs.text("20261127T153005_0001_002.dump").find("stop") == std::string::npos);
}

TEST_CASE("rotation by size: parts of one session, no frame lost or repeated") {
    const Dirs dirs;
    const std::uint64_t limit = 1000;
    LogWriter writer(dirs.settings(limit), {kStart, 0});
    const int count = 100;
    for (int i = 0; i < count; ++i) {
        writer.frame(frame(kStart + i * kNsPerSecond, static_cast<std::uint8_t>(i)), 0);
    }
    writer.stop(kStart + count * kNsPerSecond, "request");

    const auto files = dirs.files();
    REQUIRE(files.size() > 3);
    std::string frames;
    std::uint32_t part = 0;
    for (const std::string& name : files) {
        ++part;
        const std::string text = dirs.text(name);
        // A part is closed by the first frame that finds it full.
        CHECK(text.size() < limit + 60);
        const std::string header =
            "canlog file session=1 part=" + std::to_string(part) + " interfaces=hat0";
        CHECK(text.find(header) != std::string::npos);
        std::istringstream lines(text);
        for (std::string line; std::getline(lines, line);) {
            if (line.front() == '(') {
                frames += line.substr(line.find('#') + 1, 2);
            }
        }
    }
    std::string expected;
    for (int i = 0; i < count; ++i) {
        const std::array<char, 3> byte{kHex.at(static_cast<std::size_t>(i / 16)),
                                       kHex.at(static_cast<std::size_t>(i % 16)), '\0'};
        expected += byte.data();
    }
    CHECK(frames == expected);
    // The name of a part carries the time of the frame that opened it.
    CHECK(files[1].substr(0, 9) == "20261127T");
    CHECK(files[1].substr(15) == "_0001_002.dump");
}

TEST_CASE("rotation by time: the first frame after the period opens a new part") {
    const Dirs dirs;
    LogWriter writer(dirs.settings(), {kStart, 0});
    writer.frame(frame(kStart), kHour - 1);
    CHECK(writer.file_name() == "20261127T153000_0001_001.dump");
    // Markers do not rotate: a silent bus does not breed files.
    writer.marker(kStart + 2 * kHour, "bus_silent");
    CHECK(writer.file_name() == "20261127T153000_0001_001.dump");
    writer.frame(frame(kStart + 3 * kHour), 3 * kHour);
    CHECK(writer.file_name() == "20261127T183000_0001_002.dump");
    // The period counts from the opening of the part.
    writer.frame(frame(kStart + 4 * kHour - 1), 4 * kHour - 1);
    CHECK(writer.file_name() == "20261127T183000_0001_002.dump");
    writer.frame(frame(kStart + 4 * kHour), 4 * kHour);
    CHECK(writer.file_name() == "20261127T193000_0001_003.dump");
}

TEST_CASE("the session number survives a lost state directory and compressed files") {
    const Dirs dirs;
    LogWriter(dirs.settings(), {kStart, 0}).stop(kStart, "request");
    std::filesystem::remove_all(dirs.state);
    std::ofstream(dirs.logs / "20261127T160000_0041_003.dump.zst") << "x";
    std::ofstream(dirs.logs / "notes.txt") << "x";
    const LogWriter writer(dirs.settings(), {kStart, 0});
    CHECK(writer.session() == 42);
}

TEST_CASE("a state file that is not a number does not stop the logger") {
    const Dirs dirs;
    std::filesystem::create_directories(dirs.state);
    std::ofstream(dirs.state / "session") << "garbage\n";
    const LogWriter writer(dirs.settings(), {kStart, 0});
    CHECK(writer.session() == 1);
    CHECK(support::read_file(dirs.state / "session") == "1\n");
}

TEST_CASE("a directory that cannot be written is an error") {
    const Dirs dirs;
    auto settings = dirs.settings();
    settings.log_dir = "/proc/canlog-no-such-place";
    CHECK_THROWS(LogWriter(settings, {kStart, 0}));
}
