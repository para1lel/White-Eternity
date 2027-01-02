#include "we/engine_api.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace we {

Engine::Engine(EngineConfig config)
    : config_(std::move(config)), scene_(&vfs_, config_.image_cache_bytes), audio_(&vfs_) {
    if (!config_.saves_dir.empty()) {
        save_backend_ = std::make_unique<AndroidSaveBackend>(config_.saves_dir);
    }
}

StatusCode Engine::Initialize() noexcept {
    initialized_ = true;
    dirty_ = true;
    return StatusCode::kOk;
}

StatusCode Engine::InitializeFromBuffers(EngineBootBuffers buffers) {
    if (buffers.hcb_bytes.empty()) {
        return StatusCode::kInvalidArgument;
    }

    vm::HcbProgram parsed;
    const StatusCode parse_status = vm::HcbLoader::Parse(buffers.hcb_bytes, parsed);
    if (parse_status != StatusCode::kOk) {
        return parse_status;
    }

    if (!buffers.snow_sjis_to_chs_json.empty()) {
        const StatusCode st = text_decoder_.LoadSnowRemapJson(buffers.snow_sjis_to_chs_json);
        if (st != StatusCode::kOk) {
            return st;
        }
    }
    if (!buffers.l10n_strings_json.empty()) {
        const StatusCode st = text_decoder_.LoadL10nOverridesJson(buffers.l10n_strings_json);
        if (st != StatusCode::kOk) {
            return st;
        }
    }
    if (!buffers.font_ttf_bytes.empty()) {
        (void)scene_.Text().LoadFontFromMemory(std::move(buffers.font_ttf_bytes));
    }

    program_ = std::move(parsed);
    const vm::VmBackends backends{
        .render = &scene_,
        .audio = &audio_,
        .video = &video_,
        .input = &input_,
        .save = save_backend_.get(),
    };
    vm_ = std::make_unique<vm::FvpVm>(&program_, backends, &text_decoder_);
    const StatusCode reset_status = vm_->Reset();
    if (reset_status != StatusCode::kOk) {
        vm_.reset();
        return reset_status;
    }

    initialized_ = true;
    dirty_ = true;
    return StatusCode::kOk;
}

void Engine::Shutdown() noexcept {
    if (vm_ != nullptr && save_backend_ != nullptr) {
        (void)vm_->FlushGlobalSave();
    }
    video_.MovieStop();
    initialized_ = false;
    dirty_ = false;
}

void Engine::ResetGame() noexcept {
    Shutdown();
    vm_.reset();
    scene_.ClearRedrawFlag();
}

void Engine::MountArchive(uint8_t priority, std::shared_ptr<WepkArchive> archive) {
    vfs_.AddArchive(priority, std::move(archive));
}

void Engine::SetSavesDir(std::string saves_dir) {
    if (vm_ != nullptr) {
        // Never destroy save_backend_ while an active VM holds a raw pointer to it.
        return;
    }
    if (save_backend_ != nullptr && config_.saves_dir == saves_dir) {
        return;
    }
    config_.saves_dir = std::move(saves_dir);
    if (!config_.saves_dir.empty()) {
        save_backend_ = std::make_unique<AndroidSaveBackend>(config_.saves_dir);
    } else {
        save_backend_.reset();
    }
}

void Engine::SetVideoHooks(VideoBackend::PlatformHooks hooks) {
    video_.SetHooks(std::move(hooks));
}

void Engine::SetThumbnailCallback(SceneState::ThumbnailCallback cb) {
    scene_.SetThumbnailCallback(std::move(cb));
}

void Engine::NotifyVideoFrame() noexcept {
    video_.NotifyFrameAvailable();
    scene_.SetVideoFrameActive(true);
    dirty_ = true;
}

void Engine::OnTouch(const TouchInputEvent& /*event*/) noexcept {
    dirty_ = true;
}

RenderMode Engine::Tick(double dt_ms) noexcept {
    if (!initialized_) {
        return RenderMode::kIdleStatic;
    }

    if (vm_ != nullptr) {
        // Clamp to 200 ms (above Android's 100 ms idle timer poll interval) so AUTO mode timers
        // advance at exact 1.0x real-time speed during IDLE_STATIC without leaping across pauses.
        const auto clamped_dt = static_cast<int32_t>(std::clamp(dt_ms, 0.0, 200.0));
        (void)vm_->StepFrame(clamped_dt);

        // Fast-forward turbo loop: when Ctrl-hold or in-game SKIP mode is active, run up to 24
        // additional VM frames within an ~8 ms wall-clock budget per 60 Hz display frame, stopping
        // immediately on choices, menus, unread boundaries, video playback, or skip release.
        if (vm_->IsFastSkipping()) {
            constexpr int32_t kMaxTurboSubSteps = 24;
            constexpr int64_t kTurboBudgetUs = 8000;
            const auto start_tp = std::chrono::steady_clock::now();
            const int32_t sub_dt = clamped_dt > 0 ? clamped_dt : 16;
            input_.EndFrame();  // Clear one-shot Down/Up edges while keeping held kCtrl active.
            scene_.SetDeferImageDecode(true);
            for (int32_t step = 0; step < kMaxTurboSubSteps; ++step) {
                if (!vm_->IsRunning() || vm_->HasExitRequested() || !vm_->IsFastSkipping() ||
                    video_.IsPlaying()) {
                    break;
                }
                (void)vm_->StepFrame(sub_dt);
                const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
                                            std::chrono::steady_clock::now() - start_tp)
                                            .count();
                if (elapsed_us >= kTurboBudgetUs) {
                    break;
                }
            }
            scene_.SetDeferImageDecode(false);
        }

        const bool video_frame = video_.ConsumeFrameAvailable();
        const bool video_active = video_.IsPlaying() && video_.MovieState(1) == 0;
        scene_.SetVideoFrameActive(video_active);

        const bool active = dirty_ || video_frame || scene_.NeedsRedraw() ||
                            input_.HasPendingInput() || vm_->NeedsImmediateTick();
        dirty_ = false;
        return active ? RenderMode::kActiveAnimating : RenderMode::kIdleStatic;
    }

    if (dirty_) {
        dirty_ = false;
        return RenderMode::kActiveAnimating;
    }
    return RenderMode::kIdleStatic;
}

bool Engine::HasExitRequested() const noexcept {
    return vm_ != nullptr && (vm_->HasExitRequested() || !vm_->IsRunning());
}

bool Engine::NeedsImmediateTick() const noexcept {
    return vm_ != nullptr && vm_->NeedsImmediateTick();
}

const char* Engine::VersionString() noexcept {
    return "WhiteEternity-Native-1.0.0";
}

}  // namespace we
