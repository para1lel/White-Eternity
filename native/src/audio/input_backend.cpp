#include "we/audio/input_backend.h"

#include <algorithm>
#include <cmath>

namespace we {

void InputBackend::SetSurfaceSize(int32_t width, int32_t height) noexcept {
    std::scoped_lock lock(mutex_);
    if (width <= 0 || height <= 0) {
        return;
    }
    surface_w_ = width;
    surface_h_ = height;

    const float target_aspect =
        static_cast<float>(kVirtualWidth) / static_cast<float>(kVirtualHeight);
    const auto phys_w = static_cast<float>(width);
    const auto phys_h = static_cast<float>(height);
    const float phys_aspect = phys_w / phys_h;

    if (phys_aspect > target_aspect) {
        // Wider than 16:9 (e.g. Xiaomi 20:9 landscape): pillarbox left/right
        vp_h_ = phys_h;
        vp_w_ = phys_h * target_aspect;
        vp_x_ = (phys_w - vp_w_) * 0.5f;
        vp_y_ = 0.0f;
    } else {
        // Taller than 16:9: letterbox top/bottom
        vp_w_ = phys_w;
        vp_h_ = phys_w / target_aspect;
        vp_x_ = 0.0f;
        vp_y_ = (phys_h - vp_h_) * 0.5f;
    }
}

bool InputBackend::ProjectToVirtual(float phys_x, float phys_y, int32_t& out_vx,
                                    int32_t& out_vy) const noexcept {
    if (vp_w_ <= 0.0f || vp_h_ <= 0.0f) {
        out_vx = 0;
        out_vy = 0;
        return false;
    }
    const float nx = (phys_x - vp_x_) / vp_w_;
    const float ny = (phys_y - vp_y_) / vp_h_;
    const bool inside = (nx >= 0.0f && nx <= 1.0f && ny >= 0.0f && ny <= 1.0f);

    const float clamped_x = std::clamp(nx, 0.0f, 1.0f);
    const float clamped_y = std::clamp(ny, 0.0f, 1.0f);
    out_vx = std::clamp(static_cast<int32_t>(std::lround(clamped_x * (kVirtualWidth - 1))), 0,
                        static_cast<int32_t>(kVirtualWidth - 1));
    out_vy = std::clamp(static_cast<int32_t>(std::lround(clamped_y * (kVirtualHeight - 1))), 0,
                        static_cast<int32_t>(kVirtualHeight - 1));
    return inside;
}

void InputBackend::OnTouchDown(int32_t pointer_id, float phys_x, float phys_y,
                               int32_t pointer_count, int64_t time_ms) noexcept {
    std::scoped_lock lock(mutex_);
    if (pointer_count >= 2) {
        two_finger_seen_ = true;
        second_id_ = pointer_id;
        second_down_x_ = phys_x;
        second_down_y_ = phys_y;
        if (long_press_active_) {
            held_mask_ &= ~InputBitMask(InputBit::kCtrl);
            long_press_active_ = false;
        }
        if (lmb_drag_active_) {
            held_mask_ &= ~InputBitMask(InputBit::kMouseLeft);
            lmb_drag_active_ = false;
            drag_start_pending_ = false;
            drag_release_pending_ = false;
        }
        return;
    }

    // If a rapid follow-up tap arrives at the same spot before the prior tap's hover settle
    // finished, flush the previous tap pulse instead of silently dropping it.
    if (pending_tap_click_ && std::hypot(phys_x - last_x_, phys_y - last_y_) <= kTapSlopPx * 2.0f) {
        pending_pulse_mask_ |= InputBitMask(InputBit::kMouseLeft);
    }

    int32_t vx = 0;
    int32_t vy = 0;
    const bool inside = ProjectToVirtual(phys_x, phys_y, vx, vy);
    curs_in_ = inside;
    curs_x_ = vx;
    curs_y_ = vy;
    down_vx_ = vx;
    down_vy_ = vy;
    live_in_ = inside;
    live_vx_ = vx;
    live_vy_ = vy;

    if (lmb_drag_active_) {
        held_mask_ &= ~InputBitMask(InputBit::kMouseLeft);
    }
    primary_down_ = true;
    primary_id_ = pointer_id;
    second_id_ = -1;
    down_x_ = phys_x;
    down_y_ = phys_y;
    last_x_ = phys_x;
    last_y_ = phys_y;
    last_scroll_y_ = phys_y;
    down_time_ms_ = time_ms;
    moved_beyond_slop_ = false;
    swipe_consumed_ = false;
    swipe_up_active_ = false;
    long_press_active_ = false;
    lmb_drag_active_ = false;
    drag_start_pending_ = false;
    drag_release_pending_ = false;
    two_finger_seen_ = false;
    two_finger_moved_ = false;
    pending_tap_click_ = false;
    hover_frames_at_touch_ = 0;
}

void InputBackend::OnTouchMove(int32_t pointer_id, float phys_x, float phys_y,
                               int64_t /*time_ms*/) noexcept {
    std::scoped_lock lock(mutex_);
    if (two_finger_seen_) {
        if (primary_down_ && pointer_id == primary_id_) {
            if (std::hypot(phys_x - down_x_, phys_y - down_y_) > kTapSlopPx) {
                two_finger_moved_ = true;
            }
        } else if (pointer_id == second_id_) {
            if (std::hypot(phys_x - second_down_x_, phys_y - second_down_y_) > kTapSlopPx) {
                two_finger_moved_ = true;
            }
        }
        return;
    }

    if (!primary_down_ || pointer_id != primary_id_) {
        return;
    }

    int32_t vx = 0;
    int32_t vy = 0;
    const bool inside = ProjectToVirtual(phys_x, phys_y, vx, vy);
    live_in_ = inside;
    live_vx_ = vx;
    live_vy_ = vy;
    if (!drag_start_pending_) {
        curs_in_ = inside;
        curs_x_ = vx;
        curs_y_ = vy;
    }

    last_x_ = phys_x;
    last_y_ = phys_y;
    const float dx = phys_x - down_x_;
    const float dy = phys_y - down_y_;
    if (std::hypot(dx, dy) > kTapSlopPx) {
        moved_beyond_slop_ = true;
    }

    if (lmb_drag_active_) {
        return;
    }

    if (swipe_up_active_) {
        while ((phys_y - last_scroll_y_) <= -kScrollStepPx) {
            pending_wheel_ += 1;
            last_scroll_y_ -= kScrollStepPx;
        }
        while ((phys_y - last_scroll_y_) >= kScrollStepPx) {
            pending_wheel_ -= 1;
            last_scroll_y_ += kScrollStepPx;
        }
        return;
    }

    if (swipe_consumed_ || long_press_active_) {
        return;
    }

    // Horizontal drags anywhere (OPTION sliders, BGM seek, CG pan) and vertical drags on the
    // right-edge scrollbar strip (Backlog/Font scrollbars) hold kMouseLeft at the touch-down
    // coordinate for 1 frame so FVP latches the control, then stream live cursor coordinates.
    const bool horizontal_drag = std::abs(dx) >= std::abs(dy) * 0.8f;
    const bool scrollbar_drag = down_vx_ >= kScrollbarEdgeVx;
    if (moved_beyond_slop_ && (horizontal_drag || scrollbar_drag)) {
        lmb_drag_active_ = true;
        drag_start_pending_ = true;
        drag_release_pending_ = false;
        curs_in_ = true;
        curs_x_ = down_vx_;
        curs_y_ = down_vy_;
        held_mask_ |= InputBitMask(InputBit::kMouseLeft);
        return;
    }

    if (std::abs(dy) >= kSwipeThresholdPx && std::abs(dy) > std::abs(dx) * 1.25f) {
        swipe_consumed_ = true;
        if (dy < 0.0f) {
            // Swipe up -> Wheel up / Backlog (+ continuous wheel scroll while held)
            swipe_up_active_ = true;
            last_scroll_y_ = phys_y;
            pending_wheel_ += 1;
            pending_pulse_mask_ |= InputBitMask(InputBit::kUp);
        } else {
            // Swipe down -> Hide / restore text window
            pending_pulse_mask_ |= InputBitMask(InputBit::kSpace);
        }
    }
}

void InputBackend::OnTouchUp(int32_t pointer_id, float phys_x, float phys_y,
                             int32_t remaining_pointers, int64_t time_ms) noexcept {
    std::scoped_lock lock(mutex_);
    int32_t vx = 0;
    int32_t vy = 0;
    const bool inside = ProjectToVirtual(phys_x, phys_y, vx, vy);
    live_in_ = inside;
    live_vx_ = vx;
    live_vy_ = vy;
    if (!drag_start_pending_) {
        curs_in_ = inside;
        curs_x_ = vx;
        curs_y_ = vy;
    }

    if (long_press_active_) {
        held_mask_ &= ~InputBitMask(InputBit::kCtrl);
        long_press_active_ = false;
    }

    if (two_finger_seen_) {
        if (remaining_pointers == 0) {
            // Stationary two-finger tap -> Right click (System menu / Cancel); pinch/drag ignored.
            if (!two_finger_moved_ && !moved_beyond_slop_ &&
                (time_ms - down_time_ms_) < kLongPressMs && !swipe_consumed_) {
                pending_pulse_mask_ |= InputBitMask(InputBit::kMouseRight);
            }
            primary_down_ = false;
            primary_id_ = -1;
            second_id_ = -1;
            two_finger_seen_ = false;
            two_finger_moved_ = false;
        }
        return;
    }

    if (primary_down_ && pointer_id == primary_id_) {
        if (lmb_drag_active_) {
            if (drag_start_pending_) {
                // Ensure the press frame at down_vx_ and drag move to live_vx_ run before release.
                drag_release_pending_ = true;
            } else {
                held_mask_ &= ~InputBitMask(InputBit::kMouseLeft);
                lmb_drag_active_ = false;
            }
            primary_down_ = false;
            primary_id_ = -1;
            swipe_up_active_ = false;
            return;
        }
        const bool is_tap =
            !moved_beyond_slop_ && !swipe_consumed_ && (time_ms - down_time_ms_) < kLongPressMs;
        if (is_tap) {
            if (hover_frames_at_touch_ >= kTapHoverSettleFrames) {
                pending_pulse_mask_ |= InputBitMask(InputBit::kMouseLeft);
            } else {
                pending_tap_click_ = true;
            }
        }
        primary_down_ = false;
        primary_id_ = -1;
        swipe_up_active_ = false;
    }
}

void InputBackend::OnTouchCancel() noexcept {
    std::scoped_lock lock(mutex_);
    if (long_press_active_) {
        held_mask_ &= ~InputBitMask(InputBit::kCtrl);
        long_press_active_ = false;
    }
    if (lmb_drag_active_) {
        held_mask_ &= ~InputBitMask(InputBit::kMouseLeft);
        lmb_drag_active_ = false;
    }
    primary_down_ = false;
    primary_id_ = -1;
    second_id_ = -1;
    two_finger_seen_ = false;
    two_finger_moved_ = false;
    swipe_consumed_ = false;
    swipe_up_active_ = false;
    drag_start_pending_ = false;
    drag_release_pending_ = false;
    pending_tap_click_ = false;
    hover_frames_at_touch_ = 0;
}

void InputBackend::OnBackPressed() noexcept {
    std::scoped_lock lock(mutex_);
    pending_pulse_mask_ |= InputBitMask(InputBit::kMouseRight) | InputBitMask(InputBit::kEscape);
}

void InputBackend::InjectPulse(InputBit bit) noexcept {
    std::scoped_lock lock(mutex_);
    pending_pulse_mask_ |= InputBitMask(bit);
}

void InputBackend::SetHold(InputBit bit, bool held) noexcept {
    std::scoped_lock lock(mutex_);
    if (held) {
        held_mask_ |= InputBitMask(bit);
    } else {
        held_mask_ &= ~InputBitMask(bit);
    }
}

void InputBackend::BeginFrame(int64_t now_ms) noexcept {
    std::scoped_lock lock(mutex_);
    if (primary_down_ && !moved_beyond_slop_ && !swipe_consumed_ && !two_finger_seen_ &&
        !long_press_active_ && (now_ms - down_time_ms_) >= kLongPressMs) {
        long_press_active_ = true;
        held_mask_ |= InputBitMask(InputBit::kCtrl);
    }

    // Ensure at least kTapHoverSettleFrames VM frames run at the touch cursor position so FVP's
    // quick-bar watcher thread can reveal the bar (G[151]=True) and latch button hover
    // (G[124]=True) before kMouseLeft/kConfirm fires (preventing Settings/Menu taps from advancing
    // dialogue).
    if (pending_tap_click_ && hover_frames_at_touch_ >= kTapHoverSettleFrames) {
        pending_pulse_mask_ |= InputBitMask(InputBit::kMouseLeft);
        pending_tap_click_ = false;
    }
    if ((primary_down_ || pending_tap_click_) && hover_frames_at_touch_ < kTapHoverSettleFrames) {
        ++hover_frames_at_touch_;
    }

    auto apply_fvp_synthetic_bits = [this](uint32_t mask) noexcept {
        // WhiteEternity_FHD.exe 0x44169e..0x4416be:
        //   - LMB (bit 4) | Return (bit 7) -> OR bit 2 (kConfirm, 0x04)
        //   - RMB (bit 5) | Escape (bit 6) -> OR bit 3 (kCancel, 0x08)
        //   - ControlMask(true) clears ONLY bit 1 (kCtrl, ~0x02)
        if ((mask & (InputBitMask(InputBit::kMouseLeft) | InputBitMask(InputBit::kReturn))) != 0U) {
            mask |= InputBitMask(InputBit::kConfirm);
        }
        if ((mask & (InputBitMask(InputBit::kMouseRight) | InputBitMask(InputBit::kEscape))) !=
            0U) {
            mask |= InputBitMask(InputBit::kCancel);
        }
        if (ctrl_masked_) {
            mask &= ~InputBitMask(InputBit::kCtrl);
        }
        return mask;
    };

    const uint32_t effective_state = apply_fvp_synthetic_bits(held_mask_ | pending_pulse_mask_);
    const uint32_t pulse_effective = apply_fvp_synthetic_bits(pending_pulse_mask_);

    frame_down_ = (effective_state & ~prev_state_mask_) | pulse_effective;
    frame_up_ = prev_state_mask_ & ~effective_state;
    frame_state_ = effective_state;
    frame_repeat_ = frame_down_;
    frame_wheel_ = pending_wheel_;

    prev_state_mask_ = effective_state;
    pending_pulse_mask_ = 0;
    pending_wheel_ = 0;
}

void InputBackend::EndFrame() noexcept {
    std::scoped_lock lock(mutex_);
    frame_down_ = 0;
    frame_up_ = 0;
    frame_repeat_ = 0;
    frame_wheel_ = 0;
    if (drag_start_pending_) {
        drag_start_pending_ = false;
        curs_in_ = live_in_;
        curs_x_ = live_vx_;
        curs_y_ = live_vy_;
    } else if (drag_release_pending_) {
        drag_release_pending_ = false;
        held_mask_ &= ~InputBitMask(InputBit::kMouseLeft);
        lmb_drag_active_ = false;
    }
}

bool InputBackend::HasPendingInput() const noexcept {
    std::scoped_lock lock(mutex_);
    return pending_pulse_mask_ != 0 || pending_wheel_ != 0 || held_mask_ != 0 ||
           prev_state_mask_ != 0 || pending_tap_click_ || drag_start_pending_ ||
           drag_release_pending_ ||
           (primary_down_ && hover_frames_at_touch_ < kTapHoverSettleFrames);
}

int32_t InputBackend::NextWakeupMs(int64_t now_ms) const noexcept {
    std::scoped_lock lock(mutex_);
    if (pending_pulse_mask_ != 0 || pending_wheel_ != 0 || held_mask_ != 0 ||
        prev_state_mask_ != 0 || pending_tap_click_ || drag_start_pending_ ||
        drag_release_pending_ ||
        (primary_down_ && hover_frames_at_touch_ < kTapHoverSettleFrames)) {
        return 0;
    }
    if (primary_down_ && !moved_beyond_slop_ && !swipe_consumed_ && !two_finger_seen_ &&
        !long_press_active_ && !lmb_drag_active_) {
        const int64_t remaining = (down_time_ms_ + kLongPressMs) - now_ms;
        return static_cast<int32_t>(std::max<int64_t>(remaining, 1));
    }
    return -1;
}

void InputBackend::InputFlash() {
    std::scoped_lock lock(mutex_);
    pending_pulse_mask_ = 0;
    pending_wheel_ = 0;
    frame_down_ = 0;
    frame_up_ = 0;
    frame_state_ = 0;
    frame_repeat_ = 0;
    frame_wheel_ = 0;
    prev_state_mask_ = 0;
    pending_tap_click_ = false;
}

bool InputBackend::InputGetCursIn() const {
    std::scoped_lock lock(mutex_);
    return curs_in_;
}

int32_t InputBackend::InputGetCursX() const {
    std::scoped_lock lock(mutex_);
    return curs_x_;
}

int32_t InputBackend::InputGetCursY() const {
    std::scoped_lock lock(mutex_);
    return curs_y_;
}

uint32_t InputBackend::InputGetDown() const {
    std::scoped_lock lock(mutex_);
    return frame_down_;
}

uint32_t InputBackend::InputGetUp() const {
    std::scoped_lock lock(mutex_);
    return frame_up_;
}

uint32_t InputBackend::InputGetState() const {
    std::scoped_lock lock(mutex_);
    return frame_state_;
}

uint32_t InputBackend::InputGetRepeat() const {
    std::scoped_lock lock(mutex_);
    return frame_repeat_;
}

int32_t InputBackend::InputGetWheel() const {
    std::scoped_lock lock(mutex_);
    return frame_wheel_;
}

void InputBackend::ControlMask(int32_t mask) {
    std::scoped_lock lock(mutex_);
    ctrl_masked_ = (mask != 0);
}

void InputBackend::ControlPulse() {
    // Frame-level input latching is driven by BeginFrame(); no-op here.
}

}  // namespace we
