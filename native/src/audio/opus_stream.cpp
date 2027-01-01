#include "we/audio/opus_stream.h"

#include <opusfile.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>

namespace we {

OpusMemoryStream::~OpusMemoryStream() {
    Close();
}

OpusMemoryStream::OpusMemoryStream(OpusMemoryStream&& other) noexcept
    : cursor_(other.cursor_), of_(other.of_) {
    other.cursor_ = {};
    other.of_ = nullptr;
}

OpusMemoryStream& OpusMemoryStream::operator=(OpusMemoryStream&& other) noexcept {
    if (this != &other) {
        Close();
        cursor_ = other.cursor_;
        of_ = other.of_;
        other.cursor_ = {};
        other.of_ = nullptr;
    }
    return *this;
}

int OpusMemoryStream::ReadCallback(void* stream, unsigned char* ptr, int nbytes) noexcept {
    auto* cur = static_cast<MemoryCursor*>(stream);
    if (cur == nullptr || ptr == nullptr || nbytes < 0) {
        return -1;
    }
    if (cur->pos >= cur->size || nbytes == 0) {
        return 0;
    }
    const size_t avail = cur->size - cur->pos;
    const size_t to_read = std::min(avail, static_cast<size_t>(nbytes));
    std::memcpy(ptr, cur->data + cur->pos, to_read);
    cur->pos += to_read;
    return static_cast<int>(to_read);
}

int OpusMemoryStream::SeekCallback(void* stream, int64_t offset, int whence) noexcept {
    auto* cur = static_cast<MemoryCursor*>(stream);
    if (cur == nullptr) {
        return -1;
    }
    int64_t base = 0;
    switch (whence) {
        case SEEK_SET:
            base = 0;
            break;
        case SEEK_CUR:
            base = static_cast<int64_t>(cur->pos);
            break;
        case SEEK_END:
            base = static_cast<int64_t>(cur->size);
            break;
        default:
            return -1;
    }
    const int64_t next = base + offset;
    if (next < 0 || std::cmp_greater(next, cur->size)) {
        return -1;
    }
    cur->pos = static_cast<size_t>(next);
    return 0;
}

int64_t OpusMemoryStream::TellCallback(void* stream) noexcept {
    const auto* cur = static_cast<const MemoryCursor*>(stream);
    if (cur == nullptr) {
        return -1;
    }
    return static_cast<int64_t>(cur->pos);
}

StatusCode OpusMemoryStream::Open(std::span<const uint8_t> opus_bytes) noexcept {
    Close();
    if (opus_bytes.empty()) {
        return StatusCode::kInvalidArgument;
    }

    cursor_ = MemoryCursor{
        .data = opus_bytes.data(),
        .size = opus_bytes.size(),
        .pos = 0,
    };

    OpusFileCallbacks cbs{};
    cbs.read = &OpusMemoryStream::ReadCallback;
    cbs.seek = &OpusMemoryStream::SeekCallback;
    cbs.tell = &OpusMemoryStream::TellCallback;
    cbs.close = nullptr;

    int err = 0;
    // NOTE: cursor_ address must stay pinned; callers avoid moving an open OpusMemoryStream.
    of_ = op_open_callbacks(&cursor_, &cbs, nullptr, 0, &err);
    if (of_ == nullptr) {
        cursor_ = {};
        return StatusCode::kCorruptFormat;
    }
    return StatusCode::kOk;
}

void OpusMemoryStream::Close() noexcept {
    if (of_ != nullptr) {
        op_free(of_);
        of_ = nullptr;
    }
    cursor_ = {};
}

int64_t OpusMemoryStream::TotalPcmFrames() const noexcept {
    if (of_ == nullptr) {
        return 0;
    }
    const ogg_int64_t total = op_pcm_total(of_, -1);
    return total > 0 ? static_cast<int64_t>(total) : 0;
}

int64_t OpusMemoryStream::TellPcmFrames() const noexcept {
    if (of_ == nullptr) {
        return 0;
    }
    const ogg_int64_t pos = op_pcm_tell(of_);
    return pos > 0 ? static_cast<int64_t>(pos) : 0;
}

StatusCode OpusMemoryStream::SeekStart() noexcept {
    if (of_ == nullptr) {
        return StatusCode::kInvalidArgument;
    }
    return op_pcm_seek(of_, 0) == 0 ? StatusCode::kOk : StatusCode::kIoError;
}

int32_t OpusMemoryStream::ReadStereoFloat(float* out_stereo, int32_t max_frames,
                                          bool loop) noexcept {
    if (of_ == nullptr || out_stereo == nullptr || max_frames <= 0) {
        return 0;
    }

    int32_t frames_written = 0;
    int loop_wraps = 0;
    while (frames_written < max_frames) {
        const int remaining_samples = (max_frames - frames_written) * kChannels;
        const int ret = op_read_float_stereo(
            of_, out_stereo + static_cast<size_t>(frames_written) * kChannels, remaining_samples);
        if (ret > 0) {
            frames_written += ret;
            continue;
        }
        if (ret == OP_HOLE) {
            continue;
        }
        if (ret == 0) {
            if (!loop || loop_wraps >= 4) {
                break;
            }
            if (op_pcm_seek(of_, 0) != 0) {
                break;
            }
            ++loop_wraps;
            continue;
        }
        // Negative decode error
        break;
    }
    return frames_written;
}

}  // namespace we
