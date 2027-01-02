#include "we/render/scene_state.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

#include "we/render/gles_renderer.h"

namespace we {

namespace {

constexpr int kMaxHierarchyDepth = 32;
constexpr char kSceneSnapMagic[4] = {'W', 'E', 'S', 'C'};
constexpr uint32_t kSceneSnapVersion =
    3U;  // v1=legacy anim, v2=v1.0 release, v3=+format_line_pitch

class BinaryWriter {
   public:
    void WriteBytes(const void* data, size_t n) {
        const auto* p = static_cast<const uint8_t*>(data);
        buf_.insert(buf_.end(), p, p + n);
    }
    template <typename T>
    void WritePod(const T& val) {
        WriteBytes(&val, sizeof(T));
    }
    void WriteBool(bool v) { WritePod<uint8_t>(v ? uint8_t{1} : uint8_t{0}); }
    void WriteString(std::string_view s) {
        WritePod<uint32_t>(static_cast<uint32_t>(s.size()));
        if (!s.empty()) {
            WriteBytes(s.data(), s.size());
        }
    }
    void WriteMotion(const MotionChannel& m) {
        WriteBool(m.active);
        WritePod(m.from_a);
        WritePod(m.to_a);
        WritePod(m.from_b);
        WritePod(m.to_b);
        WritePod(m.elapsed_ms);
        WritePod(m.duration_ms);
        WritePod(m.ease);
        WritePod(m.ignore_skip);
    }
    [[nodiscard]] std::vector<uint8_t> Take() && noexcept { return std::move(buf_); }

   private:
    std::vector<uint8_t> buf_;
};

class BinaryReader {
   public:
    explicit BinaryReader(std::span<const uint8_t> data) noexcept : data_(data) {}

    bool ReadBytes(void* dst, size_t n) noexcept {
        if (n > data_.size() - pos_) {
            return false;
        }
        if (n > 0) {
            std::memcpy(dst, data_.data() + pos_, n);
            pos_ += n;
        }
        return true;
    }
    template <typename T>
    bool ReadPod(T& out) noexcept {
        return ReadBytes(&out, sizeof(T));
    }
    bool ReadBool(bool& out) noexcept {
        uint8_t b = 0;
        if (!ReadPod(b)) {
            return false;
        }
        out = (b != 0U);
        return true;
    }
    bool ReadString(std::string& out, size_t max_len = 65536U) {
        uint32_t len = 0;
        if (!ReadPod(len) || len > max_len || len > data_.size() - pos_) {
            return false;
        }
        out.resize(len);
        return ReadBytes(out.data(), len);
    }
    bool ReadMotion(MotionChannel& m) noexcept {
        return ReadBool(m.active) && ReadPod(m.from_a) && ReadPod(m.to_a) && ReadPod(m.from_b) &&
               ReadPod(m.to_b) && ReadPod(m.elapsed_ms) && ReadPod(m.duration_ms) &&
               ReadPod(m.ease) && ReadPod(m.ignore_skip);
    }

   private:
    std::span<const uint8_t> data_;
    size_t pos_ = 0;
};

bool IsPrimitiveNonDefault(const Primitive& p) noexcept {
    return p.kind != PrimKind::kNull || !p.visible || p.hit_enabled || p.motion_paused ||
           p.parent_id != -1 || !p.children.empty() || p.slot_id != -1 || p.x != 0 || p.y != 0 ||
           p.w != 0 || p.h != 0 || p.u != 0 || p.v != 0 || p.ox != 0 || p.oy != 0 || p.z != 0 ||
           p.rot_deg10 != 0 || p.scale_x_1000 != 1000 || p.scale_y_1000 != 1000 || p.alpha != 255 ||
           p.blend != BlendMode::kNormal || p.motion_alpha.active || p.motion_move.active ||
           p.motion_rot.active || p.motion_scale.active || p.motion_z.active || p.anim_active;
}

uint32_t XorShift32(uint32_t& state) noexcept {
    uint32_t x = state;
    x ^= x << 13U;
    x ^= x >> 17U;
    x ^= x << 5U;
    state = x;
    return x;
}

float RandUnit(uint32_t& state) noexcept {
    return static_cast<float>(XorShift32(state) & 0x00FFFFFFU) / 16777216.0F;
}

}  // namespace

ViewportFit ComputeAspectFitViewport(int32_t surface_w, int32_t surface_h, int32_t virtual_w,
                                     int32_t virtual_h) noexcept {
    ViewportFit fit{};
    if (surface_w <= 0 || surface_h <= 0 || virtual_w <= 0 || virtual_h <= 0) {
        return fit;
    }
    const double target_aspect = static_cast<double>(virtual_w) / static_cast<double>(virtual_h);
    const double screen_aspect = static_cast<double>(surface_w) / static_cast<double>(surface_h);
    if (screen_aspect > target_aspect) {
        // Wider screen (e.g. Xiaomi 20:9) -> pillarbox left/right
        fit.height = surface_h;
        fit.width =
            static_cast<int32_t>(std::lround(static_cast<double>(surface_h) * target_aspect));
        fit.x = (surface_w - fit.width) / 2;
        fit.y = 0;
    } else {
        // Taller screen (e.g. 4:3 tablet) -> letterbox top/bottom
        fit.width = surface_w;
        fit.height =
            static_cast<int32_t>(std::lround(static_cast<double>(surface_w) / target_aspect));
        fit.x = 0;
        fit.y = (surface_h - fit.height) / 2;
    }
    return fit;
}

SceneState::SceneState(const LayeredVfs* vfs, size_t image_cache_bytes)
    : vfs_(vfs), image_cache_(image_cache_bytes), prims_(kMaxPrimitives) {
    // Prim 0 is FVP's persistent root scene group.
    prims_[0].kind = PrimKind::kGroup;
    prims_[0].visible = true;
    prims_[0].alpha = 255;
    prims_[0].parent_id = -1;
    palette_[0] = ColorRgba{.r = 255, .g = 255, .b = 255, .a = 255};
    palette_[1] = ColorRgba{.r = 0, .g = 0, .b = 0, .a = 255};
}

void SceneState::SetVideoFrameActive(bool active) noexcept {
    if (video_active_ != active) {
        video_active_ = active;
        dirty_ = true;
    }
}

const Primitive* SceneState::GetPrimitive(int32_t prim_id) const noexcept {
    if (!ValidPrim(prim_id)) {
        return nullptr;
    }
    return &prims_[static_cast<size_t>(prim_id)];
}

const GraphSlot* SceneState::GetGraphSlot(int32_t slot) const noexcept {
    auto it = graphs_.find(slot);
    return it != graphs_.end() ? &it->second : nullptr;
}

const PartsSlot* SceneState::GetPartsSlot(int32_t slot) const noexcept {
    auto it = parts_.find(slot);
    return it != parts_.end() ? &it->second : nullptr;
}

float SceneState::ApplyEase(float t, int32_t ease) noexcept {
    // Verified WhiteEternity_FHD.exe jump table 0x423154 (1..5):
    const float c = std::clamp(t, 0.0F, 1.0F);
    switch (ease) {
        case 2:  // Quad Ease-In (0x422d25)
            return c * c;
        case 3:  // Quad Ease-Out (0x422daf)
            return 1.0F - (1.0F - c) * (1.0F - c);
        case 4:  // Quad Ease-In-Out (0x422e37)
            return (c <= 0.5F) ? (2.0F * c * c) : (1.0F - 2.0F * (1.0F - c) * (1.0F - c));
        case 5:  // Quad Ease-Out-In (0x422f8f)
            return (c <= 0.5F) ? (0.5F - 2.0F * (0.5F - c) * (0.5F - c))
                               : (0.5F + 2.0F * (c - 0.5F) * (c - 0.5F));
        case 1:  // Linear (0x422cb6)
        default:
            return c;
    }
}

bool SceneState::StepChannel(MotionChannel& ch, int32_t dt_ms, bool is_alpha, float& out_a,
                             float& out_b) {
    // Verified WhiteEternity_FHD.exe 0x422840 / 0x422ba0 / 0x427050 / 0x4235d0 / 0x427700:
    // Motions are ALWAYS one-shot; ignore_skip only negates negative Ctrl-skip dt_ms.
    if (!ch.active) {
        return false;
    }
    int32_t step_ms = dt_ms;
    if (ch.ignore_skip != 0 && step_ms < 0) {
        step_ms = -step_ms;
    }
    if (step_ms < 0 || ch.duration_ms <= 0) {
        out_a = ch.to_a;
        out_b = ch.to_b;
        ch.active = false;
        return true;
    }
    ch.elapsed_ms += step_ms;
    if (ch.elapsed_ms >= ch.duration_ms) {
        out_a = ch.to_a;
        out_b = ch.to_b;
        ch.active = false;
        return true;
    }
    const float t = static_cast<float>(ch.elapsed_ms) / static_cast<float>(ch.duration_ms);
    if (is_alpha) {
        // Exe 0x42290c..0x422943: type 0 = linear, type 1 = hold from_a until finish.
        if (ch.ease == 1) {
            out_a = ch.from_a;
            out_b = ch.from_b;
        } else {
            out_a = ch.from_a + (ch.to_a - ch.from_a) * t;
            out_b = ch.from_b + (ch.to_b - ch.from_b) * t;
        }
        return true;
    }
    const float e = ApplyEase(t, ch.ease);
    out_a = ch.from_a + (ch.to_a - ch.from_a) * e;
    out_b = ch.from_b + (ch.to_b - ch.from_b) * e;
    return true;
}

void SceneState::TickAnimations(int32_t dt_ms) {
    bool any_changed = false;

    // 1. Primitive motions
    for (size_t i = 1; i < prims_.size(); ++i) {
        auto& p = prims_[i];
        if (p.motion_paused) {
            continue;
        }
        float a = 0.0F;
        float b = 0.0F;
        if (StepChannel(p.motion_alpha, dt_ms, true, a, b)) {
            p.alpha = std::clamp(static_cast<int32_t>(std::lround(a)), 0, 255);
            any_changed = true;
        }
        if (StepChannel(p.motion_move, dt_ms, false, a, b)) {
            p.x = static_cast<int32_t>(std::lround(a));
            p.y = static_cast<int32_t>(std::lround(b));
            any_changed = true;
        }
        if (StepChannel(p.motion_rot, dt_ms, false, a, b)) {
            p.rot_deg10 = static_cast<int32_t>(std::lround(a));
            any_changed = true;
        }
        if (StepChannel(p.motion_scale, dt_ms, false, a, b)) {
            p.scale_x_1000 = static_cast<int32_t>(std::lround(a));
            p.scale_y_1000 = static_cast<int32_t>(std::lround(b));
            any_changed = true;
        }
        if (StepChannel(p.motion_z, dt_ms, false, a, b)) {
            p.z = static_cast<int32_t>(std::lround(a));
            any_changed = true;
        }
        if (p.anim_active) {
            if (p.anim_frames.empty()) {
                p.anim_active = false;
            } else {
                // Exe 0x4229d0: MotionAnim always runs ignore-skip (negates negative dt_ms).
                const int32_t step_ms = (dt_ms < 0) ? -dt_ms : dt_ms;
                p.anim_elapsed_ms += step_ms;
                const size_t max_hops = p.anim_frames.size() + 1U;
                for (size_t hop = 0; hop < max_hops && p.anim_active; ++hop) {
                    if (p.anim_index >= p.anim_frames.size()) {
                        p.anim_index = 0;
                    }
                    const int32_t dur = std::max(1, p.anim_frames[p.anim_index].duration_ms);
                    if (p.anim_elapsed_ms < dur) {
                        break;
                    }
                    p.anim_elapsed_ms -= dur;
                    if (p.anim_index + 1U < p.anim_frames.size()) {
                        ++p.anim_index;
                        ApplyAnimFrame(p, p.anim_frames[p.anim_index].graph_slot);
                        any_changed = true;
                    } else if (p.anim_loop) {
                        p.anim_index = 0;
                        ApplyAnimFrame(p, p.anim_frames[0].graph_slot);
                        any_changed = true;
                        if (p.anim_frames.size() == 1U) {
                            p.anim_elapsed_ms %= dur;
                            break;
                        }
                    } else {
                        ApplyAnimFrame(p, p.anim_frames.back().graph_slot);
                        p.anim_active = false;
                        any_changed = true;
                        break;
                    }
                }
            }
        }
    }

    // 2. Parts frame crossfade motions
    for (auto& [slot_id, ps] : parts_) {
        if (!ps.motion_active || ps.motion_paused) {
            continue;
        }
        if (dt_ms < 0 || ps.motion_duration_ms <= 0) {
            ps.motion_active = false;
            ps.prev_image.reset();
        } else {
            ps.motion_elapsed_ms += dt_ms;
            if (ps.motion_elapsed_ms >= ps.motion_duration_ms) {
                ps.motion_active = false;
                ps.prev_image.reset();
            }
        }
        any_changed = true;
    }

    // 3. Virtual 3D Camera motion
    if (camera_.motion_active && !camera_.motion_paused) {
        if (dt_ms < 0 || camera_.duration_ms <= 0) {
            camera_.x = camera_.to_x;
            camera_.y = camera_.to_y;
            camera_.z = camera_.to_z;
            camera_.motion_active = false;
        } else {
            camera_.elapsed_ms += dt_ms;
            float t =
                static_cast<float>(camera_.elapsed_ms) / static_cast<float>(camera_.duration_ms);
            if (t >= 1.0F) {
                t = 1.0F;
                camera_.motion_active = false;
            }
            const float e = ApplyEase(t, camera_.ease);
            camera_.x = camera_.from_x + (camera_.to_x - camera_.from_x) * e;
            camera_.y = camera_.from_y + (camera_.to_y - camera_.from_y) * e;
            camera_.z = camera_.from_z + (camera_.to_z - camera_.from_z) * e;
        }
        any_changed = true;
    }

    // 4. Dissolve transition (Exe 0x436fc0: mode 3 holds at mode 1; modes 2/4/5/6 end at mode 0)
    if (dissolve_.mode >= 2) {
        if (dt_ms < 0 || dissolve_.params.duration_ms <= 0 ||
            dissolve_.elapsed_ms + dt_ms >= dissolve_.params.duration_ms) {
            dissolve_.progress = 1.0F;
            dissolve_.mode = (dissolve_.mode == 3) ? 1 : 0;
            dissolve_.active = false;
            dissolve_.snapshot_pending = false;
            dissolve_.mask_image.reset();
        } else {
            dissolve_.elapsed_ms += dt_ms;
            dissolve_.progress = std::clamp(static_cast<float>(dissolve_.elapsed_ms) /
                                                static_cast<float>(dissolve_.params.duration_ms),
                                            0.0F, 1.0F);
        }
        any_changed = true;
    }

    // 5. Snow particle layers
    const float dt_sec = (dt_ms > 0) ? (static_cast<float>(dt_ms) / 1000.0F) : 0.0F;
    for (auto& layer : snow_) {
        if (!layer.active) {
            continue;
        }
        if (layer.fade_duration_ms > 0) {
            layer.fade_elapsed_ms += std::max(0, dt_ms);
            const float f = std::clamp(static_cast<float>(layer.fade_elapsed_ms) /
                                           static_cast<float>(layer.fade_duration_ms),
                                       0.0F, 1.0F);
            layer.layer_alpha = layer.stopping ? (1.0F - f) : f;
            if (f >= 1.0F && layer.stopping) {
                layer.active = false;
                layer.stopping = false;
                layer.layer_alpha = 0.0F;
                any_changed = true;
                continue;
            }
        } else {
            layer.layer_alpha = layer.stopping ? 0.0F : 1.0F;
            if (layer.stopping) {
                layer.active = false;
                layer.stopping = false;
                any_changed = true;
                continue;
            }
        }
        layer.time_sec += dt_sec;
        for (auto& pt : layer.particles) {
            const float sway = std::sin(layer.time_sec * pt.sway_freq + pt.phase) * pt.sway_amp;
            pt.x += (pt.vx + sway) * dt_sec;
            pt.y += pt.vy * dt_sec;
            if (pt.y > static_cast<float>(kVirtualHeight) + pt.size) {
                pt.y = -pt.size;
            }
            if (pt.x < -pt.size) {
                pt.x = static_cast<float>(kVirtualWidth) + pt.size;
            } else if (pt.x > static_cast<float>(kVirtualWidth) + pt.size) {
                pt.x = -pt.size;
            }
        }
        any_changed = true;
    }

    // 6. Text typewriter reveal
    if (text_.Tick(dt_ms)) {
        any_changed = true;
    }

    if (any_changed) {
        dirty_ = true;
    }
}

bool SceneState::HasActiveAnimations() const {
    if (video_active_ || dissolve_.mode >= 2 || (camera_.motion_active && !camera_.motion_paused)) {
        return true;
    }
    if (text_.HasActiveReveals()) {
        return true;
    }
    for (const auto& layer : snow_) {
        if (layer.active) {
            return true;
        }
    }
    for (const auto& [slot_id, ps] : parts_) {
        if (ps.motion_active && !ps.motion_paused) {
            return true;
        }
    }
    for (size_t i = 1; i < prims_.size(); ++i) {
        const auto& p = prims_[i];
        if (p.motion_paused) {
            continue;
        }
        if (p.motion_alpha.active || p.motion_move.active || p.motion_rot.active ||
            p.motion_scale.active || p.motion_z.active ||
            (p.anim_active && p.visible && p.parent_id >= 0)) {
            return true;
        }
    }
    return false;
}

void SceneState::ColorSet(int32_t color_id, ColorRgba color) {
    palette_[color_id] = color;
    text_.SetPaletteColor(color_id, color);
    dirty_ = true;
}

void SceneState::SetDeferImageDecode(bool defer) {
    if (defer_decode_ == defer) {
        return;
    }
    defer_decode_ = defer;
    text_.SetDeferLayout(defer);
    if (!defer_decode_) {
        MaterializeDeferredResources();
    }
}

void SceneState::MaterializeSubtree(int32_t prim_id, int depth) {
    if (depth >= kMaxHierarchyDepth || !ValidPrim(prim_id) || vfs_ == nullptr) {
        return;
    }
    const auto& p = prims_[static_cast<size_t>(prim_id)];
    if (p.kind == PrimKind::kNull || !p.visible) {
        return;
    }
    if (p.kind == PrimKind::kSprite && p.slot_id >= 0) {
        if (auto it = graphs_.find(p.slot_id);
            it != graphs_.end() && !it->second.image && !it->second.canonical_key.empty()) {
            it->second.image = image_cache_.GetOrDecode(*vfs_, it->second.canonical_key, 0);
        }
        for (auto& [pslot_id, ps] : parts_) {
            if (ps.target_graph_slot == p.slot_id && !ps.canonical_key.empty()) {
                if (!ps.current_image) {
                    ps.current_image = image_cache_.GetOrDecode(
                        *vfs_, ps.canonical_key, static_cast<uint16_t>(ps.current_frame));
                }
                if (ps.motion_active && !ps.prev_image) {
                    ps.prev_image = image_cache_.GetOrDecode(*vfs_, ps.canonical_key,
                                                             static_cast<uint16_t>(ps.prev_frame));
                }
            }
        }
    } else if (p.kind == PrimKind::kParts) {
        if (auto it = parts_.find(p.slot_id);
            it != parts_.end() && !it->second.canonical_key.empty()) {
            if (!it->second.current_image) {
                it->second.current_image =
                    image_cache_.GetOrDecode(*vfs_, it->second.canonical_key,
                                             static_cast<uint16_t>(it->second.current_frame));
            }
            if (it->second.motion_active && !it->second.prev_image) {
                it->second.prev_image = image_cache_.GetOrDecode(
                    *vfs_, it->second.canonical_key, static_cast<uint16_t>(it->second.prev_frame));
            }
        }
    } else if (p.kind == PrimKind::kSnow) {
        const uint32_t sidx = (p.slot_id >= 0 && std::cmp_less(p.slot_id, kMaxSnowLayers))
                                  ? static_cast<uint32_t>(p.slot_id)
                                  : 0U;
        const auto& layer = snow_[sidx];
        const int32_t gslot = (layer.params.p3 > 0) ? layer.params.p3 : layer.params.graph_slot;
        if (auto it = graphs_.find(gslot);
            it != graphs_.end() && !it->second.image && !it->second.canonical_key.empty()) {
            it->second.image = image_cache_.GetOrDecode(*vfs_, it->second.canonical_key, 0);
        }
    }
    for (int32_t child_id : p.children) {
        MaterializeSubtree(child_id, depth + 1);
    }
}

void SceneState::MaterializeDeferredResources() {
    if (vfs_ == nullptr) {
        return;
    }
    for (int32_t child_id : prims_[0].children) {
        MaterializeSubtree(child_id, 0);
    }
    if ((dissolve_.mode == 4 || dissolve_.mode == 5) && !dissolve_.mask_image &&
        !dissolve_.params.mask_path_cp932.empty()) {
        dissolve_.mask_image = image_cache_.GetOrDecode(*vfs_, dissolve_.params.mask_path_cp932, 0);
    }
}

void SceneState::GraphLoad(int32_t slot, std::string_view raw_cp932_path) {
    if (raw_cp932_path.empty()) {
        graphs_.erase(slot);
        dirty_ = true;
        return;
    }
    auto& gs = graphs_[slot];
    gs.canonical_key = Cp932CaseFold(raw_cp932_path);
    gs.r = 100;
    gs.g = 100;
    gs.b = 100;
    if (defer_decode_) {
        gs.image.reset();
    } else {
        gs.image = (vfs_ != nullptr) ? image_cache_.GetOrDecode(*vfs_, raw_cp932_path, 0) : nullptr;
    }
    dirty_ = true;
}

void SceneState::GraphLoadRgba(int32_t slot, int32_t width, int32_t height,
                               std::span<const uint8_t> rgba) {
    if (width <= 0 || height <= 0) {
        graphs_.erase(slot);
        dirty_ = true;
        return;
    }
    const size_t expected = static_cast<size_t>(width) * static_cast<size_t>(height) * 4U;
    if (rgba.size() < expected) {
        graphs_.erase(slot);
        dirty_ = true;
        return;
    }
    auto img = std::make_shared<DecodedImage>();
    img->width = static_cast<uint32_t>(width);
    img->height = static_cast<uint32_t>(height);
    img->offset_x = 0;
    img->offset_y = 0;
    img->frame_index = 0;
    img->nvsg_type = static_cast<uint8_t>(NvsgType::kBgra32);
    img->format = PixelFormat::kRgba8;
    img->pixels.assign(rgba.begin(), rgba.begin() + static_cast<ptrdiff_t>(expected));

    auto& gs = graphs_[slot];
    gs.canonical_key = "__thumb_" + std::to_string(slot) + "_" + std::to_string(++thumb_gen_);
    gs.r = 100;
    gs.g = 100;
    gs.b = 100;
    gs.image = std::move(img);
    dirty_ = true;
}

void SceneState::GraphRgb(int32_t slot, int32_t r, int32_t g, int32_t b) {
    auto& gs = graphs_[slot];
    gs.r = std::clamp(r, 0, 200);
    gs.g = std::clamp(g, 0, 200);
    gs.b = std::clamp(b, 0, 200);
    dirty_ = true;
}

void SceneState::PartsLoad(int32_t slot, std::string_view raw_cp932_path) {
    if (raw_cp932_path.empty()) {
        parts_.erase(slot);
        dirty_ = true;
        return;
    }
    auto& ps = parts_[slot];
    ps.canonical_key = Cp932CaseFold(raw_cp932_path);
    ps.current_frame = 0;
    ps.prev_frame = 0;
    ps.r = 100;
    ps.g = 100;
    ps.b = 100;
    ps.motion_active = false;
    ps.motion_paused = false;
    ps.prev_image.reset();
    if (defer_decode_) {
        ps.current_image.reset();
    } else {
        ps.current_image =
            (vfs_ != nullptr) ? image_cache_.GetOrDecode(*vfs_, raw_cp932_path, 0) : nullptr;
    }
    dirty_ = true;
}

void SceneState::PartsAssign(int32_t parts_slot, int32_t graph_slot) {
    // Verified WhiteEternity_FHD.exe 0x43b320 & 0x429700..0x429780: binds parts_slot (0..63) to
    // composite ON TOP of graphs_[graph_slot] without touching prims_[parts_slot] or overwriting
    // the base body image in graphs_[graph_slot].
    auto& ps = parts_[parts_slot];
    ps.target_graph_slot = graph_slot;
    dirty_ = true;
}

void SceneState::PartsSelect(int32_t parts_slot, int32_t frame_idx) {
    auto it = parts_.find(parts_slot);
    if (it == parts_.end()) {
        return;
    }
    auto& ps = it->second;
    const int32_t clamped_frame = std::max(0, frame_idx);
    ps.current_frame = clamped_frame;
    ps.motion_active = false;
    ps.prev_image.reset();
    if (defer_decode_) {
        ps.current_image.reset();
    } else if (vfs_ != nullptr && !ps.canonical_key.empty()) {
        if (auto decoded = image_cache_.GetOrDecode(*vfs_, ps.canonical_key,
                                                    static_cast<uint16_t>(clamped_frame))) {
            ps.current_image = std::move(decoded);
        }
    }
    dirty_ = true;
}

void SceneState::PartsRgb(int32_t parts_slot, int32_t r, int32_t g, int32_t b) {
    auto& ps = parts_[parts_slot];
    ps.r = std::clamp(r, 0, 200);
    ps.g = std::clamp(g, 0, 200);
    ps.b = std::clamp(b, 0, 200);
    dirty_ = true;
}

void SceneState::PartsMotion(int32_t parts_slot, int32_t frame_idx, int32_t fade_ms) {
    auto it = parts_.find(parts_slot);
    if (it == parts_.end()) {
        return;
    }
    auto& ps = it->second;
    const int32_t clamped_frame = std::max(0, frame_idx);
    if (clamped_frame == ps.current_frame && !ps.motion_active && ps.current_image) {
        return;
    }
    std::shared_ptr<const DecodedImage> decoded;
    if (!defer_decode_ && vfs_ != nullptr && !ps.canonical_key.empty()) {
        decoded =
            image_cache_.GetOrDecode(*vfs_, ps.canonical_key, static_cast<uint16_t>(clamped_frame));
        if (!decoded) {
            return;
        }
    }
    ps.prev_frame = ps.current_frame;
    ps.prev_image = ps.current_image;
    ps.current_frame = clamped_frame;
    if (defer_decode_) {
        ps.current_image.reset();
    } else if (decoded) {
        ps.current_image = std::move(decoded);
    }
    if (fade_ms > 0 && (ps.prev_image || defer_decode_)) {
        ps.motion_active = true;
        ps.motion_paused = false;
        ps.motion_elapsed_ms = 0;
        ps.motion_duration_ms = fade_ms;
    } else {
        ps.motion_active = false;
        ps.prev_image.reset();
    }
    dirty_ = true;
}

void SceneState::PartsMotionPause(int32_t parts_slot, bool pause) {
    if (auto it = parts_.find(parts_slot); it != parts_.end()) {
        it->second.motion_paused = pause;
    }
}

void SceneState::PartsMotionStop(int32_t parts_slot) {
    if (auto it = parts_.find(parts_slot); it != parts_.end()) {
        it->second.motion_active = false;
        it->second.prev_image.reset();
        dirty_ = true;
    }
}

bool SceneState::PartsMotionTest(int32_t parts_slot) const {
    auto it = parts_.find(parts_slot);
    return it != parts_.end() && it->second.motion_active;
}

void SceneState::ApplyAnimFrame(Primitive& target, int32_t src_prim_id) noexcept {
    // Verified in WhiteEternity.hcb 0x09d80d..0x09d8d4 & 0x09e4d7..0x09e5d1 (ALBUM / CG MODE
    // animated buttons) and 0x08ad9f..0x08cb94: MotionAnim arg1 is a template source prim_id whose
    // (slot_id, u, v, w, h) define the animation frame on a shared sprite sheet! Fall back to raw
    // graph_slot only when prims_[src_prim_id] is not an initialized sprite primitive.
    if (ValidPrim(src_prim_id)) {
        const auto& src = prims_[static_cast<size_t>(src_prim_id)];
        if (src.kind == PrimKind::kSprite) {
            target.kind = PrimKind::kSprite;
            target.slot_id = src.slot_id;
            target.u = src.u;
            target.v = src.v;
            target.w = src.w;
            target.h = src.h;
            return;
        }
    }
    target.slot_id = src_prim_id;
}

void SceneState::DetachFromParent(int32_t prim_id) {
    auto& p = prims_[static_cast<size_t>(prim_id)];
    if (ValidNode(p.parent_id)) {
        auto& siblings = prims_[static_cast<size_t>(p.parent_id)].children;
        std::erase(siblings, prim_id);
    }
    p.parent_id = -1;
}

bool SceneState::IsAncestor(int32_t candidate_ancestor, int32_t node_id) const noexcept {
    int32_t cur = node_id;
    for (int depth = 0; depth < kMaxHierarchyDepth && ValidNode(cur); ++depth) {
        if (cur == candidate_ancestor) {
            return true;
        }
        cur = prims_[static_cast<size_t>(cur)].parent_id;
    }
    return false;
}

void SceneState::PrimSetNull(int32_t prim_id) {
    if (!ValidNode(prim_id)) {
        return;
    }
    if (prim_id == 0) {
        // Root group 0 is immutable in FVP (WhiteEternity.hcb 0x040d47 / AstralAirFinale.hcb
        // 0x059fd1 calls PrimSetNull(0) immediately after PrimGroupIn(292, 0) for OP movie_01.mp4);
        // NEVER detach root's children so prim 292 & exit dialogs remain attached!
        prims_[0].kind = PrimKind::kGroup;
        prims_[0].visible = true;
        prims_[0].alpha = 255;
        prims_[0].parent_id = -1;
        dirty_ = true;
        return;
    }
    DetachFromParent(prim_id);
    auto& p = prims_[static_cast<size_t>(prim_id)];
    for (int32_t child : p.children) {
        if (ValidPrim(child)) {
            prims_[static_cast<size_t>(child)].parent_id = -1;
        }
    }
    p = Primitive{};
    dirty_ = true;
}

void SceneState::PrimSetDraw(int32_t prim_id, bool visible) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    prims_[static_cast<size_t>(prim_id)].visible = visible;
    dirty_ = true;
}

void SceneState::PrimSetAlpha(int32_t prim_id, int32_t alpha) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    prims_[static_cast<size_t>(prim_id)].alpha = std::clamp(alpha, 0, 255);
    dirty_ = true;
}

void SceneState::PrimSetBlend(int32_t prim_id, BlendMode mode) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    prims_[static_cast<size_t>(prim_id)].blend = mode;
    dirty_ = true;
}

void SceneState::PrimSetXY(int32_t prim_id, int32_t x, int32_t y) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    if (x != kMotionKeepCurrent) {
        p.x = x;
    }
    if (y != kMotionKeepCurrent) {
        p.y = y;
    }
    dirty_ = true;
}

void SceneState::PrimSetWH(int32_t prim_id, int32_t w, int32_t h) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    if (w != kMotionKeepCurrent) {
        p.w = w;
    }
    if (h != kMotionKeepCurrent) {
        p.h = h;
    }
    dirty_ = true;
}

void SceneState::PrimSetUV(int32_t prim_id, int32_t u, int32_t v) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    if (u != kMotionKeepCurrent) {
        p.u = u;
    }
    if (v != kMotionKeepCurrent) {
        p.v = v;
    }
    dirty_ = true;
}

void SceneState::PrimSetOP(int32_t prim_id, int32_t ox, int32_t oy) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    if (ox != kMotionKeepCurrent) {
        p.ox = ox;
    }
    if (oy != kMotionKeepCurrent) {
        p.oy = oy;
    }
    dirty_ = true;
}

void SceneState::PrimSetZ(int32_t prim_id, int32_t z) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    if (z != kMotionKeepCurrent) {
        prims_[static_cast<size_t>(prim_id)].z = z;
    }
    dirty_ = true;
}

void SceneState::PrimSetRS(int32_t prim_id, int32_t rot_deg10, int32_t scale_1000) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    if (rot_deg10 != kMotionKeepCurrent) {
        p.rot_deg10 = rot_deg10;
    }
    if (scale_1000 != kMotionKeepCurrent) {
        p.scale_x_1000 = scale_1000;
        p.scale_y_1000 = scale_1000;
    }
    dirty_ = true;
}

void SceneState::PrimSetRS2(int32_t prim_id, int32_t rot_deg10, int32_t sx_1000, int32_t sy_1000) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    if (rot_deg10 != kMotionKeepCurrent) {
        p.rot_deg10 = rot_deg10;
    }
    if (sx_1000 != kMotionKeepCurrent) {
        p.scale_x_1000 = sx_1000;
    }
    if (sy_1000 != kMotionKeepCurrent) {
        p.scale_y_1000 = sy_1000;
    }
    dirty_ = true;
}

void SceneState::PrimSetSprt(int32_t prim_id, int32_t graph_slot, int32_t x, int32_t y) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    p.kind = PrimKind::kSprite;
    p.slot_id = graph_slot;
    p.x = x;
    p.y = y;
    p.u = 0;
    p.v = 0;
    p.w = 0;
    p.h = 0;
    p.visible = true;
    dirty_ = true;
}

void SceneState::PrimSetText(int32_t prim_id, int32_t text_slot, int32_t x, int32_t y) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    p.kind = PrimKind::kText;
    p.slot_id = text_slot;
    p.x = x;
    p.y = y;
    p.u = 0;
    p.v = 0;
    p.w = 0;
    p.h = 0;
    p.visible = true;
    dirty_ = true;
}

void SceneState::PrimSetTile(int32_t prim_id, int32_t color_id, int32_t x, int32_t y, int32_t w,
                             int32_t h) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    p.kind = PrimKind::kTile;
    p.slot_id = color_id;
    p.x = x;
    p.y = y;
    p.w = w;
    p.h = h;
    p.visible = true;
    dirty_ = true;
}

void SceneState::PrimSetSnow(int32_t prim_id, int32_t snow_id, int32_t x, int32_t y) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    p.kind = PrimKind::kSnow;
    p.slot_id = snow_id;
    p.x = x;
    p.y = y;
    p.visible = true;
    dirty_ = true;
}

void SceneState::PrimGroupIn(int32_t prim_id, int32_t parent_id) {
    if (!ValidPrim(prim_id) || !ValidNode(parent_id) || prim_id == parent_id) {
        return;
    }
    if (IsAncestor(prim_id, parent_id)) {
        return;  // Prevent hierarchy cycles.
    }
    DetachFromParent(prim_id);
    auto& parent = prims_[static_cast<size_t>(parent_id)];
    if (parent.kind == PrimKind::kNull) {
        parent.kind = PrimKind::kGroup;
    }
    parent.children.push_back(prim_id);
    prims_[static_cast<size_t>(prim_id)].parent_id = parent_id;
    dirty_ = true;
}

void SceneState::PrimGroupOut(int32_t prim_id) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    DetachFromParent(prim_id);
    dirty_ = true;
}

void SceneState::PrimExitGroup(int32_t prim_id) {
    // Verified WhiteEternity.hcb 0x089935 / 0x041536 & AstralAirFinale.hcb 0x0a4715 / 0x05a7c8:
    // Registers the top-most exit/confirm modal group (e.g. 796 menu_exit_mes, 797 menu_byebye)
    // onto root 0 without clearing its children!
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    if (p.kind == PrimKind::kNull) {
        p.kind = PrimKind::kGroup;
    }
    p.visible = true;
    PrimGroupIn(prim_id, 0);
}

void SceneState::PrimGroupMove(int32_t prim_id, int32_t target_parent_id) {
    PrimGroupIn(prim_id, target_parent_id);
}

bool SceneState::HitTestSubtree(int32_t prim_id, bool ignore_self_draw, float parent_x,
                                float parent_y, int32_t curs_x, int32_t curs_y,
                                int depth) const noexcept {
    if (depth >= kMaxHierarchyDepth || !ValidPrim(prim_id)) {
        return false;
    }
    const auto& p = prims_[static_cast<size_t>(prim_id)];
    if (p.kind == PrimKind::kNull || (!ignore_self_draw && !p.visible)) {
        return false;
    }

    const float sx_raw = static_cast<float>(p.scale_x_1000) / 1000.0F;
    const float sy_raw = static_cast<float>(p.scale_y_1000) / 1000.0F;
    float z_scale = 1.0F;
    if (p.z > 0) {
        const float z_depth = static_cast<float>(p.z) - camera_.z;
        z_scale = (z_depth > 50.0F) ? (1000.0F / z_depth) : 1.0F;
    }

    const float world_x = parent_x + static_cast<float>(p.x);
    const float world_y = parent_y + static_cast<float>(p.y);

    if (p.kind != PrimKind::kGroup && p.kind != PrimKind::kSnow) {
        float base_x = world_x;
        float base_y = world_y;
        auto ox = static_cast<float>(p.ox);
        auto oy = static_cast<float>(p.oy);
        float w = 0.0F;
        float h = 0.0F;

        if (p.kind == PrimKind::kSprite) {
            if (p.slot_id == kMovieSpriteSlot) {
                w = p.w > 0 ? static_cast<float>(p.w) : static_cast<float>(kVirtualWidth);
                h = p.h > 0 ? static_cast<float>(p.h) : static_cast<float>(kVirtualHeight);
            } else if (const GraphSlot* gs = GetGraphSlot(p.slot_id)) {
                uint32_t gw = 0;
                uint32_t gh = 0;
                uint16_t gox = 0;
                uint16_t goy = 0;
                if (gs->image && !gs->image->Empty()) {
                    gw = gs->image->width;
                    gh = gs->image->height;
                    gox = gs->image->offset_x;
                    goy = gs->image->offset_y;
                } else if (vfs_ != nullptr && !gs->canonical_key.empty()) {
                    if (auto meta = vfs_->Open(gs->canonical_key)) {
                        gw = meta->entry.width;
                        gh = meta->entry.height;
                        gox = meta->entry.offset_x;
                        goy = meta->entry.offset_y;
                    }
                }
                if (gw > 0U && gh > 0U) {
                    const auto img_ox = static_cast<float>(gox);
                    const auto img_oy = static_cast<float>(goy);
                    base_x += img_ox;
                    base_y += img_oy;
                    if (p.z > 0 || p.ox != 0 || p.oy != 0) {
                        ox -= img_ox;
                        oy -= img_oy;
                    }
                    w = p.w > 0 ? static_cast<float>(p.w) : static_cast<float>(gw);
                    h = p.h > 0 ? static_cast<float>(p.h) : static_cast<float>(gh);
                }
            }
        } else if (p.kind == PrimKind::kParts) {
            if (const PartsSlot* ps = GetPartsSlot(p.slot_id)) {
                if (ps->current_image && !ps->current_image->Empty()) {
                    const auto img_ox = static_cast<float>(ps->current_image->offset_x);
                    const auto img_oy = static_cast<float>(ps->current_image->offset_y);
                    base_x += img_ox;
                    base_y += img_oy;
                    if (p.z > 0 || p.ox != 0 || p.oy != 0) {
                        ox -= img_ox;
                        oy -= img_oy;
                    }
                    w = p.w > 0 ? static_cast<float>(p.w)
                                : static_cast<float>(ps->current_image->width);
                    h = p.h > 0 ? static_cast<float>(p.h)
                                : static_cast<float>(ps->current_image->height);
                }
            }
        } else if (p.kind == PrimKind::kTile) {
            w = static_cast<float>(p.w);
            h = static_cast<float>(p.h);
        } else if (p.kind == PrimKind::kText) {
            if (const TextBuffer* tb = text_.GetBuffer(p.slot_id)) {
                w = p.w > 0 ? static_cast<float>(p.w) : static_cast<float>(tb->width);
                h = p.h > 0 ? static_cast<float>(p.h) : static_cast<float>(tb->height);
            }
        }

        if (p.z > 0) {
            base_x = 960.0F + (world_x * sx_raw - camera_.x) * z_scale - ox;
            base_y = 540.0F + (world_y * sy_raw - camera_.y) * z_scale - oy;
        }

        const float scale_x = sx_raw * z_scale;
        const float scale_y = sy_raw * z_scale;
        if (w > 0.0F && h > 0.0F && std::abs(scale_x) >= 1e-4F && std::abs(scale_y) >= 1e-4F) {
            float dx = static_cast<float>(curs_x) - (base_x + ox);
            float dy = static_cast<float>(curs_y) - (base_y + oy);
            if (p.rot_deg10 != 0) {
                const float rad = -(static_cast<float>(p.rot_deg10) / 10.0F) *
                                  (std::numbers::pi_v<float> / 180.0F);
                const float c = std::cos(rad);
                const float s = std::sin(rad);
                const float rx = dx * c - dy * s;
                const float ry = dx * s + dy * c;
                dx = rx;
                dy = ry;
            }
            const float local_x = (dx / scale_x) + ox;
            const float local_y = (dy / scale_y) + oy;
            if (local_x >= 0.0F && local_x < w && local_y >= 0.0F && local_y < h) {
                return true;
            }
        }
    }

    for (int32_t child_id : p.children) {
        if (HitTestSubtree(child_id, false, world_x, world_y, curs_x, curs_y, depth + 1)) {
            return true;
        }
    }
    return false;
}

bool SceneState::PrimHit(int32_t prim_id, bool ignore_self_draw, int32_t curs_x,
                         int32_t curs_y) const {
    if (!ValidPrim(prim_id) || curs_x < 0 || curs_y < 0) {
        return false;
    }

    // Verify prim is attached to root 0 and every ancestor up to root 0 is visible; accumulate
    // parent offset. (If ignore_self_draw is true, prim_id's own visible flag is skipped per
    // WhiteEternity_FHD.exe 0x43b8e7.)
    float parent_x = 0.0F;
    float parent_y = 0.0F;
    bool reached_root = false;
    int32_t cur = prims_[static_cast<size_t>(prim_id)].parent_id;
    for (int depth = 0; depth < kMaxHierarchyDepth && ValidNode(cur); ++depth) {
        const auto& node = prims_[static_cast<size_t>(cur)];
        if (!node.visible) {
            return false;
        }
        parent_x += static_cast<float>(node.x);
        parent_y += static_cast<float>(node.y);
        if (cur == 0) {
            reached_root = true;
            break;
        }
        cur = node.parent_id;
    }
    if (!reached_root) {
        return false;
    }

    return HitTestSubtree(prim_id, ignore_self_draw, parent_x, parent_y, curs_x, curs_y, 0);
}

void SceneState::MotionAlpha(int32_t prim_id, int32_t from_a, int32_t to_a, int32_t dur_ms,
                             int32_t ease, int32_t ignore_skip) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    const int32_t start_a = (from_a == kMotionKeepCurrent) ? p.alpha : from_a;
    const int32_t end_a = (to_a == kMotionKeepCurrent) ? p.alpha : to_a;
    p.alpha = std::clamp(start_a, 0, 255);
    p.motion_alpha = MotionChannel{.active = true,
                                   .from_a = static_cast<float>(start_a),
                                   .to_a = static_cast<float>(end_a),
                                   .from_b = 0.0F,
                                   .to_b = 0.0F,
                                   .elapsed_ms = 0,
                                   .duration_ms = dur_ms,
                                   .ease = ease,
                                   .ignore_skip = ignore_skip};
    if (dur_ms <= 0) {
        p.alpha = std::clamp(end_a, 0, 255);
        p.motion_alpha.active = false;
    }
    dirty_ = true;
}

void SceneState::MotionAlphaStop(int32_t prim_id) {
    if (ValidPrim(prim_id)) {
        prims_[static_cast<size_t>(prim_id)].motion_alpha.active = false;
    }
}

bool SceneState::MotionAlphaTest(int32_t prim_id) const {
    return ValidPrim(prim_id) && prims_[static_cast<size_t>(prim_id)].motion_alpha.active;
}

void SceneState::MotionAnim(int32_t prim_id, int32_t graph_slot, int32_t dur_ms, int32_t mode) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    // Exe 0x43aa10 / 0x42d4e0: mode 0/1 = start looping queue, mode 2 = start play-once queue,
    // Null (kMotionKeepCurrent) or other = append frame to active queue.
    if (mode == 0 || mode == 1 || mode == 2) {
        p.anim_frames.clear();
        p.anim_frames.push_back(AnimFrame{.graph_slot = graph_slot, .duration_ms = dur_ms});
        p.anim_loop = (mode != 2);
        p.anim_index = 0;
        p.anim_elapsed_ms = 0;
        p.anim_active = true;
        ApplyAnimFrame(p, graph_slot);
    } else {
        p.anim_frames.push_back(AnimFrame{.graph_slot = graph_slot, .duration_ms = dur_ms});
        if (!p.anim_active && p.anim_frames.size() == 1U) {
            p.anim_index = 0;
            p.anim_elapsed_ms = 0;
            p.anim_active = true;
            ApplyAnimFrame(p, graph_slot);
        }
    }
    dirty_ = true;
}

void SceneState::MotionAnimStop(int32_t prim_id) {
    if (ValidPrim(prim_id)) {
        auto& p = prims_[static_cast<size_t>(prim_id)];
        p.anim_active = false;
        p.anim_frames.clear();
        p.anim_index = 0;
        p.anim_elapsed_ms = 0;
    }
}

bool SceneState::MotionAnimTest(int32_t prim_id) const {
    return ValidPrim(prim_id) && prims_[static_cast<size_t>(prim_id)].anim_active;
}

void SceneState::MotionMove(int32_t prim_id, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                            int32_t dur_ms, int32_t ease, int32_t ignore_skip) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    const int32_t sx = (x0 == kMotionKeepCurrent) ? p.x : x0;
    const int32_t sy = (y0 == kMotionKeepCurrent) ? p.y : y0;
    const int32_t ex = (x1 == kMotionKeepCurrent) ? p.x : x1;
    const int32_t ey = (y1 == kMotionKeepCurrent) ? p.y : y1;
    p.x = sx;
    p.y = sy;
    p.motion_move = MotionChannel{.active = true,
                                  .from_a = static_cast<float>(sx),
                                  .to_a = static_cast<float>(ex),
                                  .from_b = static_cast<float>(sy),
                                  .to_b = static_cast<float>(ey),
                                  .elapsed_ms = 0,
                                  .duration_ms = dur_ms,
                                  .ease = ease,
                                  .ignore_skip = ignore_skip};
    if (dur_ms <= 0) {
        p.x = ex;
        p.y = ey;
        p.motion_move.active = false;
    }
    dirty_ = true;
}

void SceneState::MotionMoveStop(int32_t prim_id) {
    if (ValidPrim(prim_id)) {
        prims_[static_cast<size_t>(prim_id)].motion_move.active = false;
    }
}

bool SceneState::MotionMoveTest(int32_t prim_id) const {
    return ValidPrim(prim_id) && prims_[static_cast<size_t>(prim_id)].motion_move.active;
}

void SceneState::MotionMoveR(int32_t prim_id, int32_t from_r, int32_t to_r, int32_t dur_ms,
                             int32_t ease, int32_t ignore_skip) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    const int32_t sr = (from_r == kMotionKeepCurrent) ? p.rot_deg10 : from_r;
    const int32_t er = (to_r == kMotionKeepCurrent) ? p.rot_deg10 : to_r;
    p.rot_deg10 = sr;
    p.motion_rot = MotionChannel{.active = true,
                                 .from_a = static_cast<float>(sr),
                                 .to_a = static_cast<float>(er),
                                 .from_b = 0.0F,
                                 .to_b = 0.0F,
                                 .elapsed_ms = 0,
                                 .duration_ms = dur_ms,
                                 .ease = ease,
                                 .ignore_skip = ignore_skip};
    if (dur_ms <= 0) {
        p.rot_deg10 = er;
        p.motion_rot.active = false;
    }
    dirty_ = true;
}

void SceneState::MotionMoveRStop(int32_t prim_id) {
    if (ValidPrim(prim_id)) {
        prims_[static_cast<size_t>(prim_id)].motion_rot.active = false;
    }
}

bool SceneState::MotionMoveRTest(int32_t prim_id) const {
    return ValidPrim(prim_id) && prims_[static_cast<size_t>(prim_id)].motion_rot.active;
}

void SceneState::MotionMoveS2(int32_t prim_id, int32_t from_sx, int32_t to_sx, int32_t from_sy,
                              int32_t to_sy, int32_t dur_ms, int32_t ease, int32_t ignore_skip) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    // Exe 0x43b001..0x43b056: values outside [100, 10000] keep current prim scale.
    auto resolve_scale = [](int32_t v, int32_t cur) noexcept {
        return (v == kMotionKeepCurrent || v < 100 || v > 10000) ? cur : v;
    };
    const int32_t ssx = resolve_scale(from_sx, p.scale_x_1000);
    const int32_t esx = resolve_scale(to_sx, p.scale_x_1000);
    const int32_t ssy = resolve_scale(from_sy, p.scale_y_1000);
    const int32_t esy = resolve_scale(to_sy, p.scale_y_1000);
    p.scale_x_1000 = ssx;
    p.scale_y_1000 = ssy;
    p.motion_scale = MotionChannel{.active = true,
                                   .from_a = static_cast<float>(ssx),
                                   .to_a = static_cast<float>(esx),
                                   .from_b = static_cast<float>(ssy),
                                   .to_b = static_cast<float>(esy),
                                   .elapsed_ms = 0,
                                   .duration_ms = dur_ms,
                                   .ease = ease,
                                   .ignore_skip = ignore_skip};
    if (dur_ms <= 0) {
        p.scale_x_1000 = esx;
        p.scale_y_1000 = esy;
        p.motion_scale.active = false;
    }
    dirty_ = true;
}

void SceneState::MotionMoveS2Stop(int32_t prim_id) {
    if (ValidPrim(prim_id)) {
        prims_[static_cast<size_t>(prim_id)].motion_scale.active = false;
    }
}

bool SceneState::MotionMoveS2Test(int32_t prim_id) const {
    return ValidPrim(prim_id) && prims_[static_cast<size_t>(prim_id)].motion_scale.active;
}

void SceneState::MotionMoveZ(int32_t prim_id, int32_t from_z, int32_t to_z, int32_t dur_ms,
                             int32_t ease, int32_t ignore_skip) {
    if (!ValidPrim(prim_id)) {
        return;
    }
    auto& p = prims_[static_cast<size_t>(prim_id)];
    const int32_t sz = (from_z == kMotionKeepCurrent) ? p.z : from_z;
    const int32_t ez = (to_z == kMotionKeepCurrent) ? p.z : to_z;
    p.z = sz;
    p.motion_z = MotionChannel{.active = true,
                               .from_a = static_cast<float>(sz),
                               .to_a = static_cast<float>(ez),
                               .from_b = 0.0F,
                               .to_b = 0.0F,
                               .elapsed_ms = 0,
                               .duration_ms = dur_ms,
                               .ease = ease,
                               .ignore_skip = ignore_skip};
    if (dur_ms <= 0) {
        p.z = ez;
        p.motion_z.active = false;
    }
    dirty_ = true;
}

void SceneState::MotionMoveZStop(int32_t prim_id) {
    if (ValidPrim(prim_id)) {
        prims_[static_cast<size_t>(prim_id)].motion_z.active = false;
    }
}

bool SceneState::MotionMoveZTest(int32_t prim_id) const {
    return ValidPrim(prim_id) && prims_[static_cast<size_t>(prim_id)].motion_z.active;
}

void SceneState::MotionPause(int32_t prim_id, bool pause) {
    if (ValidPrim(prim_id)) {
        prims_[static_cast<size_t>(prim_id)].motion_paused = pause;
    }
}

void SceneState::DissolveStart(const DissolveParams& params) {
    dissolve_.params = params;
    dissolve_.elapsed_ms = 0;
    dissolve_.progress = 0.0F;
    dissolve_.mask_image.reset();
    dissolve_.snapshot_pending = false;

    // Resolve exe mode:
    //   mode 3: Fade-TO-Color Curtain (p3 = color_id) -> holds at mode 1 on finish!
    //   mode 2: Fade-OUT FROM Held Curtain -> ends at mode 0 on finish!
    //   mode 4/5: Rule-mask wipe (4=hard, 5=soft-feathered); mode 6: crossfade.
    //   Legacy synthetic callers with type == 0 map to mode 5 (if mask) or mode 6 (crossfade).
    int32_t mode = params.type;
    if (mode == 0) {
        mode = params.mask_path_cp932.empty() ? 6 : 5;
    }

    if (mode == 3) {
        auto it = palette_.find(params.p3);
        dissolve_.curtain_color =
            (it != palette_.end()) ? it->second : ColorRgba{.r = 0, .g = 0, .b = 0, .a = 255};
        if (params.duration_ms > 0 && !defer_decode_) {
            dissolve_.mode = 3;
            dissolve_.active = true;
        } else {
            // Instant fade-to-color lands directly in held solid curtain (mode 1)!
            dissolve_.mode = 1;
            dissolve_.active = false;
            dissolve_.progress = 1.0F;
        }
    } else if (mode == 2) {
        if (params.duration_ms > 0 && !defer_decode_) {
            dissolve_.mode = 2;
            dissolve_.active = true;
        } else {
            dissolve_.mode = 0;
            dissolve_.active = false;
            dissolve_.progress = 1.0F;
        }
    } else if (mode == 4 || mode == 5 || mode == 6) {
        if (mode == 4 || mode == 5) {
            if (!defer_decode_ && vfs_ != nullptr && !params.mask_path_cp932.empty()) {
                dissolve_.mask_image = image_cache_.GetOrDecode(*vfs_, params.mask_path_cp932, 0);
            }
            if (!dissolve_.mask_image) {
                mode = 6;
            }
        }
        dissolve_.feather = (mode == 4) ? 0.02F : 0.15F;
        if (params.type == 0 && params.p3 > 0) {
            dissolve_.feather = std::clamp(static_cast<float>(params.p3) / 255.0F, 0.02F, 0.5F);
        }
        if (params.duration_ms > 0 && !defer_decode_) {
            dissolve_.mode = mode;
            dissolve_.active = true;
            dissolve_.snapshot_pending = true;
        } else {
            dissolve_.mode = 0;
            dissolve_.active = false;
            dissolve_.progress = 1.0F;
        }
    } else {
        dissolve_.mode = 0;
        dissolve_.active = false;
        dissolve_.progress = 1.0F;
    }
    dirty_ = true;
}

void SceneState::DissolveFinish() {
    dissolve_.mode = (dissolve_.mode == 3) ? 1 : 0;
    dissolve_.active = false;
    dissolve_.snapshot_pending = false;
    dissolve_.progress = 1.0F;
    dissolve_.mask_image.reset();
    dirty_ = true;
}

void SceneState::InitSnowParticles(SnowLayerState& layer) {
    const int32_t default_count = (layer.params.snow_id == 0) ? 55 : 90;
    const int32_t count =
        std::clamp(layer.params.count > 0 ? layer.params.count : default_count, 1, 256);
    layer.particles.resize(static_cast<size_t>(count));
    uint32_t seed = 0x5EED1234U ^ static_cast<uint32_t>(layer.params.snow_id * 977 + count * 31);
    const float raw_size = (layer.params.p4 > 0 && layer.params.p4 <= 128)
                               ? static_cast<float>(layer.params.p4)
                               : 22.0F;
    const float base_size = std::clamp(raw_size, 8.0F, 64.0F);
    const float base_speed = (layer.params.p10 > 0) ? static_cast<float>(layer.params.p10) : 85.0F;
    const auto wind_x = static_cast<float>(layer.params.p11);

    for (auto& pt : layer.particles) {
        pt.x = RandUnit(seed) * static_cast<float>(kVirtualWidth);
        pt.y = RandUnit(seed) * static_cast<float>(kVirtualHeight);
        pt.vy = base_speed * (0.6F + 0.8F * RandUnit(seed));
        pt.vx = wind_x + (RandUnit(seed) - 0.5F) * 25.0F;
        pt.size = base_size * (0.5F + 0.9F * RandUnit(seed));
        pt.alpha = 0.45F + 0.55F * RandUnit(seed);
        pt.phase = RandUnit(seed) * 2.0F * std::numbers::pi_v<float>;
        pt.sway_amp = 10.0F + 25.0F * RandUnit(seed);
        pt.sway_freq = 0.8F + 1.4F * RandUnit(seed);
    }
}

void SceneState::SnowConfigure(const SnowParams& params) {
    const uint32_t idx = (params.snow_id >= 0 && std::cmp_less(params.snow_id, kMaxSnowLayers))
                             ? static_cast<uint32_t>(params.snow_id)
                             : 0U;
    auto& layer = snow_[idx];
    layer.configured = true;
    layer.params = params;
    InitSnowParticles(layer);
    dirty_ = true;
}

void SceneState::SnowStart(int32_t snow_id, int32_t fade_ms) {
    const uint32_t idx = (snow_id >= 0 && std::cmp_less(snow_id, kMaxSnowLayers))
                             ? static_cast<uint32_t>(snow_id)
                             : 0U;
    auto& layer = snow_[idx];
    if (layer.particles.empty()) {
        InitSnowParticles(layer);
    }
    layer.active = true;
    layer.stopping = false;
    layer.fade_elapsed_ms = 0;
    layer.fade_duration_ms = std::max(0, fade_ms);
    layer.layer_alpha = (fade_ms > 0) ? 0.0F : 1.0F;
    dirty_ = true;
}

void SceneState::SnowStop(int32_t snow_id, int32_t fade_ms) {
    const uint32_t idx = (snow_id >= 0 && std::cmp_less(snow_id, kMaxSnowLayers))
                             ? static_cast<uint32_t>(snow_id)
                             : 0U;
    auto& layer = snow_[idx];
    if (!layer.active) {
        return;
    }
    if (fade_ms <= 0) {
        layer.active = false;
        layer.stopping = false;
        layer.layer_alpha = 0.0F;
    } else {
        layer.stopping = true;
        layer.fade_elapsed_ms = 0;
        layer.fade_duration_ms = fade_ms;
    }
    dirty_ = true;
}

void SceneState::V3DSet(int32_t x, int32_t y, int32_t z) {
    camera_.x = static_cast<float>(x);
    camera_.y = static_cast<float>(y);
    camera_.z = static_cast<float>(z);
    camera_.motion_active = false;
    dirty_ = true;
}

void SceneState::V3DMotion(int32_t x, int32_t y, int32_t z, int32_t dur_ms, int32_t ease,
                           int32_t /*flags*/) {
    camera_.from_x = camera_.x;
    camera_.from_y = camera_.y;
    camera_.from_z = camera_.z;
    camera_.to_x = static_cast<float>(x);
    camera_.to_y = static_cast<float>(y);
    camera_.to_z = static_cast<float>(z);
    camera_.elapsed_ms = 0;
    camera_.duration_ms = dur_ms;
    camera_.ease = ease;
    camera_.motion_paused = false;
    if (dur_ms > 0) {
        camera_.motion_active = true;
    } else {
        camera_.x = camera_.to_x;
        camera_.y = camera_.to_y;
        camera_.z = camera_.to_z;
        camera_.motion_active = false;
    }
    dirty_ = true;
}

void SceneState::V3DMotionPause(bool pause) {
    camera_.motion_paused = pause;
}

void SceneState::V3DMotionStop() {
    camera_.motion_active = false;
}

void SceneState::GaijiLoad(std::string_view utf8_char, int32_t font_size,
                           std::string_view raw_cp932_path) {
    if (vfs_ == nullptr || utf8_char.empty() || raw_cp932_path.empty()) {
        return;
    }
    size_t pos = 0;
    const uint32_t cp = NextUtf8Codepoint(utf8_char, pos);
    auto img = image_cache_.GetOrDecode(*vfs_, raw_cp932_path, 0);
    if (img) {
        text_.RegisterGaiji(cp, font_size, *img);
        dirty_ = true;
    }
}

void SceneState::TextBuff(int32_t slot, int32_t w, int32_t h) {
    text_.TextBuff(slot, w, h);
    dirty_ = true;
}
void SceneState::TextClear(int32_t slot) {
    text_.TextClear(slot);
    dirty_ = true;
}
void SceneState::TextColor(int32_t slot, int32_t fg_id, int32_t outline_id, int32_t shadow_id) {
    text_.TextColor(slot, fg_id, outline_id, shadow_id);
    dirty_ = true;
}
void SceneState::TextFont(int32_t slot, int32_t font_idx, int32_t bold) {
    text_.TextFont(slot, font_idx, bold);
    dirty_ = true;
}
void SceneState::TextFontSet(int32_t font_idx) {
    text_.TextFontSet(font_idx);
    dirty_ = true;
}
void SceneState::TextFormat(int32_t slot, int32_t p1, int32_t p2, int32_t p3, int32_t p4,
                            int32_t p5, int32_t p6) {
    text_.TextFormat(slot, p1, p2, p3, p4, p5, p6);
    dirty_ = true;
}
void SceneState::TextFunction(int32_t slot, int32_t mode, int32_t outline_en, int32_t shadow_en) {
    text_.TextFunction(slot, mode, outline_en, shadow_en);
    dirty_ = true;
}
void SceneState::TextOutSize(int32_t slot, int32_t main_px, int32_t ruby_px) {
    text_.TextOutSize(slot, main_px, ruby_px);
    dirty_ = true;
}
void SceneState::TextPause(int32_t slot, bool pause) {
    text_.TextPause(slot, pause);
}
void SceneState::TextPos(int32_t slot, int32_t x, int32_t y) {
    text_.TextPos(slot, x, y);
}
void SceneState::TextPrint(int32_t slot, std::string_view decoded_utf8) {
    text_.TextPrint(slot, decoded_utf8);
    dirty_ = true;
}
void SceneState::TextRepaint() {
    text_.TextRepaint();
    dirty_ = true;
}
void SceneState::TextShadowDist(int32_t slot, int32_t dist_px) {
    text_.TextShadowDist(slot, dist_px);
    dirty_ = true;
}
void SceneState::TextSize(int32_t slot, int32_t main_px, int32_t ruby_px) {
    text_.TextSize(slot, main_px, ruby_px);
    dirty_ = true;
}
void SceneState::TextSkip(int32_t slot, bool instant) {
    text_.TextSkip(slot, instant);
    dirty_ = true;
}
void SceneState::TextSpace(int32_t slot, int32_t char_px, int32_t line_px) {
    text_.TextSpace(slot, char_px, line_px);
    dirty_ = true;
}
void SceneState::TextSpeed(int32_t slot, int32_t speed) {
    text_.TextSpeed(slot, speed);
}
void SceneState::TextSuspendChr(int32_t slot, std::string_view kinsoku_utf8) {
    text_.TextSuspendChr(slot, kinsoku_utf8);
}

void SceneState::LipAnim(int32_t /*p0*/, int32_t /*p1*/, int32_t /*p2*/, int32_t /*p3*/,
                         int32_t /*p4*/, int32_t /*p5*/, int32_t /*p6*/, int32_t /*p7*/) {}
void SceneState::LipSync(int32_t /*p0*/, int32_t /*p1*/) {}

void SceneState::CursorChange(int32_t cursor_id) {
    cursor_id_ = cursor_id;
}
void SceneState::CursorMove(int32_t /*x*/, int32_t /*y*/, int32_t /*mode*/) {}
void SceneState::CursorShow(bool show) {
    cursor_visible_ = show;
}
int32_t SceneState::WindowMode(int32_t /*mode*/) {
    return 1;  // Always fullscreen on Android
}

void SceneState::EmitPrimRecursive(int32_t prim_id, float parent_x, float parent_y,
                                   float parent_alpha, int depth,
                                   std::vector<RenderCommand>& out) const {
    if (depth >= kMaxHierarchyDepth || !ValidPrim(prim_id)) {
        return;
    }
    const auto& p = prims_[static_cast<size_t>(prim_id)];
    if (p.kind == PrimKind::kNull || !p.visible || p.alpha <= 0) {
        return;
    }

    const float eff_alpha = parent_alpha * (static_cast<float>(p.alpha) / 255.0F);
    if (eff_alpha <= 0.001F) {
        return;
    }

    // Virtual 3D perspective (WhiteEternity_FHD.exe 0x42b228..0x42b381):
    // When p.z == 0, 2D screen-space (z_scale = 1.0, op added back by shader).
    // When p.z > 0, Z == 1000 is the 1.0x plane projected around screen center (960, 540),
    // so cmd.xy + cmd.op lands at (960 + ((parent_x + p.x)*sx - cam_x)*z_scale, 540 + ...).
    const float sx_raw = static_cast<float>(p.scale_x_1000) / 1000.0F;
    const float sy_raw = static_cast<float>(p.scale_y_1000) / 1000.0F;
    float z_scale = 1.0F;
    if (p.z > 0) {
        const float z_depth = static_cast<float>(p.z) - camera_.z;
        z_scale = (z_depth > 50.0F) ? (1000.0F / z_depth) : 1.0F;
    }

    const float world_x = parent_x + static_cast<float>(p.x);
    const float world_y = parent_y + static_cast<float>(p.y);

    if (p.kind != PrimKind::kGroup) {
        RenderCommand cmd{};
        cmd.kind = p.kind;
        cmd.prim_id = prim_id;
        cmd.slot_id = p.slot_id;
        cmd.x = world_x;
        cmd.y = world_y;
        cmd.u = static_cast<float>(p.u);
        cmd.v = static_cast<float>(p.v);
        cmd.ox = static_cast<float>(p.ox);
        cmd.oy = static_cast<float>(p.oy);
        cmd.rot_deg = static_cast<float>(p.rot_deg10) / 10.0F;
        cmd.scale_x = sx_raw * z_scale;
        cmd.scale_y = sy_raw * z_scale;
        cmd.alpha = eff_alpha;
        cmd.blend = p.blend;

        auto finalize_z_projection = [&]() {
            if (p.z > 0) {
                cmd.x = 960.0F + (world_x * sx_raw - camera_.x) * z_scale - cmd.ox;
                cmd.y = 540.0F + (world_y * sy_raw - camera_.y) * z_scale - cmd.oy;
            }
        };

        if (p.kind == PrimKind::kSprite) {
            if (p.slot_id == kMovieSpriteSlot) {
                cmd.is_movie_slot = true;
                cmd.w = p.w > 0 ? static_cast<float>(p.w) : static_cast<float>(kVirtualWidth);
                cmd.h = p.h > 0 ? static_cast<float>(p.h) : static_cast<float>(kVirtualHeight);
                finalize_z_projection();
                out.push_back(std::move(cmd));
            } else if (const GraphSlot* gs = GetGraphSlot(p.slot_id)) {
                if (gs->image && !gs->image->Empty()) {
                    const auto img_ox = static_cast<float>(gs->image->offset_x);
                    const auto img_oy = static_cast<float>(gs->image->offset_y);
                    cmd.x += img_ox;
                    cmd.y += img_oy;
                    if (p.z > 0 || p.ox != 0 || p.oy != 0) {
                        cmd.ox -= img_ox;
                        cmd.oy -= img_oy;
                    }
                    cmd.w =
                        p.w > 0 ? static_cast<float>(p.w) : static_cast<float>(gs->image->width);
                    cmd.h =
                        p.h > 0 ? static_cast<float>(p.h) : static_cast<float>(gs->image->height);
                    cmd.tint_r = static_cast<float>(gs->r) / 100.0F;
                    cmd.tint_g = static_cast<float>(gs->g) / 100.0F;
                    cmd.tint_b = static_cast<float>(gs->b) / 100.0F;
                    cmd.asset_key = gs->canonical_key;
                    cmd.image = gs->image;
                    finalize_z_projection();

                    // Attach any PartsSlot bound to this graph_slot directly onto the body
                    // RenderCommand so GlesRenderer composites expression(s) over the body at
                    // internal alpha = 1.0 BEFORE applying primitive alpha once (eliminating
                    // 2a - a^2 double-blended face boxes during fades and 25% blank-head flashes
                    // during PartsMotion crossfades, per WhiteEternity_FHD.exe 0x429700..0x429780).
                    std::vector<std::pair<int32_t, const PartsSlot*>> attached_parts;
                    for (const auto& [pslot_id, ps] : parts_) {
                        if (ps.target_graph_slot == p.slot_id && ps.current_image &&
                            !ps.current_image->Empty()) {
                            attached_parts.emplace_back(pslot_id, &ps);
                        }
                    }
                    std::ranges::sort(attached_parts, [](const auto& a, const auto& b) {
                        return a.first < b.first;
                    });
                    for (const auto& [pslot_id, ps] : attached_parts) {
                        const auto& pimg = *ps->current_image;
                        PartsOverlay ov{};
                        ov.slot_id = pslot_id;
                        ov.frame_index = ps->current_frame;
                        ov.offset_x = static_cast<float>(pimg.offset_x);
                        ov.offset_y = static_cast<float>(pimg.offset_y);
                        ov.width = static_cast<float>(pimg.width);
                        ov.height = static_cast<float>(pimg.height);
                        if (ps->r != 100 || ps->g != 100 || ps->b != 100) {
                            ov.tint_r = static_cast<float>(ps->r) / 100.0F;
                            ov.tint_g = static_cast<float>(ps->g) / 100.0F;
                            ov.tint_b = static_cast<float>(ps->b) / 100.0F;
                        } else {
                            ov.tint_r = cmd.tint_r;
                            ov.tint_g = cmd.tint_g;
                            ov.tint_b = cmd.tint_b;
                        }
                        ov.asset_key = ps->canonical_key;
                        ov.image = ps->current_image;
                        if (ps->motion_active && ps->prev_image && !ps->prev_image->Empty() &&
                            ps->motion_duration_ms > 0) {
                            ov.prev_frame_index = ps->prev_frame;
                            ov.prev_offset_x = static_cast<float>(ps->prev_image->offset_x);
                            ov.prev_offset_y = static_cast<float>(ps->prev_image->offset_y);
                            ov.prev_width = static_cast<float>(ps->prev_image->width);
                            ov.prev_height = static_cast<float>(ps->prev_image->height);
                            ov.prev_image = ps->prev_image;
                            ov.parts_blend =
                                std::clamp(static_cast<float>(ps->motion_elapsed_ms) /
                                               static_cast<float>(ps->motion_duration_ms),
                                           0.0F, 1.0F);
                        } else {
                            ov.prev_frame_index = -1;
                            ov.parts_blend = 1.0F;
                        }
                        cmd.parts_overlays.push_back(std::move(ov));
                    }
                    out.push_back(std::move(cmd));
                }
            }
        } else if (p.kind == PrimKind::kParts) {
            if (const PartsSlot* ps = GetPartsSlot(p.slot_id)) {
                if (ps->current_image && !ps->current_image->Empty()) {
                    const auto img_ox = static_cast<float>(ps->current_image->offset_x);
                    const auto img_oy = static_cast<float>(ps->current_image->offset_y);
                    cmd.x += img_ox;
                    cmd.y += img_oy;
                    if (p.z > 0 || p.ox != 0 || p.oy != 0) {
                        cmd.ox -= img_ox;
                        cmd.oy -= img_oy;
                    }
                    cmd.w = p.w > 0 ? static_cast<float>(p.w)
                                    : static_cast<float>(ps->current_image->width);
                    cmd.h = p.h > 0 ? static_cast<float>(p.h)
                                    : static_cast<float>(ps->current_image->height);
                    cmd.tint_r = static_cast<float>(ps->r) / 100.0F;
                    cmd.tint_g = static_cast<float>(ps->g) / 100.0F;
                    cmd.tint_b = static_cast<float>(ps->b) / 100.0F;
                    cmd.frame_index = ps->current_frame;
                    cmd.asset_key = ps->canonical_key;
                    cmd.image = ps->current_image;
                    if (ps->motion_active && ps->prev_image && ps->motion_duration_ms > 0) {
                        cmd.prev_frame_index = ps->prev_frame;
                        cmd.prev_image = ps->prev_image;
                        cmd.parts_blend = std::clamp(static_cast<float>(ps->motion_elapsed_ms) /
                                                         static_cast<float>(ps->motion_duration_ms),
                                                     0.0F, 1.0F);
                    }
                    finalize_z_projection();
                    const RenderCommand body_cmd = cmd;
                    out.push_back(std::move(cmd));

                    // Composite any PartsSlot assigned to this graph_slot ON TOP of the body sprite
                    // at (parts_img->offset_x, parts_img->offset_y) per WhiteEternity_FHD.exe
                    // 0x429700..0x429780.
                    std::vector<std::pair<int32_t, const PartsSlot*>> attached_parts;
                    for (const auto& [pslot_id, ps] : parts_) {
                        if (ps.target_graph_slot == p.slot_id && ps.current_image &&
                            !ps.current_image->Empty()) {
                            attached_parts.emplace_back(pslot_id, &ps);
                        }
                    }
                    std::ranges::sort(attached_parts, [](const auto& a, const auto& b) {
                        return a.first < b.first;
                    });
                    for (const auto& [pslot_id, ps] : attached_parts) {
                        const auto& pimg = *ps->current_image;
                        const auto pox = static_cast<float>(pimg.offset_x);
                        const auto poy = static_cast<float>(pimg.offset_y);
                        RenderCommand overlay = body_cmd;
                        overlay.kind = PrimKind::kParts;
                        overlay.slot_id = pslot_id;
                        overlay.frame_index = ps->current_frame;
                        overlay.u = 0.0F;
                        overlay.v = 0.0F;
                        overlay.w = static_cast<float>(pimg.width);
                        overlay.h = static_cast<float>(pimg.height);
                        overlay.ox = body_cmd.ox - pox;
                        overlay.oy = body_cmd.oy - poy;
                        overlay.x = body_cmd.x + pox;
                        overlay.y = body_cmd.y + poy;
                        if (ps->r != 100 || ps->g != 100 || ps->b != 100) {
                            overlay.tint_r = static_cast<float>(ps->r) / 100.0F;
                            overlay.tint_g = static_cast<float>(ps->g) / 100.0F;
                            overlay.tint_b = static_cast<float>(ps->b) / 100.0F;
                        }
                        overlay.asset_key = ps->canonical_key;
                        overlay.image = ps->current_image;
                        if (ps->motion_active && ps->prev_image && ps->motion_duration_ms > 0) {
                            overlay.prev_frame_index = ps->prev_frame;
                            overlay.prev_image = ps->prev_image;
                            overlay.parts_blend =
                                std::clamp(static_cast<float>(ps->motion_elapsed_ms) /
                                               static_cast<float>(ps->motion_duration_ms),
                                           0.0F, 1.0F);
                        } else {
                            overlay.prev_frame_index = -1;
                            overlay.prev_image.reset();
                            overlay.parts_blend = 1.0F;
                        }
                        out.push_back(std::move(overlay));
                    }
                }
            }
        } else if (p.kind == PrimKind::kTile) {
            cmd.w = static_cast<float>(p.w);
            cmd.h = static_cast<float>(p.h);
            if (auto it = palette_.find(p.slot_id); it != palette_.end()) {
                cmd.tile_color = it->second;
            }
            finalize_z_projection();
            out.push_back(std::move(cmd));
        } else if (p.kind == PrimKind::kText) {
            if (const TextBuffer* tb = text_.GetBuffer(p.slot_id)) {
                cmd.w = p.w > 0 ? static_cast<float>(p.w) : static_cast<float>(tb->width);
                cmd.h = p.h > 0 ? static_cast<float>(p.h) : static_cast<float>(tb->height);
                finalize_z_projection();
                out.push_back(std::move(cmd));
            }
        } else if (p.kind == PrimKind::kSnow) {
            out.push_back(std::move(cmd));
        }
    }

    for (int32_t child_id : p.children) {
        EmitPrimRecursive(child_id, world_x, world_y, eff_alpha, depth + 1, out);
    }
}

std::vector<RenderCommand> SceneState::BuildDrawList() const {
    std::vector<RenderCommand> out;
    out.reserve(64);
    const auto& root = prims_[0];
    if (!root.visible || root.alpha <= 0) {
        return out;
    }
    const float root_alpha = static_cast<float>(root.alpha) / 255.0F;
    for (int32_t child_id : root.children) {
        EmitPrimRecursive(child_id, static_cast<float>(root.x), static_cast<float>(root.y),
                          root_alpha, 0, out);
    }
    return out;
}

SaveThumbnail SceneState::CaptureThumbnail(uint32_t w, uint32_t h) {
    MaterializeDeferredResources();
    if (thumbnail_cb_) {
        auto gpu_thumb = thumbnail_cb_(w, h);
        if (gpu_thumb.width == w && gpu_thumb.height == h && !gpu_thumb.rgba.empty()) {
            return gpu_thumb;
        }
    }

    // Software fallback: composite visible tiles and sprites downsampled to w x h RGBA8.
    SaveThumbnail thumb{};
    thumb.width = w;
    thumb.height = h;
    thumb.rgba.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4U, 0);
    if (w == 0 || h == 0) {
        return thumb;
    }

    // Fill opaque black base
    for (size_t i = 3; i < thumb.rgba.size(); i += 4U) {
        thumb.rgba[i] = 255;
    }

    const auto cmds = BuildDrawList();
    const float sx_inv = static_cast<float>(kVirtualWidth) / static_cast<float>(w);
    const float sy_inv = static_cast<float>(kVirtualHeight) / static_cast<float>(h);

    for (const auto& cmd : cmds) {
        if (cmd.kind == PrimKind::kTile) {
            for (uint32_t ty = 0; ty < h; ++ty) {
                const float vy = (static_cast<float>(ty) + 0.5F) * sy_inv;
                if (vy < cmd.y || vy >= cmd.y + cmd.h) {
                    continue;
                }
                for (uint32_t tx = 0; tx < w; ++tx) {
                    const float vx = (static_cast<float>(tx) + 0.5F) * sx_inv;
                    if (vx < cmd.x || vx >= cmd.x + cmd.w) {
                        continue;
                    }
                    uint8_t* dst = thumb.rgba.data() + (static_cast<size_t>(ty) * w + tx) * 4U;
                    const float a = cmd.alpha * (static_cast<float>(cmd.tile_color.a) / 255.0F);
                    dst[0] = static_cast<uint8_t>(static_cast<float>(cmd.tile_color.r) * a +
                                                  static_cast<float>(dst[0]) * (1.0F - a));
                    dst[1] = static_cast<uint8_t>(static_cast<float>(cmd.tile_color.g) * a +
                                                  static_cast<float>(dst[1]) * (1.0F - a));
                    dst[2] = static_cast<uint8_t>(static_cast<float>(cmd.tile_color.b) * a +
                                                  static_cast<float>(dst[2]) * (1.0F - a));
                    dst[3] = 255;
                }
            }
        } else if ((cmd.kind == PrimKind::kSprite || cmd.kind == PrimKind::kParts) && cmd.image &&
                   cmd.image->format == PixelFormat::kRgba8 && !cmd.image->Empty()) {
            const auto& img = *cmd.image;
            const float draw_w = std::max(1.0F, cmd.w * cmd.scale_x);
            const float draw_h = std::max(1.0F, cmd.h * cmd.scale_y);
            for (uint32_t ty = 0; ty < h; ++ty) {
                const float vy = (static_cast<float>(ty) + 0.5F) * sy_inv;
                if (vy < cmd.y || vy >= cmd.y + draw_h) {
                    continue;
                }
                const uint32_t iy = std::min<uint32_t>(
                    img.height - 1U, static_cast<uint32_t>(((vy - cmd.y) / draw_h) *
                                                           static_cast<float>(img.height)));
                for (uint32_t tx = 0; tx < w; ++tx) {
                    const float vx = (static_cast<float>(tx) + 0.5F) * sx_inv;
                    if (vx < cmd.x || vx >= cmd.x + draw_w) {
                        continue;
                    }
                    const uint32_t ix = std::min<uint32_t>(
                        img.width - 1U, static_cast<uint32_t>(((vx - cmd.x) / draw_w) *
                                                              static_cast<float>(img.width)));
                    const uint8_t* src =
                        img.pixels.data() + (static_cast<size_t>(iy) * img.width + ix) * 4U;
                    float cr = std::clamp(static_cast<float>(src[0]) * cmd.tint_r, 0.0F, 255.0F);
                    float cg = std::clamp(static_cast<float>(src[1]) * cmd.tint_g, 0.0F, 255.0F);
                    float cb = std::clamp(static_cast<float>(src[2]) * cmd.tint_b, 0.0F, 255.0F);
                    float ca = static_cast<float>(src[3]) / 255.0F;
                    for (const auto& ov : cmd.parts_overlays) {
                        if (!ov.image || ov.image->format != PixelFormat::kRgba8 ||
                            ov.image->Empty()) {
                            continue;
                        }
                        const auto ox0 = static_cast<int32_t>(ov.offset_x);
                        const auto oy0 = static_cast<int32_t>(ov.offset_y);
                        const int32_t px = static_cast<int32_t>(ix) - ox0;
                        const int32_t py = static_cast<int32_t>(iy) - oy0;
                        if (px < 0 || py < 0 || std::cmp_greater_equal(px, ov.image->width) ||
                            std::cmp_greater_equal(py, ov.image->height)) {
                            continue;
                        }
                        const uint8_t* psrc =
                            ov.image->pixels.data() +
                            (static_cast<size_t>(py) * ov.image->width + static_cast<size_t>(px)) *
                                4U;
                        const float pa = static_cast<float>(psrc[3]) / 255.0F;
                        if (pa <= 0.0F) {
                            continue;
                        }
                        const float pr =
                            std::clamp(static_cast<float>(psrc[0]) * ov.tint_r, 0.0F, 255.0F);
                        const float pg =
                            std::clamp(static_cast<float>(psrc[1]) * ov.tint_g, 0.0F, 255.0F);
                        const float pb =
                            std::clamp(static_cast<float>(psrc[2]) * ov.tint_b, 0.0F, 255.0F);
                        const float out_a = pa + ca * (1.0F - pa);
                        if (out_a > 1e-4F) {
                            cr = (pr * pa + cr * ca * (1.0F - pa)) / out_a;
                            cg = (pg * pa + cg * ca * (1.0F - pa)) / out_a;
                            cb = (pb * pa + cb * ca * (1.0F - pa)) / out_a;
                            ca = out_a;
                        }
                    }
                    uint8_t* dst = thumb.rgba.data() + (static_cast<size_t>(ty) * w + tx) * 4U;
                    const float a = cmd.alpha * ca;
                    dst[0] = static_cast<uint8_t>(cr * a + static_cast<float>(dst[0]) * (1.0F - a));
                    dst[1] = static_cast<uint8_t>(cg * a + static_cast<float>(dst[1]) * (1.0F - a));
                    dst[2] = static_cast<uint8_t>(cb * a + static_cast<float>(dst[2]) * (1.0F - a));
                    dst[3] = 255;
                }
            }
        }
    }
    return thumb;
}

std::vector<uint8_t> SceneState::SerializeSceneState() const {
    BinaryWriter w;
    w.WriteBytes(kSceneSnapMagic, sizeof(kSceneSnapMagic));
    w.WritePod<uint32_t>(kSceneSnapVersion);

    // 1. Color palette (sorted for determinism)
    std::vector<std::pair<int32_t, ColorRgba>> pal_sorted(palette_.begin(), palette_.end());
    std::ranges::sort(pal_sorted, [](const auto& a, const auto& b) { return a.first < b.first; });
    w.WritePod<uint32_t>(static_cast<uint32_t>(pal_sorted.size()));
    for (const auto& [id, c] : pal_sorted) {
        w.WritePod(id);
        w.WritePod(c.r);
        w.WritePod(c.g);
        w.WritePod(c.b);
        w.WritePod(c.a);
    }

    // 2. Loaded graph slots
    std::vector<int32_t> g_keys;
    g_keys.reserve(graphs_.size());
    for (const auto& [slot, gs] : graphs_) {
        if (!gs.canonical_key.empty() || gs.r != 100 || gs.g != 100 || gs.b != 100) {
            g_keys.push_back(slot);
        }
    }
    std::ranges::sort(g_keys);
    w.WritePod<uint32_t>(static_cast<uint32_t>(g_keys.size()));
    for (int32_t slot : g_keys) {
        const auto& gs = graphs_.at(slot);
        w.WritePod(slot);
        w.WriteString(gs.canonical_key);
        w.WritePod(gs.r);
        w.WritePod(gs.g);
        w.WritePod(gs.b);
    }

    // 3. Loaded parts slots
    std::vector<int32_t> p_keys;
    p_keys.reserve(parts_.size());
    for (const auto& [slot, ps] : parts_) {
        if (!ps.canonical_key.empty() || ps.target_graph_slot >= 0) {
            p_keys.push_back(slot);
        }
    }
    std::ranges::sort(p_keys);
    w.WritePod<uint32_t>(static_cast<uint32_t>(p_keys.size()));
    for (int32_t slot : p_keys) {
        const auto& ps = parts_.at(slot);
        w.WritePod(slot);
        w.WriteString(ps.canonical_key);
        w.WritePod(ps.target_graph_slot);
        w.WritePod(ps.current_frame);
        w.WritePod(ps.prev_frame);
        w.WritePod(ps.r);
        w.WritePod(ps.g);
        w.WritePod(ps.b);
        w.WriteBool(ps.motion_active);
        w.WriteBool(ps.motion_paused);
        w.WritePod(ps.motion_elapsed_ms);
        w.WritePod(ps.motion_duration_ms);
    }

    // 4. Root primitive 0 + all non-default primitives [1..kMaxPrimitives-1]
    const auto& root = prims_[0];
    w.WriteBool(root.visible);
    w.WritePod(root.alpha);
    w.WritePod(root.x);
    w.WritePod(root.y);
    w.WritePod<uint32_t>(static_cast<uint32_t>(root.children.size()));
    for (int32_t child : root.children) {
        w.WritePod(child);
    }

    std::vector<int32_t> active_prims;
    for (size_t i = 1; i < prims_.size(); ++i) {
        if (IsPrimitiveNonDefault(prims_[i])) {
            active_prims.push_back(static_cast<int32_t>(i));
        }
    }
    w.WritePod<uint32_t>(static_cast<uint32_t>(active_prims.size()));
    for (int32_t id : active_prims) {
        const auto& p = prims_[static_cast<size_t>(id)];
        w.WritePod(id);
        w.WritePod(static_cast<uint8_t>(p.kind));
        w.WriteBool(p.visible);
        w.WriteBool(p.hit_enabled);
        w.WriteBool(p.motion_paused);
        w.WritePod(p.parent_id);
        w.WritePod(p.slot_id);
        w.WritePod(p.x);
        w.WritePod(p.y);
        w.WritePod(p.w);
        w.WritePod(p.h);
        w.WritePod(p.u);
        w.WritePod(p.v);
        w.WritePod(p.ox);
        w.WritePod(p.oy);
        w.WritePod(p.z);
        w.WritePod(p.rot_deg10);
        w.WritePod(p.scale_x_1000);
        w.WritePod(p.scale_y_1000);
        w.WritePod(p.alpha);
        w.WritePod(static_cast<int32_t>(p.blend));
        w.WritePod<uint32_t>(static_cast<uint32_t>(p.children.size()));
        for (int32_t child : p.children) {
            w.WritePod(child);
        }
        w.WriteMotion(p.motion_alpha);
        w.WriteMotion(p.motion_move);
        w.WriteMotion(p.motion_rot);
        w.WriteMotion(p.motion_scale);
        w.WriteMotion(p.motion_z);
        w.WriteBool(p.anim_active);
        w.WriteBool(p.anim_loop);
        w.WritePod<uint32_t>(static_cast<uint32_t>(p.anim_index));
        w.WritePod(p.anim_elapsed_ms);
        w.WritePod<uint32_t>(static_cast<uint32_t>(p.anim_frames.size()));
        for (const auto& af : p.anim_frames) {
            w.WritePod(af.graph_slot);
            w.WritePod(af.duration_ms);
        }
    }

    // 5. Virtual 3D camera
    w.WritePod(camera_.x);
    w.WritePod(camera_.y);
    w.WritePod(camera_.z);
    w.WriteBool(camera_.motion_active);
    w.WriteBool(camera_.motion_paused);
    w.WritePod(camera_.from_x);
    w.WritePod(camera_.from_y);
    w.WritePod(camera_.from_z);
    w.WritePod(camera_.to_x);
    w.WritePod(camera_.to_y);
    w.WritePod(camera_.to_z);
    w.WritePod(camera_.elapsed_ms);
    w.WritePod(camera_.duration_ms);
    w.WritePod(camera_.ease);

    // 6. Snow particle layers
    w.WritePod<uint32_t>(kMaxSnowLayers);
    for (const auto& layer : snow_) {
        w.WriteBool(layer.configured);
        w.WriteBool(layer.active);
        w.WriteBool(layer.stopping);
        w.WritePod(layer.params);
        w.WritePod(layer.layer_alpha);
        w.WritePod(layer.fade_elapsed_ms);
        w.WritePod(layer.fade_duration_ms);
        w.WritePod(layer.time_sec);
    }

    // 7. Text buffers (slots 0..31)
    std::vector<int32_t> active_texts;
    for (int32_t slot = 0; std::cmp_less(slot, kMaxTextBuffers); ++slot) {
        const TextBuffer* tb = text_.GetBuffer(slot);
        if (tb != nullptr && (tb->width > 0 || tb->height > 0 || !tb->raw_utf8.empty())) {
            active_texts.push_back(slot);
        }
    }
    w.WritePod<uint32_t>(static_cast<uint32_t>(active_texts.size()));
    for (int32_t slot : active_texts) {
        const auto& tb = *text_.GetBuffer(slot);
        w.WritePod(slot);
        w.WritePod(tb.width);
        w.WritePod(tb.height);
        w.WritePod(tb.cursor_x);
        w.WritePod(tb.cursor_y);
        w.WritePod(tb.margin_left);
        w.WritePod(tb.margin_right);
        w.WritePod(tb.margin_top);
        w.WritePod(tb.margin_bottom);
        w.WritePod(tb.align);
        w.WritePod(tb.fg_color_id);
        w.WritePod(tb.outline_color_id);
        w.WritePod(tb.shadow_color_id);
        w.WritePod(tb.fg_color);
        w.WritePod(tb.outline_color);
        w.WritePod(tb.shadow_color);
        w.WritePod(tb.main_px);
        w.WritePod(tb.ruby_px);
        w.WritePod(tb.outline_main_px);
        w.WritePod(tb.outline_ruby_px);
        w.WritePod(tb.shadow_dist_px);
        w.WritePod(tb.char_space_px);
        w.WritePod(tb.line_space_px);
        w.WritePod(tb.format_line_pitch);
        w.WriteBool(tb.outline_enabled);
        w.WriteBool(tb.shadow_enabled);
        w.WritePod(tb.speed);
        w.WriteBool(tb.paused);
        w.WriteBool(tb.instant_skip);
        w.WritePod(tb.revealed_progress);
        std::vector<uint32_t> kinsoku_sorted(tb.kinsoku.begin(), tb.kinsoku.end());
        std::ranges::sort(kinsoku_sorted);
        w.WritePod<uint32_t>(static_cast<uint32_t>(kinsoku_sorted.size()));
        for (uint32_t cp : kinsoku_sorted) {
            w.WritePod(cp);
        }
        w.WriteString(tb.raw_utf8);
    }

    // 8. Cursor state
    w.WritePod(cursor_id_);
    w.WriteBool(cursor_visible_);

    return std::move(w).Take();
}

bool SceneState::RestoreSceneState(std::span<const uint8_t> blob) {
    if (blob.empty()) {
        return true;
    }

    BinaryReader r(blob);
    char magic[4] = {};
    uint32_t version = 0;
    if (!r.ReadBytes(magic, sizeof(magic)) ||
        std::memcmp(magic, kSceneSnapMagic, sizeof(kSceneSnapMagic)) != 0 || !r.ReadPod(version) ||
        version < 1U || version > kSceneSnapVersion) {
        return false;
    }

    // 1. Palette
    uint32_t pal_count = 0;
    if (!r.ReadPod(pal_count) || pal_count > 65536U) {
        return false;
    }
    std::unordered_map<int32_t, ColorRgba> new_palette;
    new_palette.reserve(pal_count);
    for (uint32_t i = 0; i < pal_count; ++i) {
        int32_t id = 0;
        ColorRgba c{};
        if (!r.ReadPod(id) || !r.ReadPod(c.r) || !r.ReadPod(c.g) || !r.ReadPod(c.b) ||
            !r.ReadPod(c.a)) {
            return false;
        }
        new_palette[id] = c;
    }

    // 2. Graph slots
    uint32_t g_count = 0;
    if (!r.ReadPod(g_count) || g_count > 65536U) {
        return false;
    }
    std::unordered_map<int32_t, GraphSlot> new_graphs;
    new_graphs.reserve(g_count);
    for (uint32_t i = 0; i < g_count; ++i) {
        int32_t slot = 0;
        GraphSlot gs{};
        if (!r.ReadPod(slot) || !r.ReadString(gs.canonical_key) || !r.ReadPod(gs.r) ||
            !r.ReadPod(gs.g) || !r.ReadPod(gs.b)) {
            return false;
        }
        new_graphs.emplace(slot, std::move(gs));
    }

    // 3. Parts slots
    uint32_t p_count = 0;
    if (!r.ReadPod(p_count) || p_count > 65536U) {
        return false;
    }
    std::unordered_map<int32_t, PartsSlot> new_parts;
    new_parts.reserve(p_count);
    for (uint32_t i = 0; i < p_count; ++i) {
        int32_t slot = 0;
        PartsSlot ps{};
        if (!r.ReadPod(slot) || !r.ReadString(ps.canonical_key) ||
            !r.ReadPod(ps.target_graph_slot) || !r.ReadPod(ps.current_frame) ||
            !r.ReadPod(ps.prev_frame) || !r.ReadPod(ps.r) || !r.ReadPod(ps.g) || !r.ReadPod(ps.b) ||
            !r.ReadBool(ps.motion_active) || !r.ReadBool(ps.motion_paused) ||
            !r.ReadPod(ps.motion_elapsed_ms) || !r.ReadPod(ps.motion_duration_ms)) {
            return false;
        }
        new_parts.emplace(slot, std::move(ps));
    }

    // 4. Primitives
    std::vector<Primitive> new_prims(kMaxPrimitives);
    auto& root = new_prims[0];
    root.kind = PrimKind::kGroup;
    root.parent_id = -1;
    uint32_t root_child_count = 0;
    if (!r.ReadBool(root.visible) || !r.ReadPod(root.alpha) || !r.ReadPod(root.x) ||
        !r.ReadPod(root.y) || !r.ReadPod(root_child_count) || root_child_count > kMaxPrimitives) {
        return false;
    }
    root.children.reserve(root_child_count);
    for (uint32_t i = 0; i < root_child_count; ++i) {
        int32_t child = 0;
        if (!r.ReadPod(child)) {
            return false;
        }
        if (ValidPrim(child)) {
            root.children.push_back(child);
        }
    }

    uint32_t prim_count = 0;
    if (!r.ReadPod(prim_count) || prim_count > kMaxPrimitives) {
        return false;
    }
    for (uint32_t i = 0; i < prim_count; ++i) {
        int32_t id = 0;
        uint8_t kind_raw = 0;
        int32_t blend_raw = 0;
        uint32_t child_count = 0;
        if (!r.ReadPod(id) || !ValidPrim(id)) {
            return false;
        }
        auto& p = new_prims[static_cast<size_t>(id)];
        if (!r.ReadPod(kind_raw) || !r.ReadBool(p.visible) || !r.ReadBool(p.hit_enabled) ||
            !r.ReadBool(p.motion_paused) || !r.ReadPod(p.parent_id) || !r.ReadPod(p.slot_id) ||
            !r.ReadPod(p.x) || !r.ReadPod(p.y) || !r.ReadPod(p.w) || !r.ReadPod(p.h) ||
            !r.ReadPod(p.u) || !r.ReadPod(p.v) || !r.ReadPod(p.ox) || !r.ReadPod(p.oy) ||
            !r.ReadPod(p.z) || !r.ReadPod(p.rot_deg10) || !r.ReadPod(p.scale_x_1000) ||
            !r.ReadPod(p.scale_y_1000) || !r.ReadPod(p.alpha) || !r.ReadPod(blend_raw) ||
            !r.ReadPod(child_count) || child_count > kMaxPrimitives) {
            return false;
        }
        p.kind = (kind_raw <= static_cast<uint8_t>(PrimKind::kGroup))
                     ? static_cast<PrimKind>(kind_raw)
                     : PrimKind::kNull;
        p.blend = (blend_raw == static_cast<int32_t>(BlendMode::kAdditive)) ? BlendMode::kAdditive
                                                                            : BlendMode::kNormal;
        if (p.parent_id != -1 && !ValidNode(p.parent_id)) {
            p.parent_id = -1;
        }
        p.children.reserve(child_count);
        for (uint32_t c = 0; c < child_count; ++c) {
            int32_t child = 0;
            if (!r.ReadPod(child)) {
                return false;
            }
            if (ValidPrim(child)) {
                p.children.push_back(child);
            }
        }
        if (!r.ReadMotion(p.motion_alpha) || !r.ReadMotion(p.motion_move) ||
            !r.ReadMotion(p.motion_rot) || !r.ReadMotion(p.motion_scale) ||
            !r.ReadMotion(p.motion_z) || !r.ReadBool(p.anim_active)) {
            return false;
        }
        if (version == 1U) {
            int32_t legacy_p1 = 0;
            int32_t legacy_p2 = 0;
            int32_t legacy_p3 = 0;
            if (!r.ReadPod(legacy_p1) || !r.ReadPod(legacy_p2) || !r.ReadPod(legacy_p3) ||
                !r.ReadPod(p.anim_elapsed_ms)) {
                return false;
            }
        } else {
            uint32_t anim_idx_raw = 0;
            uint32_t anim_frame_count = 0;
            if (!r.ReadBool(p.anim_loop) || !r.ReadPod(anim_idx_raw) ||
                !r.ReadPod(p.anim_elapsed_ms) || !r.ReadPod(anim_frame_count) ||
                anim_frame_count > 1024U) {
                return false;
            }
            p.anim_index = anim_idx_raw;
            p.anim_frames.resize(anim_frame_count);
            for (uint32_t f = 0; f < anim_frame_count; ++f) {
                if (!r.ReadPod(p.anim_frames[f].graph_slot) ||
                    !r.ReadPod(p.anim_frames[f].duration_ms)) {
                    return false;
                }
            }
        }
    }

    // 5. Camera
    V3dCameraState new_cam{};
    if (!r.ReadPod(new_cam.x) || !r.ReadPod(new_cam.y) || !r.ReadPod(new_cam.z) ||
        !r.ReadBool(new_cam.motion_active) || !r.ReadBool(new_cam.motion_paused) ||
        !r.ReadPod(new_cam.from_x) || !r.ReadPod(new_cam.from_y) || !r.ReadPod(new_cam.from_z) ||
        !r.ReadPod(new_cam.to_x) || !r.ReadPod(new_cam.to_y) || !r.ReadPod(new_cam.to_z) ||
        !r.ReadPod(new_cam.elapsed_ms) || !r.ReadPod(new_cam.duration_ms) ||
        !r.ReadPod(new_cam.ease)) {
        return false;
    }

    // 6. Snow layers
    uint32_t snow_count = 0;
    if (!r.ReadPod(snow_count) || snow_count > 16U) {
        return false;
    }
    std::array<SnowLayerState, kMaxSnowLayers> new_snow{};
    for (uint32_t i = 0; i < snow_count; ++i) {
        SnowLayerState layer{};
        if (!r.ReadBool(layer.configured) || !r.ReadBool(layer.active) ||
            !r.ReadBool(layer.stopping) || !r.ReadPod(layer.params) ||
            !r.ReadPod(layer.layer_alpha) || !r.ReadPod(layer.fade_elapsed_ms) ||
            !r.ReadPod(layer.fade_duration_ms) || !r.ReadPod(layer.time_sec)) {
            return false;
        }
        if (i < kMaxSnowLayers) {
            new_snow[i] = std::move(layer);
        }
    }

    // 7. Text buffers
    uint32_t text_count = 0;
    if (!r.ReadPod(text_count) || text_count > kMaxTextBuffers) {
        return false;
    }
    std::vector<std::pair<int32_t, TextBuffer>> new_texts;
    new_texts.reserve(text_count);
    for (uint32_t i = 0; i < text_count; ++i) {
        int32_t slot = 0;
        TextBuffer tb{};
        uint32_t k_count = 0;
        if (!r.ReadPod(slot) || slot < 0 || !std::cmp_less(slot, kMaxTextBuffers) ||
            !r.ReadPod(tb.width) || !r.ReadPod(tb.height) || !r.ReadPod(tb.cursor_x) ||
            !r.ReadPod(tb.cursor_y) || !r.ReadPod(tb.margin_left) || !r.ReadPod(tb.margin_right) ||
            !r.ReadPod(tb.margin_top) || !r.ReadPod(tb.margin_bottom) || !r.ReadPod(tb.align) ||
            !r.ReadPod(tb.fg_color_id) || !r.ReadPod(tb.outline_color_id) ||
            !r.ReadPod(tb.shadow_color_id) || !r.ReadPod(tb.fg_color) ||
            !r.ReadPod(tb.outline_color) || !r.ReadPod(tb.shadow_color) || !r.ReadPod(tb.main_px) ||
            !r.ReadPod(tb.ruby_px) || !r.ReadPod(tb.outline_main_px) ||
            !r.ReadPod(tb.outline_ruby_px) || !r.ReadPod(tb.shadow_dist_px) ||
            !r.ReadPod(tb.char_space_px) || !r.ReadPod(tb.line_space_px)) {
            return false;
        }
        if (version >= 3U) {
            if (!r.ReadPod(tb.format_line_pitch)) {
                return false;
            }
        } else {
            // Backward compat for v1.0 (WESC v2) saves: clear legacy margin_top=56 hack on
            // dialogue slots and upgrade smoothly to format_line_pitch=56.
            if (tb.main_px == 42 && tb.ruby_px == 19 && tb.margin_top == 56) {
                tb.margin_top = 0;
                tb.margin_right = 0;
                tb.format_line_pitch = 56;
            } else {
                tb.format_line_pitch = 0;
            }
        }
        if (!r.ReadBool(tb.outline_enabled) || !r.ReadBool(tb.shadow_enabled) ||
            !r.ReadPod(tb.speed) || !r.ReadBool(tb.paused) || !r.ReadBool(tb.instant_skip) ||
            !r.ReadPod(tb.revealed_progress) || !r.ReadPod(k_count) || k_count > 4096U) {
            return false;
        }
        tb.kinsoku.reserve(k_count);
        for (uint32_t k = 0; k < k_count; ++k) {
            uint32_t cp = 0;
            if (!r.ReadPod(cp)) {
                return false;
            }
            tb.kinsoku.insert(cp);
        }
        if (!r.ReadString(tb.raw_utf8)) {
            return false;
        }
        new_texts.emplace_back(slot, std::move(tb));
    }

    // 8. Cursor state
    int32_t new_cursor_id = 0;
    bool new_cursor_visible = true;
    if (!r.ReadPod(new_cursor_id) || !r.ReadBool(new_cursor_visible)) {
        return false;
    }

    // Commit parsed snapshot atomically and rehydrate GPU/decoded resources from VFS.
    palette_ = std::move(new_palette);
    graphs_ = std::move(new_graphs);
    parts_ = std::move(new_parts);
    prims_ = std::move(new_prims);
    camera_ = new_cam;
    snow_ = std::move(new_snow);
    dissolve_ = DissolveState{};
    video_active_ = false;
    cursor_id_ = new_cursor_id;
    cursor_visible_ = new_cursor_visible;

    if (vfs_ != nullptr) {
        for (auto& [slot, gs] : graphs_) {
            if (!gs.canonical_key.empty() && !gs.canonical_key.starts_with("__thumb_")) {
                gs.image = image_cache_.GetOrDecode(*vfs_, gs.canonical_key, 0);
            }
        }
        for (auto& [slot, ps] : parts_) {
            if (!ps.canonical_key.empty()) {
                ps.current_image = image_cache_.GetOrDecode(
                    *vfs_, ps.canonical_key, static_cast<uint16_t>(ps.current_frame));
                if (ps.motion_active) {
                    ps.prev_image = image_cache_.GetOrDecode(*vfs_, ps.canonical_key,
                                                             static_cast<uint16_t>(ps.prev_frame));
                }
            }
        }
    }

    for (auto& layer : snow_) {
        if (layer.configured || layer.active) {
            InitSnowParticles(layer);
        }
    }

    text_.ResetForRestore();
    for (const auto& [id, c] : palette_) {
        text_.SetPaletteColor(id, c);
    }
    for (const auto& [slot, tb] : new_texts) {
        text_.RestoreBufferState(slot, tb);
    }

    dirty_ = true;
    return true;
}

}  // namespace we
