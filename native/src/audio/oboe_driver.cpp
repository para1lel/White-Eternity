#include "we/audio/oboe_driver.h"

#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace we {

OboeAudioDriver::OboeAudioDriver(AudioMixer* mixer) noexcept : mixer_(mixer) {}

OboeAudioDriver::~OboeAudioDriver() {
    Stop();
}

bool OboeAudioDriver::Start() {
#ifdef __ANDROID__
    if (running_.load()) {
        return true;
    }
    oboe::AudioStreamBuilder builder;
    builder.setDirection(oboe::Direction::Output)
        ->setAudioApi(oboe::AudioApi::Unspecified)
        ->setSharingMode(oboe::SharingMode::Shared)
        ->setPerformanceMode(oboe::PerformanceMode::PowerSaving)
        ->setFormat(oboe::AudioFormat::Float)
        ->setChannelCount(oboe::ChannelCount::Stereo)
        ->setSampleRate(AudioMixer::kSampleRate)
        ->setUsage(oboe::Usage::Game)
        ->setContentType(oboe::ContentType::Music)
        ->setDataCallback(this)
        ->setErrorCallback(this);

    const oboe::Result open_res = builder.openStream(stream_);
    if (open_res != oboe::Result::OK || !stream_) {
        __android_log_print(ANDROID_LOG_ERROR, "WhiteEternityAudio", "Oboe openStream failed: %s",
                            oboe::convertToText(open_res));
        return false;
    }

    const oboe::Result start_res = stream_->requestStart();
    if (start_res != oboe::Result::OK) {
        __android_log_print(ANDROID_LOG_ERROR, "WhiteEternityAudio", "Oboe requestStart failed: %s",
                            oboe::convertToText(start_res));
        stream_->close();
        stream_.reset();
        return false;
    }

    paused_.store(false);
    running_.store(true);
    return true;
#else
    running_.store(true);
    paused_.store(false);
    return true;
#endif
}

void OboeAudioDriver::Pause() {
    paused_.store(true);
#ifdef __ANDROID__
    if (stream_) {
        (void)stream_->requestPause();
    }
#endif
}

void OboeAudioDriver::Resume() {
    paused_.store(false);
#ifdef __ANDROID__
    if (stream_) {
        (void)stream_->requestStart();
    } else if (running_.load()) {
        running_.store(false);
        (void)Start();
    }
#endif
}

void OboeAudioDriver::Stop() {
    running_.store(false);
    paused_.store(false);
#ifdef __ANDROID__
    if (stream_) {
        (void)stream_->stop();
        (void)stream_->close();
        stream_.reset();
    }
#endif
}

#ifdef __ANDROID__
oboe::DataCallbackResult OboeAudioDriver::onAudioReady(oboe::AudioStream* /*audio_stream*/,
                                                       void* audio_data, int32_t num_frames) {
    auto* out = static_cast<float*>(audio_data);
    if (mixer_ != nullptr && !paused_.load()) {
        mixer_->MixFrames(out, num_frames, /*non_blocking=*/true);
    } else {
        std::fill_n(out, static_cast<size_t>(num_frames) * AudioMixer::kChannels, 0.0f);
    }
    return oboe::DataCallbackResult::Continue;
}

void OboeAudioDriver::onErrorAfterClose(oboe::AudioStream* /*audio_stream*/, oboe::Result error) {
    __android_log_print(ANDROID_LOG_WARN, "WhiteEternityAudio",
                        "Oboe stream closed (%s), restarting if active",
                        oboe::convertToText(error));
    stream_.reset();
    if (running_.load() && !paused_.load()) {
        running_.store(false);
        (void)Start();
    }
}
#endif

}  // namespace we
