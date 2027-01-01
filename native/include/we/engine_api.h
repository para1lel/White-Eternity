#pragma once

#include <cstdint>
#include <string>

#include "we/types.h"

namespace we {

struct EngineConfig {
    std::string saves_dir;
    std::string override_dir;
    uint32_t target_fps = 60;
    bool ambient_pillarbox = false;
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

    [[nodiscard]] StatusCode Initialize() noexcept;
    void Shutdown() noexcept;

    void OnTouch(const TouchInputEvent& event) noexcept;
    [[nodiscard]] RenderMode Tick(double dt_ms) noexcept;

    [[nodiscard]] bool IsInitialized() const noexcept { return initialized_; }
    [[nodiscard]] static const char* VersionString() noexcept;

   private:
    EngineConfig config_;
    bool initialized_ = false;
    bool dirty_ = true;
};

}  // namespace we
