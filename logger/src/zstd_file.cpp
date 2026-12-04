#include "zstd_file.hpp"

#include "sys/file_io.hpp"

#include <zstd.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace canlog {
namespace {

// The largest zstd frame header (RFC 8878, 3.1.1): enough to find the size.
constexpr std::size_t kFrameHeaderMax = 18;

struct ContextFree {
    void operator()(ZSTD_CCtx* context) const {
        ZSTD_freeCCtx(context);
    }
};
using Context = std::unique_ptr<ZSTD_CCtx, ContextFree>;

std::size_t checked(std::size_t result, const char* what) {
    if (ZSTD_isError(result) != 0U) {
        throw std::runtime_error(std::string("zstd: ") + what + ": " + ZSTD_getErrorName(result));
    }
    return result;
}

// Compressed bytes: to the file and to the digest.
class Sink {
public:
    Sink(int fd, std::filesystem::path file) : fd_(fd), file_(std::move(file)) {}

    void put(std::span<const std::byte> data) {
        write_all(fd_, data, file_);
        sha_.update(data);
        size_ += data.size();
    }

    Compressed finish() {
        return {size_, sha_.finish()};
    }

private:
    int fd_;
    std::filesystem::path file_;
    Sha256 sha_;
    std::uint64_t size_ = 0;
};

}  // namespace

std::optional<Compressed> compress_file(const std::filesystem::path& from,
                                        const std::filesystem::path& to, int level,
                                        const std::atomic<bool>& cancel) {
    const Context context(ZSTD_createCCtx());
    if (!context) {
        throw std::runtime_error("zstd: out of memory");
    }
    checked(ZSTD_CCtx_setParameter(context.get(), ZSTD_c_compressionLevel, level), "level");
    checked(ZSTD_CCtx_setParameter(context.get(), ZSTD_c_checksumFlag, 1), "checksum");

    const UniqueFd in = open_for_reading(from);
    // The size goes into the frame header: the file can then be served
    // decompressed with its length known (ZstdReader).
    checked(ZSTD_CCtx_setPledgedSrcSize(context.get(), file_size(in.get(), from)), "size");
    const UniqueFd out = create_for_writing(to);
    Sink sink(out.get(), to);
    std::vector<std::byte> input(ZSTD_CStreamInSize());
    std::vector<std::byte> output(ZSTD_CStreamOutSize());

    for (;;) {
        if (cancel.load()) {
            return std::nullopt;
        }
        const std::size_t got = read_some(in.get(), input, from);
        const bool last = got < input.size();
        ZSTD_inBuffer source{input.data(), got, 0};
        const ZSTD_EndDirective mode = last ? ZSTD_e_end : ZSTD_e_continue;
        for (;;) {
            ZSTD_outBuffer target{output.data(), output.size(), 0};
            const std::size_t left =
                checked(ZSTD_compressStream2(context.get(), &target, &source, mode), "compress");
            sink.put(std::span(output).first(target.pos));
            // Continue: until the input is taken. End: until the frame is out.
            if (last ? left == 0 : source.pos == source.size) {
                break;
            }
        }
        if (last) {
            break;
        }
    }
    sync_all(out.get(), to);
    return sink.finish();
}

Sha256::Digest sha256_of_file(const std::filesystem::path& file) {
    const UniqueFd in = open_for_reading(file);
    Sha256 sha;
    std::vector<std::byte> buffer(ZSTD_CStreamInSize());
    for (std::size_t got = 0; (got = read_some(in.get(), buffer, file)) > 0;) {
        sha.update(std::span(buffer).first(got));
    }
    return sha.finish();
}

struct ZstdReader::State {
    struct Free {
        void operator()(ZSTD_DCtx* context) const {
            ZSTD_freeDCtx(context);
        }
    };
    std::unique_ptr<ZSTD_DCtx, Free> context{ZSTD_createDCtx()};
    std::vector<std::byte> input = std::vector<std::byte>(ZSTD_DStreamInSize());
    ZSTD_inBuffer in{input.data(), 0, 0};
    std::uint64_t file_offset = 0;  // of the compressed file, read so far
    std::uint64_t position = 0;     // of the original, produced so far
    bool done = false;
};

ZstdReader::ZstdReader(UniqueFd fd, std::filesystem::path file)
    : fd_(std::move(fd)), file_(std::move(file)), state_(std::make_unique<State>()) {
    std::array<std::byte, kFrameHeaderMax> header{};
    const std::size_t got = canlog::read_at(fd_.get(), 0, header, file_);
    const unsigned long long size = ZSTD_getFrameContentSize(header.data(), got);
    if (size == ZSTD_CONTENTSIZE_ERROR || size == ZSTD_CONTENTSIZE_UNKNOWN) {
        throw std::runtime_error(file_.string() +
                                 ": compressed without its size (an older logger)");
    }
    size_ = size;
    if (!state_->context) {
        throw std::runtime_error("zstd: out of memory");
    }
}

ZstdReader::~ZstdReader() = default;

void ZstdReader::restart() {
    ZSTD_DCtx_reset(state_->context.get(), ZSTD_reset_session_only);
    state_->in = {state_->input.data(), 0, 0};
    state_->file_offset = 0;
    state_->position = 0;
    state_->done = false;
}

std::size_t ZstdReader::produce(std::span<std::byte> out) {
    State& s = *state_;
    ZSTD_outBuffer target{out.data(), out.size(), 0};
    while (target.pos < target.size && !s.done) {
        if (s.in.pos == s.in.size) {
            const std::size_t got = canlog::read_at(fd_.get(), s.file_offset, s.input, file_);
            s.file_offset += got;
            s.in = {s.input.data(), got, 0};
            if (got == 0) {
                s.done = true;
                break;
            }
        }
        const std::size_t left =
            checked(ZSTD_decompressStream(s.context.get(), &target, &s.in), "decompress");
        if (left == 0 && s.in.pos == s.in.size) {
            s.done = s.position + target.pos >= size_;
        }
    }
    s.position += target.pos;
    return target.pos;
}

std::size_t ZstdReader::read_at(std::uint64_t offset, std::span<std::byte> out) {
    if (offset < state_->position) {
        restart();
    }
    std::vector<std::byte> skip(std::min<std::size_t>(out.size(), ZSTD_DStreamOutSize()));
    while (state_->position < offset && !state_->done) {
        const std::uint64_t gap = offset - state_->position;
        // At most the buffer: fits size_t also on the 32-bit Pi.
        const auto step = static_cast<std::size_t>(std::min<std::uint64_t>(gap, skip.size()));
        if (produce(std::span(skip).first(step)) == 0) {
            break;
        }
    }
    std::size_t total = 0;
    while (total < out.size() && !state_->done) {
        const std::size_t got = produce(out.subspan(total));
        if (got == 0) {
            break;
        }
        total += got;
    }
    return total;
}

}  // namespace canlog
