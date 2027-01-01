#include "we/audio/audio_mixer.h"

#ifdef __ANDROID__
#include <android/log.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace we {

namespace {

float ClampVol01(int32_t vol_0_100) noexcept {
    return std::clamp(static_cast<float>(vol_0_100) / 100.0f, 0.0f, 1.0f);
}

int32_t CategoryIndex(AudioCategory cat) noexcept {
    const auto idx = static_cast<int32_t>(cat);
    if (idx < 0 || idx >= AudioMixer::kNumCategories) {
        return static_cast<int32_t>(AudioCategory::kSe);
    }
    return idx;
}

float SoftClip(float x) noexcept {
    if (x > 1.0f || x < -1.0f) {
        return std::tanh(x);
    }
    return x;
}

}  // namespace

AudioMixer::AudioMixer(const LayeredVfs* vfs) noexcept : vfs_(vfs) {
    for (auto& ch : audio_slots_) {
        ch.category = AudioCategory::kBgm;
    }
    for (auto& ch : sound_slots_) {
        ch.category = AudioCategory::kSe;
    }
}

void AudioMixer::SetVfs(const LayeredVfs* vfs) noexcept {
    std::scoped_lock lock(mutex_);
    vfs_ = vfs;
}

void AudioMixer::LoadSlotLocked(ChannelSlot& ch, std::string_view raw_cp932_path) {
    ch.playing = false;
    ch.loop = false;
    ch.stop_on_fade_complete = false;
    ch.loaded = false;
    ch.stream.Close();

    if (vfs_ == nullptr || raw_cp932_path.empty()) {
        return;
    }

    const auto asset = vfs_->Open(raw_cp932_path);
    if (!asset.has_value() || asset->entry.codec != WepkCodec::kOggOpus) {
        if (ch.category == AudioCategory::kVoice) {
            ++voice_load_miss_count_;
        }
#ifdef __ANDROID__
        __android_log_print(ANDROID_LOG_WARN, "WhiteEternityAudio",
                            "Audio VFS miss or non-Opus asset: %.*s (found=%d)",
                            static_cast<int>(raw_cp932_path.size()), raw_cp932_path.data(),
                            asset.has_value() ? 1 : 0);
#endif
        return;
    }
    if (ch.stream.Open(asset->payload) == StatusCode::kOk) {
        ch.loaded = true;
        ch.current_fade = 1.0f;
        ch.target_fade = 1.0f;
        ch.fade_step_per_frame = 0.0f;
        if (ch.category == AudioCategory::kVoice) {
            ++voice_load_ok_count_;
#ifdef __ANDROID__
            if (voice_load_ok_count_ <= 8) {
                __android_log_print(ANDROID_LOG_INFO, "WhiteEternityAudio",
                                    "Voice loaded OK (#%llu): %.*s (bytes=%zu, frames=%lld)",
                                    static_cast<unsigned long long>(voice_load_ok_count_),
                                    static_cast<int>(raw_cp932_path.size()), raw_cp932_path.data(),
                                    asset->payload.size(),
                                    static_cast<long long>(ch.stream.TotalPcmFrames()));
            }
#endif
        }
    } else {
        if (ch.category == AudioCategory::kVoice) {
            ++voice_load_miss_count_;
        }
#ifdef __ANDROID__
        __android_log_print(
            ANDROID_LOG_WARN, "WhiteEternityAudio", "Opus decode open failed: %.*s (bytes=%zu)",
            static_cast<int>(raw_cp932_path.size()), raw_cp932_path.data(), asset->payload.size());
#endif
    }
}

void AudioMixer::StartFadeLocked(ChannelSlot& ch, float target, int32_t fade_ms,
                                 bool stop_when_done) noexcept {
    ch.target_fade = std::clamp(target, 0.0f, 1.0f);
    ch.stop_on_fade_complete = stop_when_done;
    if (fade_ms <= 0) {
        ch.current_fade = ch.target_fade;
        ch.fade_step_per_frame = 0.0f;
        if (stop_when_done && ch.target_fade <= 0.0f) {
            ch.playing = false;
            ch.stop_on_fade_complete = false;
        }
        return;
    }
    const float frames = (static_cast<float>(fade_ms) * static_cast<float>(kSampleRate)) / 1000.0f;
    ch.fade_step_per_frame = (ch.target_fade - ch.current_fade) / std::max(frames, 1.0f);
}

float AudioMixer::CategoryVolumeLocked(AudioCategory category) const noexcept {
    return category_vol_[static_cast<size_t>(CategoryIndex(category))];
}

void AudioMixer::AudioLoad(int32_t slot, std::string_view raw_cp932_path) {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxAudioSlots) {
        return;
    }
    LoadSlotLocked(audio_slots_[static_cast<size_t>(slot)], raw_cp932_path);
}

void AudioMixer::AudioPlay(int32_t slot, bool loop) {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxAudioSlots) {
        return;
    }
    auto& ch = audio_slots_[static_cast<size_t>(slot)];
    if (!ch.loaded) {
        return;
    }
    (void)ch.stream.SeekStart();
    ch.loop = loop;
    ch.playing = true;
    ch.stop_on_fade_complete = false;
    ch.current_fade = 1.0f;
    ch.target_fade = 1.0f;
    ch.fade_step_per_frame = 0.0f;
}

void AudioMixer::AudioStop(int32_t slot, int32_t fade_ms) {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxAudioSlots) {
        return;
    }
    auto& ch = audio_slots_[static_cast<size_t>(slot)];
    if (!ch.playing) {
        return;
    }
    StartFadeLocked(ch, 0.0f, fade_ms, true);
}

int32_t AudioMixer::AudioState(int32_t slot) const {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxAudioSlots) {
        return 0;
    }
    return audio_slots_[static_cast<size_t>(slot)].playing ? 1 : 0;
}

void AudioMixer::AudioType(int32_t slot, AudioCategory category) {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxAudioSlots) {
        return;
    }
    audio_slots_[static_cast<size_t>(slot)].category = category;
}

void AudioMixer::AudioVol(int32_t slot, int32_t vol_0_100, int32_t fade_ms) {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxAudioSlots) {
        return;
    }
    auto& ch = audio_slots_[static_cast<size_t>(slot)];
    const float target = ClampVol01(vol_0_100);
    if (fade_ms <= 0) {
        ch.volume_0_1 = target;
        ch.current_fade = 1.0f;
        ch.target_fade = 1.0f;
        ch.fade_step_per_frame = 0.0f;
    } else {
        // Ramp via fade factor while keeping volume_0_1 normalized to 1.0.
        const float cur_effective = ch.volume_0_1 * ch.current_fade;
        ch.volume_0_1 = 1.0f;
        ch.current_fade = cur_effective;
        StartFadeLocked(ch, target, fade_ms, false);
    }
}

void AudioMixer::AudioSilentOn(bool /*silent*/) {
    // Verified against WhiteEternity_FHD.exe 0x439d30: AudioSilentOn(slot) marks only that slot as
    // non-resumable across save/load and NEVER mutes active BGM/voice playback.
}

void AudioMixer::SoundLoad(int32_t slot, std::string_view raw_cp932_path) {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxSoundSlots) {
        return;
    }
    LoadSlotLocked(sound_slots_[static_cast<size_t>(slot)], raw_cp932_path);
}

void AudioMixer::SoundPlay(int32_t slot, bool loop, int32_t fade_in_ms) {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxSoundSlots) {
        return;
    }
    auto& ch = sound_slots_[static_cast<size_t>(slot)];
    if (!ch.loaded) {
        return;
    }
    (void)ch.stream.SeekStart();
    ch.loop = loop;
    ch.playing = true;
    ch.stop_on_fade_complete = false;
    if (fade_in_ms > 0) {
        ch.current_fade = 0.0f;
        StartFadeLocked(ch, 1.0f, fade_in_ms, false);
    } else {
        ch.current_fade = 1.0f;
        ch.target_fade = 1.0f;
        ch.fade_step_per_frame = 0.0f;
    }
}

void AudioMixer::SoundStop(int32_t slot, int32_t fade_ms) {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxSoundSlots) {
        return;
    }
    auto& ch = sound_slots_[static_cast<size_t>(slot)];
    if (!ch.playing) {
        return;
    }
    StartFadeLocked(ch, 0.0f, fade_ms, true);
}

void AudioMixer::SoundType(int32_t slot, AudioCategory category) {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxSoundSlots) {
        return;
    }
    sound_slots_[static_cast<size_t>(slot)].category = category;
}

void AudioMixer::SoundTypeVol(AudioCategory category, int32_t vol_0_100) {
    std::scoped_lock lock(mutex_);
    category_vol_[static_cast<size_t>(CategoryIndex(category))] = ClampVol01(vol_0_100);
}

void AudioMixer::SoundVol(int32_t slot, int32_t vol_0_100, int32_t fade_ms) {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxSoundSlots) {
        return;
    }
    auto& ch = sound_slots_[static_cast<size_t>(slot)];
    const float target = ClampVol01(vol_0_100);
    if (fade_ms <= 0) {
        ch.volume_0_1 = target;
        ch.current_fade = 1.0f;
        ch.target_fade = 1.0f;
        ch.fade_step_per_frame = 0.0f;
    } else {
        const float cur_effective = ch.volume_0_1 * ch.current_fade;
        ch.volume_0_1 = 1.0f;
        ch.current_fade = cur_effective;
        StartFadeLocked(ch, target, fade_ms, false);
    }
}

void AudioMixer::SoundMasterVol(int32_t vol_0_100) {
    std::scoped_lock lock(mutex_);
    master_vol_ = ClampVol01(vol_0_100);
}

void AudioMixer::SoundSilentOn(bool /*silent*/) {
    // Verified against WhiteEternity_FHD.exe 0x43c650: SoundSilentOn(slot) marks only that slot as
    // non-resumable across save/load and NEVER mutes active sound playback.
}

void AudioMixer::MixSlotLocked(ChannelSlot& ch, float* out_stereo, int32_t num_frames,
                               bool group_silent) noexcept {
    if (!ch.playing || !ch.loaded) {
        return;
    }

    const float base_gain =
        group_silent ? 0.0f : (master_vol_ * CategoryVolumeLocked(ch.category) * ch.volume_0_1);

    int32_t offset = 0;
    const int32_t chunk_cap = static_cast<int32_t>(scratch_stereo_.size()) / kChannels;
    while (offset < num_frames && ch.playing) {
        const int32_t chunk = std::min(num_frames - offset, chunk_cap);
        const int32_t got = ch.stream.ReadStereoFloat(scratch_stereo_.data(), chunk, ch.loop);

        for (int32_t i = 0; i < got; ++i) {
            if (ch.fade_step_per_frame != 0.0f) {
                ch.current_fade += ch.fade_step_per_frame;
                if ((ch.fade_step_per_frame > 0.0f && ch.current_fade >= ch.target_fade) ||
                    (ch.fade_step_per_frame < 0.0f && ch.current_fade <= ch.target_fade)) {
                    ch.current_fade = ch.target_fade;
                    ch.fade_step_per_frame = 0.0f;
                    if (ch.stop_on_fade_complete && ch.target_fade <= 0.0f) {
                        ch.playing = false;
                        ch.stop_on_fade_complete = false;
                    }
                }
            }

            const float desired_gain = base_gain * ch.current_fade;
            // Gentle one-pole smoothing (~2ms) to prevent zipper clicks on abrupt vol/mute changes.
            ch.last_applied_gain += (desired_gain - ch.last_applied_gain) * 0.02f;
            const float g = ch.last_applied_gain;

            const auto dst_idx = static_cast<size_t>(offset + i) * kChannels;
            const auto src_idx = static_cast<size_t>(i) * kChannels;
            out_stereo[dst_idx] += scratch_stereo_[src_idx] * g;
            out_stereo[dst_idx + 1] += scratch_stereo_[src_idx + 1] * g;

            if (!ch.playing) {
                break;
            }
        }

        if (got < chunk && !ch.loop) {
            ch.playing = false;
            ch.last_applied_gain = 0.0f;
            break;
        }
        if (got == 0) {
            ch.playing = false;
            break;
        }
        offset += got;
    }
}

void AudioMixer::MixFrames(float* out_stereo, int32_t num_frames, bool non_blocking) noexcept {
    if (out_stereo == nullptr || num_frames <= 0) {
        return;
    }
    const size_t total_samples = static_cast<size_t>(num_frames) * kChannels;
    std::memset(out_stereo, 0, total_samples * sizeof(float));

    std::unique_lock<std::mutex> lock(mutex_, std::defer_lock);
    if (non_blocking) {
        if (!lock.try_lock()) {
            return;
        }
    } else {
        lock.lock();
    }

    for (auto& ch : audio_slots_) {
        MixSlotLocked(ch, out_stereo, num_frames, false);
    }
    for (auto& ch : sound_slots_) {
        MixSlotLocked(ch, out_stereo, num_frames, false);
    }

    for (size_t i = 0; i < total_samples; ++i) {
        out_stereo[i] = SoftClip(out_stereo[i]);
    }
}

bool AudioMixer::HasActivePlayback() const noexcept {
    std::scoped_lock lock(mutex_);
    for (const auto& ch : audio_slots_) {
        if (ch.playing) {
            return true;
        }
    }
    for (const auto& ch : sound_slots_) {
        if (ch.playing) {
            return true;
        }
    }
    return false;
}

bool AudioMixer::IsCategoryPlaying(AudioCategory category) const noexcept {
    std::scoped_lock lock(mutex_);
    for (const auto& ch : audio_slots_) {
        if (ch.playing && ch.category == category) {
            return true;
        }
    }
    for (const auto& ch : sound_slots_) {
        if (ch.playing && ch.category == category) {
            return true;
        }
    }
    return false;
}

int32_t AudioMixer::SoundState(int32_t slot) const noexcept {
    std::scoped_lock lock(mutex_);
    if (slot < 0 || slot >= kMaxSoundSlots) {
        return 0;
    }
    return sound_slots_[static_cast<size_t>(slot)].playing ? 1 : 0;
}

uint64_t AudioMixer::VoiceLoadSuccessCount() const noexcept {
    std::scoped_lock lock(mutex_);
    return voice_load_ok_count_;
}

uint64_t AudioMixer::VoiceLoadMissCount() const noexcept {
    std::scoped_lock lock(mutex_);
    return voice_load_miss_count_;
}

}  // namespace we
