#pragma once

#include <cstdint>
#include <mutex>

#include "we/subsystems.h"

namespace we {

// Portable virtual 1920x1080 input & VN touch gesture mapper implementing IInputBackend.
// Projects physical Xiaomi 20:9 screen coordinates through the centered 16:9 letterbox/pillarbox.
class InputBackend final : public IInputBackend {
   public:
    InputBackend() = default;
    ~InputBackend() override = default;

    // Configures physical surface dimensions to compute centered 16:9 virtual projection.
    void SetSurfaceSize(int32_t width, int32_t height) noexcept;

    // Projects physical pixel coordinate into virtual [0..1920) x [0..1080).
    // Returns false if the point falls inside the letterbox/pillarbox margin.
    [[nodiscard]] bool ProjectToVirtual(float phys_x, float phys_y, int32_t& out_vx,
                                        int32_t& out_vy) const noexcept;

    // Touch lifecycle entry points (called from GameActivity / Android input thread).
    void OnTouchDown(int32_t pointer_id, float phys_x, float phys_y, int32_t pointer_count,
                     int64_t time_ms) noexcept;
    void OnTouchMove(int32_t pointer_id, float phys_x, float phys_y, int64_t time_ms) noexcept;
    void OnTouchUp(int32_t pointer_id, float phys_x, float phys_y, int32_t remaining_pointers,
                   int64_t time_ms) noexcept;
    void OnTouchCancel() noexcept;

    // Android Back key / Compose quick-bar button injection.
    void OnBackPressed() noexcept;
    void InjectPulse(InputBit bit) noexcept;
    void SetHold(InputBit bit, bool held) noexcept;

    // Advances gesture timers (e.g. >= 250ms long-press -> kCtrl fast-forward skip)
    // and latches per-frame Down/Up/Repeat/Wheel masks for the VM tick.
    void BeginFrame(int64_t now_ms) noexcept;
    void EndFrame() noexcept;

    // Returns true if a gesture timer (long-press) or queued pulse requires waking ALooper.
    [[nodiscard]] bool HasPendingInput() const noexcept;
    [[nodiscard]] int32_t NextWakeupMs(int64_t now_ms) const noexcept;

    // IInputBackend implementation
    void InputFlash() override;
    [[nodiscard]] bool InputGetCursIn() const override;
    [[nodiscard]] int32_t InputGetCursX() const override;
    [[nodiscard]] int32_t InputGetCursY() const override;
    [[nodiscard]] uint32_t InputGetDown() const override;
    [[nodiscard]] uint32_t InputGetUp() const override;
    [[nodiscard]] uint32_t InputGetState() const override;
    [[nodiscard]] uint32_t InputGetRepeat() const override;
    [[nodiscard]] int32_t InputGetWheel() const override;
    void ControlMask(int32_t mask) override;
    void ControlPulse() override;

   private:
    static constexpr int64_t kLongPressMs = 250;
    static constexpr int32_t kTapHoverSettleFrames = 2;
    static constexpr float kSwipeThresholdPx = 60.0f;
    static constexpr float kScrollStepPx = 90.0f;
    static constexpr float kTapSlopPx = 28.0f;
    static constexpr int32_t kScrollbarEdgeVx = 1720;

    mutable std::mutex mutex_;

    int32_t surface_w_ = static_cast<int32_t>(kVirtualWidth);
    int32_t surface_h_ = static_cast<int32_t>(kVirtualHeight);
    float vp_x_ = 0.0f;
    float vp_y_ = 0.0f;
    float vp_w_ = static_cast<float>(kVirtualWidth);
    float vp_h_ = static_cast<float>(kVirtualHeight);

    bool curs_in_ = false;
    int32_t curs_x_ = 0;
    int32_t curs_y_ = 0;

    // Queued inputs accumulated between frames
    uint32_t pending_pulse_mask_ = 0;
    uint32_t held_mask_ = 0;
    uint32_t prev_state_mask_ = 0;
    int32_t pending_wheel_ = 0;

    // Latched frame state visible to FVP VM syscalls
    uint32_t frame_down_ = 0;
    uint32_t frame_up_ = 0;
    uint32_t frame_state_ = 0;
    uint32_t frame_repeat_ = 0;
    int32_t frame_wheel_ = 0;
    bool ctrl_masked_ = false;

    // Active touch gesture tracker
    bool primary_down_ = false;
    int32_t primary_id_ = -1;
    int32_t second_id_ = -1;
    float down_x_ = 0.0f;
    float down_y_ = 0.0f;
    float second_down_x_ = 0.0f;
    float second_down_y_ = 0.0f;
    float last_x_ = 0.0f;
    float last_y_ = 0.0f;
    float last_scroll_y_ = 0.0f;
    int32_t down_vx_ = 0;
    int32_t down_vy_ = 0;
    int32_t live_vx_ = 0;
    int32_t live_vy_ = 0;
    bool live_in_ = false;
    int64_t down_time_ms_ = 0;
    bool moved_beyond_slop_ = false;
    bool swipe_consumed_ = false;
    bool swipe_up_active_ = false;
    bool long_press_active_ = false;
    bool lmb_drag_active_ = false;
    bool drag_start_pending_ = false;
    bool drag_release_pending_ = false;
    bool two_finger_seen_ = false;
    bool two_finger_moved_ = false;
    bool pending_tap_click_ = false;
    int32_t hover_frames_at_touch_ = 0;
};

}  // namespace we
