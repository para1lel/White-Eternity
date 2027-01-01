#pragma once

#include <array>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "we/audio/opus_stream.h"
#include "we/subsystems.h"
#include "we/vfs.h"

namespace we {

// Platform-agnostic 48 kHz float stereo streaming audio mixer implementing IAudioBackend.
// Drives both Linux host unit tests and Android Oboe real-time callbacks via MixFrames().
class AudioMixer final : public IAudioBackend {
   public:
    static constexpr int32_t kSampleRate = OpusMemoryStream::kSampleRate;
    static constexpr int32_t kChannels = OpusMemoryStream::kChannels;
    static constexpr int32_t kMaxAudioSlots = 16;
    static constexpr int32_t kMaxSoundSlots = 64;
    static constexpr int32_t kNumCategories = 10;

    explicit AudioMixer(const LayeredVfs* vfs) noexcept;
    ~AudioMixer() override = default;

    void SetVfs(const LayeredVfs* vfs) noexcept;

    // IAudioBackend implementation (raw CP932 paths)
    void AudioLoad(int32_t slot, std::string_view raw_cp932_path) override;
    void AudioPlay(int32_t slot, bool loop) override;
    void AudioStop(int32_t slot, int32_t fade_ms) override;
    [[nodiscard]] int32_t AudioState(int32_t slot) const override;
    void AudioType(int32_t slot, AudioCategory category) override;
    void AudioVol(int32_t slot, int32_t vol_0_100, int32_t fade_ms) override;
    void AudioSilentOn(bool silent) override;

    void SoundLoad(int32_t slot, std::string_view raw_cp932_path) override;
    void SoundPlay(int32_t slot, bool loop, int32_t fade_in_ms) override;
    void SoundStop(int32_t slot, int32_t fade_ms) override;
    void SoundType(int32_t slot, AudioCategory category) override;
    void SoundTypeVol(AudioCategory category, int32_t vol_0_100) override;
    void SoundVol(int32_t slot, int32_t vol_0_100, int32_t fade_ms) override;
    void SoundMasterVol(int32_t vol_0_100) override;
    void SoundSilentOn(bool silent) override;

    void AudioMarkSilentOnSave(int32_t slot) override;
    void SoundMarkSilentOnSave(int32_t slot) override;
    [[nodiscard]] std::vector<uint8_t> SerializeAudioState() const override;
    bool RestoreAudioState(std::span<const uint8_t> blob) override;

    // Mixes num_frames of interleaved 48 kHz stereo float into out_stereo (2 * num_frames floats).
    // When non_blocking is true (real-time audio callback), falls back to silence if lock
    // contended.
    void MixFrames(float* out_stereo, int32_t num_frames, bool non_blocking = false) noexcept;

    [[nodiscard]] bool HasActivePlayback() const noexcept;
    [[nodiscard]] bool IsCategoryPlaying(AudioCategory category) const noexcept;
    [[nodiscard]] int32_t SoundState(int32_t slot) const noexcept;
    [[nodiscard]] std::string ActiveAudioKey(int32_t slot) const;
    [[nodiscard]] uint64_t VoiceLoadSuccessCount() const noexcept;
    [[nodiscard]] uint64_t VoiceLoadMissCount() const noexcept;

   private:
    struct ChannelSlot {
        OpusMemoryStream stream;
        std::string asset_key;
        AudioCategory category = AudioCategory::kBgm;
        bool loaded = false;
        bool playing = false;
        bool loop = false;
        bool stop_on_fade_complete = false;
        bool do_not_resume_on_save_load = false;
        float volume_0_1 = 1.0f;
        float current_fade = 1.0f;
        float target_fade = 1.0f;
        float fade_step_per_frame = 0.0f;
        float last_applied_gain = 0.0f;
    };

    void LoadSlotLocked(ChannelSlot& ch, std::string_view raw_cp932_path);
    void StartFadeLocked(ChannelSlot& ch, float target, int32_t fade_ms,
                         bool stop_when_done) noexcept;
    void MixSlotLocked(ChannelSlot& ch, float* out_stereo, int32_t num_frames,
                       bool group_silent) noexcept;
    [[nodiscard]] float CategoryVolumeLocked(AudioCategory category) const noexcept;

    mutable std::mutex mutex_;
    const LayeredVfs* vfs_ = nullptr;
    std::array<ChannelSlot, kMaxAudioSlots> audio_slots_{};
    std::array<ChannelSlot, kMaxSoundSlots> sound_slots_{};
    std::array<float, kNumCategories> category_vol_{1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
                                                    1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    float master_vol_ = 1.0f;
    uint64_t voice_load_ok_count_ = 0;
    uint64_t voice_load_miss_count_ = 0;
    std::array<float, 1024> scratch_stereo_{};
};

}  // namespace we
