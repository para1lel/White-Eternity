#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "we/render/image_decoder.h"
#include "we/render/text_renderer.h"
#include "we/subsystems.h"
#include "we/types.h"
#include "we/vfs.h"

namespace we {

enum class PrimKind : uint8_t {
    kNull = 0,
    kSprite = 1,
    kParts = 2,
    kText = 3,
    kTile = 4,
    kSnow = 5,
    kGroup = 6,
};

struct MotionChannel {
    bool active = false;
    float from_a = 0.0F;
    float to_a = 0.0F;
    float from_b = 0.0F;
    float to_b = 0.0F;
    int32_t elapsed_ms = 0;
    int32_t duration_ms = 0;
    int32_t ease =
        1;  // Exe 0x423154: 1=linear, 2=in, 3=out, 4=in-out, 5=out-in; alpha: 0=lin,1=step
    int32_t ignore_skip = 0;  // Exe [ch+0x5]: non-zero ignores negative Ctrl-skip dt (NEVER loops!)
};

struct AnimFrame {
    int32_t graph_slot = 0;
    int32_t duration_ms = 0;
};

struct Primitive {
    PrimKind kind = PrimKind::kNull;
    bool visible = true;
    bool hit_enabled = false;
    bool motion_paused = false;

    int32_t parent_id = -1;  // -1 = detached; 0 = root group; 1..4095 = parent prim
    std::vector<int32_t> children;

    int32_t slot_id = -1;  // graph_slot, parts_slot, text_slot, color_id, or snow_id
    int32_t x = 0;
    int32_t y = 0;
    int32_t w = 0;
    int32_t h = 0;
    int32_t u = 0;
    int32_t v = 0;
    int32_t ox = 0;
    int32_t oy = 0;
    int32_t z = 0;
    int32_t rot_deg10 = 0;
    int32_t scale_x_1000 = 1000;
    int32_t scale_y_1000 = 1000;
    int32_t alpha = 255;
    BlendMode blend = BlendMode::kNormal;

    MotionChannel motion_alpha;
    MotionChannel motion_move;
    MotionChannel motion_rot;
    MotionChannel motion_scale;
    MotionChannel motion_z;

    bool anim_active = false;
    bool anim_loop = false;
    size_t anim_index = 0;
    int32_t anim_elapsed_ms = 0;
    std::vector<AnimFrame> anim_frames;
};

struct GraphSlot {
    std::string canonical_key;
    int32_t r = 100;  // 100 = 1.0x neutral tint (0..200)
    int32_t g = 100;
    int32_t b = 100;
    std::shared_ptr<const DecodedImage> image;
};

struct PartsSlot {
    std::string canonical_key;
    int32_t target_graph_slot = -1;  // GraphSlot synced by PartsAssign(parts_slot, graph_slot)
    int32_t current_frame = 0;
    int32_t prev_frame = 0;
    int32_t r = 100;
    int32_t g = 100;
    int32_t b = 100;
    bool motion_active = false;
    bool motion_paused = false;
    int32_t motion_elapsed_ms = 0;
    int32_t motion_duration_ms = 0;
    std::shared_ptr<const DecodedImage> current_image;
    std::shared_ptr<const DecodedImage> prev_image;
};

struct SnowParticle {
    float x = 0.0F;
    float y = 0.0F;
    float vx = 0.0F;
    float vy = 0.0F;
    float size = 16.0F;
    float alpha = 1.0F;
    float phase = 0.0F;
    float sway_amp = 20.0F;
    float sway_freq = 1.5F;
};

struct SnowLayerState {
    bool configured = false;
    bool active = false;
    bool stopping = false;
    SnowParams params{};
    float layer_alpha = 0.0F;
    int32_t fade_elapsed_ms = 0;
    int32_t fade_duration_ms = 0;
    float time_sec = 0.0F;
    std::vector<SnowParticle> particles;
};

struct DissolveState {
    // Verified WhiteEternity_FHD.exe 0x43a010 / 0x436fc0 / 0x437520:
    // 0 = off, 1 = held solid color curtain (alpha 1.0, does NOT block DissolveWait),
    // 2 = fade-out from held curtain (1.0 -> 0.0 -> 0),
    // 3 = fade-to-color curtain (0.0 -> 1.0 -> holds at mode 1!),
    // 4 = hard mask wipe, 5 = soft-feathered mask wipe, 6 = crossfade (no mask).
    int32_t mode = 0;
    bool active = false;  // true iff mode >= 2
    bool snapshot_pending = false;
    DissolveParams params{};
    ColorRgba curtain_color{.r = 0, .g = 0, .b = 0, .a = 255};
    int32_t elapsed_ms = 0;
    float progress = 0.0F;  // 0.0 -> 1.0
    float feather = 0.15F;
    std::shared_ptr<const DecodedImage> mask_image;
};

struct V3dCameraState {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    bool motion_active = false;
    bool motion_paused = false;
    float from_x = 0.0F;
    float from_y = 0.0F;
    float from_z = 0.0F;
    float to_x = 0.0F;
    float to_y = 0.0F;
    float to_z = 0.0F;
    int32_t elapsed_ms = 0;
    int32_t duration_ms = 0;
    int32_t ease = 0;
};

// Expression/parts patch composited onto a parent body sprite at internal alpha = 1.0 BEFORE
// applying the primitive's alpha once (preventing 2a - a^2 double-blended face rectangles and
// 25% blank-head bleed-through during PartsMotion crossfades).
struct PartsOverlay {
    int32_t slot_id = -1;
    int32_t frame_index = 0;
    int32_t prev_frame_index = -1;
    float parts_blend = 1.0F;
    float offset_x = 0.0F;
    float offset_y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
    float prev_offset_x = 0.0F;
    float prev_offset_y = 0.0F;
    float prev_width = 0.0F;
    float prev_height = 0.0F;
    float tint_r = 1.0F;
    float tint_g = 1.0F;
    float tint_b = 1.0F;
    std::string asset_key;
    std::shared_ptr<const DecodedImage> image;
    std::shared_ptr<const DecodedImage> prev_image;
};

// Flattened draw command produced by SceneState::BuildDrawList() for GLES3 or host tests.
struct RenderCommand {
    PrimKind kind = PrimKind::kNull;
    int32_t prim_id = 0;
    int32_t slot_id = -1;
    int32_t frame_index = 0;
    int32_t prev_frame_index = -1;
    float parts_blend = 1.0F;
    float x = 0.0F;
    float y = 0.0F;
    float w = 0.0F;
    float h = 0.0F;
    float u = 0.0F;
    float v = 0.0F;
    float ox = 0.0F;
    float oy = 0.0F;
    float rot_deg = 0.0F;
    float scale_x = 1.0F;
    float scale_y = 1.0F;
    float alpha = 1.0F;
    float tint_r = 1.0F;
    float tint_g = 1.0F;
    float tint_b = 1.0F;
    ColorRgba tile_color{.r = 0, .g = 0, .b = 0, .a = 255};
    BlendMode blend = BlendMode::kNormal;
    bool is_movie_slot = false;
    std::string asset_key;
    std::shared_ptr<const DecodedImage> image;
    std::shared_ptr<const DecodedImage> prev_image;
    std::vector<PartsOverlay> parts_overlays;
};

// Full FVP IRenderBackend implementation (host-testable + driven by GlesRenderer on Android).
class SceneState final : public IRenderBackend {
   public:
    using ThumbnailCallback = std::function<SaveThumbnail(uint32_t, uint32_t)>;

    explicit SceneState(const LayeredVfs* vfs = nullptr,
                        size_t image_cache_bytes = 256ULL * 1024 * 1024);

    void SetVfs(const LayeredVfs* vfs) noexcept { vfs_ = vfs; }
    void SetThumbnailCallback(ThumbnailCallback cb) { thumbnail_cb_ = std::move(cb); }
    void SetVideoFrameActive(bool active) noexcept;
    void TrimMemory(size_t target_bytes) noexcept { image_cache_.TrimToBytes(target_bytes); }

    // Fast-forward turbo optimization: defer WebP/Zstd/FreeType decoding for skipped throwaway
    // scenes, then materialize ONLY the final visible primitives right before GPU presentation.
    void SetDeferImageDecode(bool defer);
    [[nodiscard]] bool IsImageDecodeDeferred() const noexcept { return defer_decode_; }
    void MaterializeDeferredResources();

    [[nodiscard]] bool NeedsRedraw() const noexcept { return dirty_ || HasActiveAnimations(); }
    void ClearRedrawFlag() noexcept { dirty_ = false; }

    [[nodiscard]] TextRenderer& Text() noexcept { return text_; }
    [[nodiscard]] const TextRenderer& Text() const noexcept { return text_; }
    [[nodiscard]] ImageLruCache& ImageCache() noexcept { return image_cache_; }
    [[nodiscard]] const ImageLruCache& ImageCache() const noexcept { return image_cache_; }
    [[nodiscard]] const DissolveState& Dissolve() const noexcept { return dissolve_; }
    [[nodiscard]] DissolveState& MutableDissolve() noexcept { return dissolve_; }
    [[nodiscard]] const V3dCameraState& Camera() const noexcept { return camera_; }
    [[nodiscard]] const SnowLayerState& SnowLayer(uint32_t idx) const noexcept {
        return snow_[idx < kMaxSnowLayers ? idx : 0];
    }
    [[nodiscard]] const Primitive* GetPrimitive(int32_t prim_id) const noexcept;
    [[nodiscard]] const GraphSlot* GetGraphSlot(int32_t slot) const noexcept;
    [[nodiscard]] const PartsSlot* GetPartsSlot(int32_t slot) const noexcept;

    [[nodiscard]] std::vector<RenderCommand> BuildDrawList() const;

    // ---- IRenderBackend implementation ----
    void TickAnimations(int32_t dt_ms) override;
    [[nodiscard]] bool HasActiveAnimations() const override;

    void ColorSet(int32_t color_id, ColorRgba color) override;

    void GraphLoad(int32_t slot, std::string_view raw_cp932_path) override;
    void GraphLoadRgba(int32_t slot, int32_t width, int32_t height,
                       std::span<const uint8_t> rgba) override;
    void GraphRgb(int32_t slot, int32_t r, int32_t g, int32_t b) override;

    void PartsLoad(int32_t slot, std::string_view raw_cp932_path) override;
    void PartsAssign(int32_t parts_slot, int32_t graph_slot) override;
    void PartsSelect(int32_t parts_slot, int32_t frame_idx) override;
    void PartsRgb(int32_t parts_slot, int32_t r, int32_t g, int32_t b) override;
    void PartsMotion(int32_t parts_slot, int32_t frame_idx, int32_t fade_ms) override;
    void PartsMotionPause(int32_t parts_slot, bool pause) override;
    void PartsMotionStop(int32_t parts_slot) override;
    [[nodiscard]] bool PartsMotionTest(int32_t parts_slot) const override;

    void PrimSetNull(int32_t prim_id) override;
    void PrimSetDraw(int32_t prim_id, bool visible) override;
    void PrimSetAlpha(int32_t prim_id, int32_t alpha) override;
    void PrimSetBlend(int32_t prim_id, BlendMode mode) override;
    void PrimSetXY(int32_t prim_id, int32_t x, int32_t y) override;
    void PrimSetWH(int32_t prim_id, int32_t w, int32_t h) override;
    void PrimSetUV(int32_t prim_id, int32_t u, int32_t v) override;
    void PrimSetOP(int32_t prim_id, int32_t ox, int32_t oy) override;
    void PrimSetZ(int32_t prim_id, int32_t z) override;
    void PrimSetRS(int32_t prim_id, int32_t rot_deg10, int32_t scale_1000) override;
    void PrimSetRS2(int32_t prim_id, int32_t rot_deg10, int32_t sx_1000, int32_t sy_1000) override;
    void PrimSetSprt(int32_t prim_id, int32_t graph_slot, int32_t x, int32_t y) override;
    void PrimSetText(int32_t prim_id, int32_t text_slot, int32_t x, int32_t y) override;
    void PrimSetTile(int32_t prim_id, int32_t color_id, int32_t x, int32_t y, int32_t w,
                     int32_t h) override;
    void PrimSetSnow(int32_t prim_id, int32_t snow_id, int32_t x, int32_t y) override;
    void PrimGroupIn(int32_t prim_id, int32_t parent_id) override;
    void PrimGroupOut(int32_t prim_id) override;
    void PrimExitGroup(int32_t prim_id) override;
    void PrimGroupMove(int32_t prim_id, int32_t target_parent_id) override;
    [[nodiscard]] bool PrimHit(int32_t prim_id, bool ignore_self_draw, int32_t curs_x,
                               int32_t curs_y) const override;

    void MotionAlpha(int32_t prim_id, int32_t from_a, int32_t to_a, int32_t dur_ms, int32_t ease,
                     int32_t loop) override;
    void MotionAlphaStop(int32_t prim_id) override;
    [[nodiscard]] bool MotionAlphaTest(int32_t prim_id) const override;

    void MotionAnim(int32_t prim_id, int32_t p1, int32_t p2, int32_t p3) override;
    void MotionAnimStop(int32_t prim_id) override;
    [[nodiscard]] bool MotionAnimTest(int32_t prim_id) const override;

    void MotionMove(int32_t prim_id, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t dur_ms,
                    int32_t ease, int32_t loop) override;
    void MotionMoveStop(int32_t prim_id) override;
    [[nodiscard]] bool MotionMoveTest(int32_t prim_id) const override;

    void MotionMoveR(int32_t prim_id, int32_t from_r, int32_t to_r, int32_t dur_ms, int32_t ease,
                     int32_t loop) override;
    void MotionMoveRStop(int32_t prim_id) override;
    [[nodiscard]] bool MotionMoveRTest(int32_t prim_id) const override;

    void MotionMoveS2(int32_t prim_id, int32_t from_sx, int32_t to_sx, int32_t from_sy,
                      int32_t to_sy, int32_t dur_ms, int32_t ease, int32_t loop) override;
    void MotionMoveS2Stop(int32_t prim_id) override;
    [[nodiscard]] bool MotionMoveS2Test(int32_t prim_id) const override;

    void MotionMoveZ(int32_t prim_id, int32_t from_z, int32_t to_z, int32_t dur_ms, int32_t ease,
                     int32_t loop) override;
    void MotionMoveZStop(int32_t prim_id) override;
    [[nodiscard]] bool MotionMoveZTest(int32_t prim_id) const override;

    void MotionPause(int32_t prim_id, bool pause) override;

    void DissolveStart(const DissolveParams& params) override;
    [[nodiscard]] bool IsDissolveActive() const override { return dissolve_.mode >= 2; }
    void DissolveFinish() override;

    void SnowConfigure(const SnowParams& params) override;
    void SnowStart(int32_t snow_id, int32_t fade_ms) override;
    void SnowStop(int32_t snow_id, int32_t fade_ms) override;

    void V3DSet(int32_t x, int32_t y, int32_t z) override;
    void V3DMotion(int32_t x, int32_t y, int32_t z, int32_t dur_ms, int32_t ease,
                   int32_t flags) override;
    void V3DMotionPause(bool pause) override;
    void V3DMotionStop() override;
    [[nodiscard]] bool V3DMotionTest() const override { return camera_.motion_active; }

    void GaijiLoad(std::string_view utf8_char, int32_t font_size,
                   std::string_view raw_cp932_path) override;
    void TextBuff(int32_t slot, int32_t w, int32_t h) override;
    void TextClear(int32_t slot) override;
    void TextColor(int32_t slot, int32_t fg_id, int32_t outline_id, int32_t shadow_id) override;
    void TextFont(int32_t slot, int32_t font_idx, int32_t bold) override;
    [[nodiscard]] int32_t TextFontCount() const override { return text_.TextFontCount(); }
    [[nodiscard]] int32_t TextFontGet() const override { return text_.TextFontGet(); }
    [[nodiscard]] std::string TextFontName(int32_t font_idx) const override {
        return std::string(text_.TextFontName(font_idx));
    }
    void TextFontSet(int32_t font_idx) override;
    void TextFormat(int32_t slot, int32_t p1, int32_t p2, int32_t p3, int32_t p4, int32_t p5,
                    int32_t p6) override;
    void TextFunction(int32_t slot, int32_t mode, int32_t outline_en, int32_t shadow_en) override;
    void TextOutSize(int32_t slot, int32_t main_px, int32_t ruby_px) override;
    void TextPause(int32_t slot, bool pause) override;
    void TextPos(int32_t slot, int32_t x, int32_t y) override;
    void TextPrint(int32_t slot, std::string_view decoded_utf8) override;
    void TextRepaint() override;
    void TextShadowDist(int32_t slot, int32_t dist_px) override;
    void TextSize(int32_t slot, int32_t main_px, int32_t ruby_px) override;
    void TextSkip(int32_t slot, bool instant) override;
    void TextSpace(int32_t slot, int32_t char_px, int32_t line_px) override;
    void TextSpeed(int32_t slot, int32_t speed) override;
    void TextSuspendChr(int32_t slot, std::string_view kinsoku_utf8) override;
    [[nodiscard]] bool TextTest(int32_t slot) const override { return text_.TextTest(slot); }

    void LipAnim(int32_t p0, int32_t p1, int32_t p2, int32_t p3, int32_t p4, int32_t p5, int32_t p6,
                 int32_t p7) override;
    void LipSync(int32_t p0, int32_t p1) override;

    [[nodiscard]] SaveThumbnail CaptureThumbnail(uint32_t w, uint32_t h) override;
    [[nodiscard]] std::vector<uint8_t> SerializeSceneState() const override;
    bool RestoreSceneState(std::span<const uint8_t> blob) override;
    void CursorChange(int32_t cursor_id) override;
    void CursorMove(int32_t x, int32_t y, int32_t mode) override;
    void CursorShow(bool show) override;
    [[nodiscard]] int32_t WindowMode(int32_t mode) override;

   private:
    const LayeredVfs* vfs_ = nullptr;
    ImageLruCache image_cache_;
    TextRenderer text_;
    ThumbnailCallback thumbnail_cb_;

    std::vector<Primitive> prims_;
    std::unordered_map<int32_t, GraphSlot> graphs_;
    std::unordered_map<int32_t, PartsSlot> parts_;
    std::unordered_map<int32_t, ColorRgba> palette_;
    std::array<SnowLayerState, kMaxSnowLayers> snow_;
    DissolveState dissolve_;
    V3dCameraState camera_;

    bool dirty_ = true;
    bool video_active_ = false;
    bool defer_decode_ = false;
    uint64_t thumb_gen_ = 0;
    int32_t cursor_id_ = 0;
    bool cursor_visible_ = true;

    [[nodiscard]] static bool ValidPrim(int32_t prim_id) noexcept {
        return prim_id > 0 && std::cmp_less(prim_id, kMaxPrimitives);
    }

    [[nodiscard]] static bool ValidNode(int32_t node_id) noexcept {
        return node_id >= 0 && std::cmp_less(node_id, kMaxPrimitives);
    }

    void DetachFromParent(int32_t prim_id);
    void ApplyAnimFrame(Primitive& target, int32_t src_prim_id) noexcept;
    [[nodiscard]] bool IsAncestor(int32_t candidate_ancestor, int32_t node_id) const noexcept;
    void EmitPrimRecursive(int32_t prim_id, float parent_x, float parent_y, float parent_alpha,
                           int depth, std::vector<RenderCommand>& out) const;
    [[nodiscard]] bool HitTestSubtree(int32_t prim_id, bool ignore_self_draw, float parent_x,
                                      float parent_y, int32_t curs_x, int32_t curs_y,
                                      int depth) const noexcept;
    [[nodiscard]] static float ApplyEase(float t, int32_t ease) noexcept;
    static bool StepChannel(MotionChannel& ch, int32_t dt_ms, bool is_alpha, float& out_a,
                            float& out_b);
    void InitSnowParticles(SnowLayerState& layer);
    void MaterializeSubtree(int32_t prim_id, int depth);
};

}  // namespace we
