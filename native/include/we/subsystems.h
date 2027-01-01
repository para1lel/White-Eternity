#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "we/types.h"

namespace we {

// -----------------------------------------------------------------------------
// Input bit indices (verified against WhiteEternity_FHD.exe 0x442490 & 0x442f55)
// Tested by HCB scripts via opcode 0x1f BITTEST(mask, bit_idx).
// -----------------------------------------------------------------------------
enum class InputBit : uint8_t {
    kShift = 0,
    kCtrl = 1,     // Fast-forward skip; also negates dt in main loop
    kConfirm = 2,  // Synthetic confirm (kMouseLeft | kReturn) per WhiteEternity_FHD.exe 0x44169e
    kCancel = 3,   // Synthetic cancel (kMouseRight | kEscape) per WhiteEternity_FHD.exe 0x4416ad
    kMouseLeft = 4,
    kMouseRight = 5,
    kEscape = 6,
    kReturn = 7,
    kSpace = 8,
    kUp = 9,
    kDown = 10,
    kLeft = 11,
    kRight = 12,
    kF1 = 13,
    kF2 = 14,
    kF3 = 15,
    kF4 = 16,
    kF5 = 17,
    kF6 = 18,
    kF7 = 19,
    kF8 = 20,
    kF9 = 21,
    kF10 = 22,
    kF11 = 23,
    kF12 = 24,
    kTab = 25,
};

[[nodiscard]] constexpr uint32_t InputBitMask(InputBit bit) noexcept {
    return uint32_t{1} << static_cast<uint8_t>(bit);
}

// Reserved sprite slot ID bound to the active Movie video texture (PrimSetSprt(292, -2, 0, 0)).
inline constexpr int32_t kMovieSpriteSlot = -2;
// Sentinel passed to Motion* syscalls when HCB passes Null (push0) meaning "keep current prim
// value".
inline constexpr int32_t kMotionKeepCurrent = INT32_MIN;
inline constexpr uint32_t kMaxTextBuffers = 32;
inline constexpr uint32_t kMaxSnowLayers = 2;

enum class BlendMode : int32_t {
    kNormal = 0,    // SRC_ALPHA, INV_SRC_ALPHA
    kAdditive = 1,  // SRC_ALPHA, ONE
};

enum class AudioCategory : int32_t {
    kVoice = 0,
    kBgm = 1,
    kSe = 2,
    kSeEnv = 3,
    kSeSys = 4,
};

struct SnowParams {
    int32_t snow_id = 0;
    int32_t graph_slot = 0;
    int32_t count = 0;
    int32_t p3 = 0;
    int32_t p4 = 0;
    int32_t p5 = 0;
    int32_t p6 = 0;
    int32_t p7 = 0;
    int32_t p8 = 0;
    int32_t p9 = 0;
    int32_t p10 = 0;
    int32_t p11 = 0;
    int32_t p12 = 0;
    int32_t p13 = 0;
    int32_t p14 = 0;
    int32_t p15 = 0;
    int32_t p16 = 0;
    int32_t p17 = 0;
};

struct DissolveParams {
    int32_t type = 0;
    std::string mask_path_cp932;  // Raw CP932 key (e.g. "graph/diss00") or empty
    int32_t duration_ms = 0;
    int32_t p3 = 0;
    int32_t p4 = 0;
    int32_t p5 = 0;
    int32_t p6 = 0;
};

struct SaveThumbnail {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;  // width * height * 4
};

struct SaveSlotMeta {
    bool exists = false;
    int32_t slot_id = 0;
    uint64_t timestamp_unix = 0;
    std::string caption_utf8;
    std::string location_utf8;
    SaveThumbnail thumbnail;
};

// -----------------------------------------------------------------------------
// IRenderBackend — Scene graph, sprites, parts, text buffers, motions, dissolve,
// snow, virtual 3D camera, and cursor/window hooks.
// All asset paths are raw CP932; display text strings are decoded UTF-8.
// -----------------------------------------------------------------------------
class IRenderBackend {
   public:
    virtual ~IRenderBackend() = default;

    // Frame lifecycle & animations (dt_ms < 0 signals instant-complete skip mode).
    virtual void TickAnimations(int32_t dt_ms) = 0;
    [[nodiscard]] virtual bool HasActiveAnimations() const = 0;

    // Palette
    virtual void ColorSet(int32_t color_id, ColorRgba color) = 0;

    // Graphics & multi-frame parts buffers (paths are raw CP932 keys; empty unloads)
    virtual void GraphLoad(int32_t slot, std::string_view raw_cp932_path) = 0;
    virtual void GraphLoadRgba(int32_t /*slot*/, int32_t /*width*/, int32_t /*height*/,
                               std::span<const uint8_t> /*rgba*/) {}
    virtual void GraphRgb(int32_t slot, int32_t r, int32_t g, int32_t b) = 0;

    virtual void PartsLoad(int32_t slot, std::string_view raw_cp932_path) = 0;
    virtual void PartsAssign(int32_t prim_id, int32_t parts_slot) = 0;
    virtual void PartsSelect(int32_t parts_slot, int32_t frame_idx) = 0;
    virtual void PartsRgb(int32_t parts_slot, int32_t r, int32_t g, int32_t b) = 0;
    virtual void PartsMotion(int32_t parts_slot, int32_t frame_idx, int32_t fade_ms) = 0;
    virtual void PartsMotionPause(int32_t parts_slot, bool pause) = 0;
    virtual void PartsMotionStop(int32_t parts_slot) = 0;
    [[nodiscard]] virtual bool PartsMotionTest(int32_t parts_slot) const = 0;

    // Primitives (prim_id in [1..4095])
    virtual void PrimSetNull(int32_t prim_id) = 0;
    virtual void PrimSetDraw(int32_t prim_id, bool visible) = 0;
    virtual void PrimSetAlpha(int32_t prim_id, int32_t alpha) = 0;
    virtual void PrimSetBlend(int32_t prim_id, BlendMode mode) = 0;
    virtual void PrimSetXY(int32_t prim_id, int32_t x, int32_t y) = 0;
    virtual void PrimSetWH(int32_t prim_id, int32_t w, int32_t h) = 0;
    virtual void PrimSetUV(int32_t prim_id, int32_t u, int32_t v) = 0;
    virtual void PrimSetOP(int32_t prim_id, int32_t ox, int32_t oy) = 0;
    virtual void PrimSetZ(int32_t prim_id, int32_t z) = 0;
    virtual void PrimSetRS(int32_t prim_id, int32_t rot_deg10, int32_t scale_1000) = 0;
    virtual void PrimSetRS2(int32_t prim_id, int32_t rot_deg10, int32_t sx_1000,
                            int32_t sy_1000) = 0;
    virtual void PrimSetSprt(int32_t prim_id, int32_t graph_slot, int32_t x, int32_t y) = 0;
    virtual void PrimSetText(int32_t prim_id, int32_t text_slot, int32_t x, int32_t y) = 0;
    virtual void PrimSetTile(int32_t prim_id, int32_t color_id, int32_t x, int32_t y, int32_t w,
                             int32_t h) = 0;
    virtual void PrimSetSnow(int32_t prim_id, int32_t snow_id, int32_t x, int32_t y) = 0;
    virtual void PrimGroupIn(int32_t prim_id, int32_t parent_id) = 0;
    virtual void PrimGroupOut(int32_t prim_id) = 0;
    virtual void PrimExitGroup(int32_t prim_id) = 0;
    virtual void PrimGroupMove(int32_t prim_id, int32_t target_parent_id) = 0;
    [[nodiscard]] virtual bool PrimHit(int32_t prim_id, bool ignore_self_draw, int32_t curs_x,
                                       int32_t curs_y) const = 0;

    // Primitive motions
    virtual void MotionAlpha(int32_t prim_id, int32_t from_a, int32_t to_a, int32_t dur_ms,
                             int32_t ease, int32_t loop) = 0;
    virtual void MotionAlphaStop(int32_t prim_id) = 0;
    [[nodiscard]] virtual bool MotionAlphaTest(int32_t prim_id) const = 0;

    virtual void MotionAnim(int32_t prim_id, int32_t p1, int32_t p2, int32_t p3) = 0;
    virtual void MotionAnimStop(int32_t prim_id) = 0;
    [[nodiscard]] virtual bool MotionAnimTest(int32_t prim_id) const = 0;

    virtual void MotionMove(int32_t prim_id, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                            int32_t dur_ms, int32_t ease, int32_t loop) = 0;
    virtual void MotionMoveStop(int32_t prim_id) = 0;
    [[nodiscard]] virtual bool MotionMoveTest(int32_t prim_id) const = 0;

    virtual void MotionMoveR(int32_t prim_id, int32_t from_r, int32_t to_r, int32_t dur_ms,
                             int32_t ease, int32_t loop) = 0;
    virtual void MotionMoveRStop(int32_t prim_id) = 0;
    [[nodiscard]] virtual bool MotionMoveRTest(int32_t prim_id) const = 0;

    virtual void MotionMoveS2(int32_t prim_id, int32_t from_sx, int32_t to_sx, int32_t from_sy,
                              int32_t to_sy, int32_t dur_ms, int32_t ease, int32_t loop) = 0;
    virtual void MotionMoveS2Stop(int32_t prim_id) = 0;
    [[nodiscard]] virtual bool MotionMoveS2Test(int32_t prim_id) const = 0;

    virtual void MotionMoveZ(int32_t prim_id, int32_t from_z, int32_t to_z, int32_t dur_ms,
                             int32_t ease, int32_t loop) = 0;
    virtual void MotionMoveZStop(int32_t prim_id) = 0;
    [[nodiscard]] virtual bool MotionMoveZTest(int32_t prim_id) const = 0;

    virtual void MotionPause(int32_t prim_id, bool pause) = 0;

    // Dissolve, Snow, Virtual 3D Camera
    virtual void DissolveStart(const DissolveParams& params) = 0;
    [[nodiscard]] virtual bool IsDissolveActive() const = 0;
    virtual void DissolveFinish() = 0;

    virtual void SnowConfigure(const SnowParams& params) = 0;
    virtual void SnowStart(int32_t snow_id, int32_t fade_ms) = 0;
    virtual void SnowStop(int32_t snow_id, int32_t fade_ms) = 0;

    virtual void V3DSet(int32_t x, int32_t y, int32_t z) = 0;
    virtual void V3DMotion(int32_t x, int32_t y, int32_t z, int32_t dur_ms, int32_t ease,
                           int32_t flags) = 0;
    virtual void V3DMotionPause(bool pause) = 0;
    virtual void V3DMotionStop() = 0;
    [[nodiscard]] virtual bool V3DMotionTest() const = 0;

    // Text buffers (slots 0..31) — display strings passed as UTF-8
    virtual void GaijiLoad(std::string_view utf8_char, int32_t font_size,
                           std::string_view raw_cp932_path) = 0;
    virtual void TextBuff(int32_t slot, int32_t w, int32_t h) = 0;
    virtual void TextClear(int32_t slot) = 0;
    virtual void TextColor(int32_t slot, int32_t fg_id, int32_t outline_id, int32_t shadow_id) = 0;
    virtual void TextFont(int32_t slot, int32_t font_idx, int32_t bold) = 0;
    [[nodiscard]] virtual int32_t TextFontCount() const = 0;
    [[nodiscard]] virtual int32_t TextFontGet() const = 0;
    [[nodiscard]] virtual std::string TextFontName(int32_t font_idx) const = 0;
    virtual void TextFontSet(int32_t font_idx) = 0;
    virtual void TextFormat(int32_t slot, int32_t p1, int32_t p2, int32_t p3, int32_t p4,
                            int32_t p5, int32_t p6) = 0;
    virtual void TextFunction(int32_t slot, int32_t mode, int32_t outline_en,
                              int32_t shadow_en) = 0;
    virtual void TextOutSize(int32_t slot, int32_t main_px, int32_t ruby_px) = 0;
    virtual void TextPause(int32_t slot, bool pause) = 0;
    virtual void TextPos(int32_t slot, int32_t x, int32_t y) = 0;
    virtual void TextPrint(int32_t slot, std::string_view decoded_utf8) = 0;
    virtual void TextRepaint() = 0;
    virtual void TextShadowDist(int32_t slot, int32_t dist_px) = 0;
    virtual void TextSize(int32_t slot, int32_t main_px, int32_t ruby_px) = 0;
    virtual void TextSkip(int32_t slot, bool instant) = 0;
    virtual void TextSpace(int32_t slot, int32_t char_px, int32_t line_px) = 0;
    virtual void TextSpeed(int32_t slot, int32_t speed) = 0;
    virtual void TextSuspendChr(int32_t slot, std::string_view kinsoku_utf8) = 0;
    [[nodiscard]] virtual bool TextTest(int32_t slot) const = 0;

    // Lip sync (unused in WhiteEternity.hcb, kept for 148-syscall completeness)
    virtual void LipAnim(int32_t p0, int32_t p1, int32_t p2, int32_t p3, int32_t p4, int32_t p5,
                         int32_t p6, int32_t p7) = 0;
    virtual void LipSync(int32_t p0, int32_t p1) = 0;

    // Thumbnail capture for SaveCreate, SceneState snapshot for Save/Load, and Window/Cursor hooks
    [[nodiscard]] virtual SaveThumbnail CaptureThumbnail(uint32_t w, uint32_t h) = 0;
    [[nodiscard]] virtual std::vector<uint8_t> SerializeSceneState() const { return {}; }
    virtual bool RestoreSceneState(std::span<const uint8_t> /*blob*/) { return true; }
    virtual void CursorChange(int32_t cursor_id) = 0;
    virtual void CursorMove(int32_t x, int32_t y, int32_t mode) = 0;
    virtual void CursorShow(bool show) = 0;
    [[nodiscard]] virtual int32_t WindowMode(int32_t mode) = 0;
};

// -----------------------------------------------------------------------------
// IAudioBackend — Streaming BGM/Voice (Audio*) and Sound Effects (Sound*).
// Paths are raw CP932 keys ("BGM/001", "BGM2/002", "voice/...", "voice_sv/...",
// "se/...", "se_env/...", "se_sys/...").
// -----------------------------------------------------------------------------
class IAudioBackend {
   public:
    virtual ~IAudioBackend() = default;

    virtual void AudioLoad(int32_t slot, std::string_view raw_cp932_path) = 0;
    virtual void AudioPlay(int32_t slot, bool loop) = 0;
    virtual void AudioStop(int32_t slot, int32_t fade_ms) = 0;
    [[nodiscard]] virtual int32_t AudioState(int32_t slot) const = 0;
    virtual void AudioType(int32_t slot, AudioCategory category) = 0;
    virtual void AudioVol(int32_t slot, int32_t vol_0_100, int32_t fade_ms) = 0;
    virtual void AudioSilentOn(bool silent) = 0;

    virtual void SoundLoad(int32_t slot, std::string_view raw_cp932_path) = 0;
    virtual void SoundPlay(int32_t slot, bool loop, int32_t fade_in_ms) = 0;
    virtual void SoundStop(int32_t slot, int32_t fade_ms) = 0;
    virtual void SoundType(int32_t slot, AudioCategory category) = 0;
    virtual void SoundTypeVol(AudioCategory category, int32_t vol_0_100) = 0;
    virtual void SoundVol(int32_t slot, int32_t vol_0_100, int32_t fade_ms) = 0;
    virtual void SoundMasterVol(int32_t vol_0_100) = 0;
    virtual void SoundSilentOn(bool silent) = 0;

    // Per-slot save-resume suppression (WhiteEternity_FHD.exe 0x439d30 / 0x43c650):
    // AudioSilentOn(slot) / SoundSilentOn(slot) marks a slot so Save/Load skips replaying it
    // (cleared on next AudioPlay / SoundPlay).
    virtual void AudioMarkSilentOnSave(int32_t /*slot*/) {}
    virtual void SoundMarkSilentOnSave(int32_t /*slot*/) {}

    // Audio/Sound snapshot for Save/Load (preserves BGM, BGM2, looping ambient SE).
    [[nodiscard]] virtual std::vector<uint8_t> SerializeAudioState() const { return {}; }
    virtual bool RestoreAudioState(std::span<const uint8_t> /*blob*/) { return true; }
};

// -----------------------------------------------------------------------------
// IVideoBackend — Hardware video playback (movie/01.wmv, 02.wmv, meffect/001.wmv
// remapped to H.264 MP4 and bound to sprite slot kMovieSpriteSlot == -2).
// -----------------------------------------------------------------------------
class IVideoBackend {
   public:
    virtual ~IVideoBackend() = default;

    // Returns true on success (syscall Movie returns 1 on success, 0 on failure).
    [[nodiscard]] virtual bool MovieOpen(std::string_view raw_cp932_path, int32_t flags) = 0;
    // Returns 1 when playback finished (matching HCB MovieState(1) == 1 check), 0 while playing.
    [[nodiscard]] virtual int32_t MovieState(int32_t mode) const = 0;
    virtual void MovieStop() = 0;
};

// -----------------------------------------------------------------------------
// IInputBackend — 32-bit FVP button bitmasks + virtual 1920x1080 pointer coords.
// -----------------------------------------------------------------------------
class IInputBackend {
   public:
    virtual ~IInputBackend() = default;

    virtual void InputFlash() = 0;
    [[nodiscard]] virtual bool InputGetCursIn() const = 0;
    [[nodiscard]] virtual int32_t InputGetCursX() const = 0;
    [[nodiscard]] virtual int32_t InputGetCursY() const = 0;
    [[nodiscard]] virtual uint32_t InputGetDown() const = 0;
    [[nodiscard]] virtual uint32_t InputGetUp() const = 0;
    [[nodiscard]] virtual uint32_t InputGetState() const = 0;
    [[nodiscard]] virtual uint32_t InputGetRepeat() const = 0;
    [[nodiscard]] virtual int32_t InputGetWheel() const = 0;
    virtual void ControlMask(int32_t mask) = 0;
    virtual void ControlPulse() = 0;
};

// -----------------------------------------------------------------------------
// ISaveBackend — Persistent storage for global save.bin and per-slot s%03d.bin.
// -----------------------------------------------------------------------------
class ISaveBackend {
   public:
    virtual ~ISaveBackend() = default;

    [[nodiscard]] virtual StatusCode ReadGlobalSave(std::vector<uint8_t>& out_bytes) const = 0;
    [[nodiscard]] virtual StatusCode WriteGlobalSave(std::span<const uint8_t> bytes) = 0;

    [[nodiscard]] virtual StatusCode ReadSlotSave(int32_t slot_id,
                                                  std::vector<uint8_t>& out_bytes) const = 0;
    [[nodiscard]] virtual StatusCode WriteSlotSave(int32_t slot_id,
                                                   std::span<const uint8_t> bytes) = 0;
    [[nodiscard]] virtual bool SlotExists(int32_t slot_id) const = 0;
    [[nodiscard]] virtual StatusCode DeleteSlotSave(int32_t slot_id) = 0;
};

}  // namespace we
