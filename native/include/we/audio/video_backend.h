#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "we/subsystems.h"

namespace we {

// Maps raw CP932 FVP video paths (e.g. "movie/01.wmv", "meffect/001.wmv")
// to Companion APK MP4 asset filenames ("movie_01.mp4", "movie_02.mp4", "meffect_001.mp4").
[[nodiscard]] std::string MapFvpVideoPathToMp4(std::string_view raw_cp932_path);

// Hardware video playback backend bridging IVideoBackend to Android MediaPlayer + SurfaceTexture.
// Uses callback hooks so it is unit-testable on Linux host without JNI.
class VideoBackend final : public IVideoBackend {
   public:
    struct PlatformHooks {
        std::function<bool(const std::string& mp4_asset_name, int32_t flags)> open_fn;
        std::function<int32_t(int32_t mode)> state_fn;
        std::function<void()> stop_fn;
    };

    VideoBackend() = default;
    explicit VideoBackend(PlatformHooks hooks);
    ~VideoBackend() override = default;

    void SetHooks(PlatformHooks hooks);

    [[nodiscard]] bool MovieOpen(std::string_view raw_cp932_path, int32_t flags) override;
    [[nodiscard]] int32_t MovieState(int32_t mode) const override;
    void MovieStop() override;

    // Called from SurfaceTexture.onFrameAvailable (via JNI) to request a GL redraw.
    void NotifyFrameAvailable() noexcept { frame_available_.store(true); }
    [[nodiscard]] bool ConsumeFrameAvailable() noexcept { return frame_available_.exchange(false); }
    [[nodiscard]] bool IsPlaying() const noexcept { return playing_.load(); }

   private:
    PlatformHooks hooks_{};
    std::atomic<bool> playing_{false};
    std::atomic<bool> frame_available_{false};
};

}  // namespace we
