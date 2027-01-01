#include "we/engine_api.h"

#include <utility>

namespace we {

Engine::Engine(EngineConfig config) : config_(std::move(config)) {}

StatusCode Engine::Initialize() noexcept {
    initialized_ = true;
    dirty_ = true;
    return StatusCode::kOk;
}

void Engine::Shutdown() noexcept {
    initialized_ = false;
    dirty_ = false;
}

void Engine::OnTouch(const TouchInputEvent& /*event*/) noexcept {
    dirty_ = true;
}

RenderMode Engine::Tick(double /*dt_ms*/) noexcept {
    if (!initialized_) {
        return RenderMode::kIdleStatic;
    }
    if (dirty_) {
        dirty_ = false;
        return RenderMode::kActiveAnimating;
    }
    return RenderMode::kIdleStatic;
}

const char* Engine::VersionString() noexcept {
    return "WhiteEternity-Native-0.1.0";
}

}  // namespace we
