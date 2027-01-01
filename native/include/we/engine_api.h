#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "we/audio/audio_mixer.h"
#include "we/audio/file_save_backend.h"
#include "we/audio/input_backend.h"
#include "we/audio/video_backend.h"
#include "we/render/scene_state.h"
#include "we/types.h"
#include "we/vfs.h"
#include "we/vm/fvp_vm.h"
#include "we/vm/hcb_loader.h"
#include "we/vm/text_decoder.h"

namespace we {

struct EngineConfig {
    std::string saves_dir;
    std::string override_dir;
    uint32_t target_fps = 60;
    bool ambient_pillarbox = false;
    size_t image_cache_bytes = 256ULL * 1024 * 1024;
};

struct EngineBootBuffers {
    std::span<const uint8_t> hcb_bytes;
    std::string_view snow_sjis_to_chs_json;
    std::string_view l10n_strings_json;
    std::vector<uint8_t> font_ttf_bytes;
};

enum class RenderMode : uint8_t {
    kIdleStatic = 0,
    kActiveAnimating = 1,
};

struct TouchInputEvent {
    int32_t action = 0;
    float virtual_x = 0.0f;
    float virtual_y = 0.0f;
    int32_t pointer_count = 1;
};

class Engine {
   public:
    explicit Engine(EngineConfig config);

    // Lightweight initialization (no script loaded; useful for scaffold/stub tests).
    [[nodiscard]] StatusCode Initialize() noexcept;

    // Full game initialization from in-memory HCB, localization tables, and LXGW WenKai TTF.
    [[nodiscard]] StatusCode InitializeFromBuffers(EngineBootBuffers buffers);

    void Shutdown() noexcept;
    void ResetGame() noexcept;

    void MountArchive(uint8_t priority, std::shared_ptr<WepkArchive> archive);
    void SetSavesDir(std::string saves_dir);
    void SetVideoHooks(VideoBackend::PlatformHooks hooks);
    void SetThumbnailCallback(SceneState::ThumbnailCallback cb);
    void NotifyVideoFrame() noexcept;

    void OnTouch(const TouchInputEvent& event) noexcept;
    [[nodiscard]] RenderMode Tick(double dt_ms) noexcept;

    [[nodiscard]] bool IsInitialized() const noexcept { return initialized_; }
    [[nodiscard]] bool IsGameLoaded() const noexcept { return vm_ != nullptr; }
    [[nodiscard]] bool HasExitRequested() const noexcept;
    [[nodiscard]] bool NeedsImmediateTick() const noexcept;

    [[nodiscard]] LayeredVfs& Vfs() noexcept { return vfs_; }
    [[nodiscard]] const LayeredVfs& Vfs() const noexcept { return vfs_; }
    [[nodiscard]] SceneState& Scene() noexcept { return scene_; }
    [[nodiscard]] const SceneState& Scene() const noexcept { return scene_; }
    [[nodiscard]] AudioMixer& Audio() noexcept { return audio_; }
    [[nodiscard]] VideoBackend& Video() noexcept { return video_; }
    [[nodiscard]] InputBackend& Input() noexcept { return input_; }
    [[nodiscard]] vm::TextDecoder& TextDecoder() noexcept { return text_decoder_; }
    [[nodiscard]] vm::FvpVm* Vm() noexcept { return vm_.get(); }
    [[nodiscard]] const vm::FvpVm* Vm() const noexcept { return vm_.get(); }

    [[nodiscard]] static const char* VersionString() noexcept;

   private:
    EngineConfig config_;
    LayeredVfs vfs_;
    SceneState scene_;
    AudioMixer audio_;
    VideoBackend video_;
    InputBackend input_;
    std::unique_ptr<AndroidSaveBackend> save_backend_;
    vm::TextDecoder text_decoder_;
    vm::HcbProgram program_;
    std::unique_ptr<vm::FvpVm> vm_;
    bool initialized_ = false;
    bool dirty_ = true;
};

}  // namespace we
