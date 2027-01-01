#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

#include "we/audio/audio_mixer.h"

#ifdef __ANDROID__
#include <oboe/Oboe.h>
#endif

namespace we {

// Android Oboe 48 kHz float stereo output driver feeding from AudioMixer.
// On non-Android hosts, compiles as a lightweight no-op stub so callers stay portable.
class OboeAudioDriver
#ifdef __ANDROID__
    final : public oboe::AudioStreamDataCallback,
            public oboe::AudioStreamErrorCallback
#endif
{
   public:
    explicit OboeAudioDriver(AudioMixer* mixer) noexcept;
    ~OboeAudioDriver();

    OboeAudioDriver(const OboeAudioDriver&) = delete;
    OboeAudioDriver& operator=(const OboeAudioDriver&) = delete;

    [[nodiscard]] bool Start();
    void Pause();
    void Resume();
    void Stop();

    [[nodiscard]] bool IsRunning() const noexcept { return running_.load(); }

#ifdef __ANDROID__
    oboe::DataCallbackResult onAudioReady(oboe::AudioStream* audio_stream, void* audio_data,
                                          int32_t num_frames) override;
    void onErrorAfterClose(oboe::AudioStream* audio_stream, oboe::Result error) override;
#endif

   private:
    AudioMixer* mixer_ = nullptr;
    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
#ifdef __ANDROID__
    std::shared_ptr<oboe::AudioStream> stream_;
#endif
};

}  // namespace we
