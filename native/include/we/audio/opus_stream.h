#pragma once

#include <cstdint>
#include <span>

#include "we/types.h"

struct OggOpusFile;

namespace we {

// Streaming Ogg Opus decoder over a zero-copy memory span (e.g. mmap'd WEPK entry).
// Decodes directly to 48 kHz interleaved stereo float without loading full tracks into RAM.
class OpusMemoryStream {
   public:
    static constexpr int32_t kSampleRate = 48000;
    static constexpr int32_t kChannels = 2;

    OpusMemoryStream() = default;
    ~OpusMemoryStream();

    OpusMemoryStream(const OpusMemoryStream&) = delete;
    OpusMemoryStream& operator=(const OpusMemoryStream&) = delete;
    OpusMemoryStream(OpusMemoryStream&& other) noexcept;
    OpusMemoryStream& operator=(OpusMemoryStream&& other) noexcept;

    [[nodiscard]] StatusCode Open(std::span<const uint8_t> opus_bytes) noexcept;
    void Close() noexcept;

    [[nodiscard]] bool IsOpen() const noexcept { return of_ != nullptr; }
    [[nodiscard]] int64_t TotalPcmFrames() const noexcept;
    [[nodiscard]] int64_t TellPcmFrames() const noexcept;
    [[nodiscard]] StatusCode SeekStart() noexcept;

    // Decodes up to max_frames stereo float frames (2 * max_frames floats).
    // When loop is true, wraps EOF -> frame 0 inside the same call for zero-sample gapless looping.
    [[nodiscard]] int32_t ReadStereoFloat(float* out_stereo, int32_t max_frames,
                                          bool loop) noexcept;

   private:
    struct MemoryCursor {
        const uint8_t* data = nullptr;
        size_t size = 0;
        size_t pos = 0;
    };

    static int ReadCallback(void* stream, unsigned char* ptr, int nbytes) noexcept;
    static int SeekCallback(void* stream, int64_t offset, int whence) noexcept;
    static int64_t TellCallback(void* stream) noexcept;

    MemoryCursor cursor_{};
    OggOpusFile* of_ = nullptr;
};

}  // namespace we
