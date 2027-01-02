#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "we/subsystems.h"
#include "we/vm/fvp_vm.h"
#include "we/vm/hcb_loader.h"

namespace we::vm {
namespace {

class MockRenderBackend final : public IRenderBackend {
   public:
    void TickAnimations(int32_t dt_ms) override {
        last_anim_dt = dt_ms;
        if (dissolve_remaining_ms > 0) {
            dissolve_remaining_ms = dt_ms < 0 ? 0 : std::max(0, dissolve_remaining_ms - dt_ms);
        }
    }
    bool HasActiveAnimations() const override { return dissolve_remaining_ms > 0; }
    void ColorSet(int32_t, ColorRgba) override { ++color_sets; }
    void GraphLoad(int32_t slot, std::string_view p) override {
        if (!p.empty()) graph_loads.emplace_back(slot, std::string(p));
    }
    void GraphLoadRgba(int32_t slot, int32_t width, int32_t height,
                       std::span<const uint8_t> rgba) override {
        last_rgba_slot = slot;
        last_rgba_w = width;
        last_rgba_h = height;
        last_rgba_pixels.assign(rgba.begin(), rgba.end());
    }
    void GraphRgb(int32_t, int32_t, int32_t, int32_t) override {}
    void PartsLoad(int32_t, std::string_view) override {}
    void PartsAssign(int32_t, int32_t) override {}
    void PartsSelect(int32_t, int32_t) override {}
    void PartsRgb(int32_t, int32_t, int32_t, int32_t) override {}
    void PartsMotion(int32_t, int32_t, int32_t) override {}
    void PartsMotionPause(int32_t, bool) override {}
    void PartsMotionStop(int32_t) override {}
    bool PartsMotionTest(int32_t) const override { return false; }
    void PrimSetNull(int32_t) override {}
    void PrimSetDraw(int32_t prim_id, bool visible) override {
        last_prim_draw_id = prim_id;
        last_prim_draw_visible = visible;
    }
    void PrimSetAlpha(int32_t, int32_t) override {}
    void PrimSetBlend(int32_t, BlendMode) override {}
    void PrimSetXY(int32_t prim_id, int32_t x, int32_t y) override {
        last_prim_xy = {prim_id, x, y};
    }
    void PrimSetWH(int32_t prim_id, int32_t w, int32_t h) override {
        last_prim_wh = {prim_id, w, h};
    }
    void PrimSetUV(int32_t, int32_t, int32_t) override {}
    void PrimSetOP(int32_t, int32_t, int32_t) override {}
    void PrimSetZ(int32_t, int32_t) override {}
    void PrimSetRS(int32_t prim_id, int32_t rot, int32_t scale) override {
        last_prim_rs = {prim_id, rot, scale};
    }
    void PrimSetRS2(int32_t prim_id, int32_t rot, int32_t sx, int32_t sy) override {
        last_prim_rs2 = {prim_id, rot, sx, sy};
    }
    void PrimSetSprt(int32_t prim_id, int32_t graph_slot, int32_t, int32_t) override {
        prim_sprts.emplace_back(prim_id, graph_slot);
    }
    void PrimSetText(int32_t, int32_t, int32_t, int32_t) override {}
    void PrimSetTile(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) override {}
    void PrimSetSnow(int32_t, int32_t, int32_t, int32_t) override {}
    void PrimGroupIn(int32_t, int32_t) override {}
    void PrimGroupOut(int32_t) override {}
    void PrimExitGroup(int32_t) override {}
    void PrimGroupMove(int32_t, int32_t) override {}
    bool PrimHit(int32_t prim_id, bool alpha_test, int32_t curs_x, int32_t curs_y) const override {
        last_prim_hit_id = prim_id;
        last_prim_hit_alpha = alpha_test;
        last_prim_hit_x = curs_x;
        last_prim_hit_y = curs_y;
        return prim_hit_result;
    }
    void MotionAlpha(int32_t prim_id, int32_t from_a, int32_t to_a, int32_t dur_ms, int32_t ease,
                     int32_t ignore_skip) override {
        last_motion_alpha_prim = prim_id;
        last_motion_alpha_from = from_a;
        last_motion_alpha_to = to_a;
        last_motion_alpha_dur = dur_ms;
        last_motion_alpha_ease = ease;
        last_motion_alpha_ignore_skip = ignore_skip;
    }
    void MotionAlphaStop(int32_t) override {}
    bool MotionAlphaTest(int32_t) const override { return false; }
    void MotionAnim(int32_t, int32_t, int32_t, int32_t) override {}
    void MotionAnimStop(int32_t) override {}
    bool MotionAnimTest(int32_t) const override { return false; }
    void MotionMove(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t,
                    int32_t) override {}
    void MotionMoveStop(int32_t) override {}
    bool MotionMoveTest(int32_t) const override { return false; }
    void MotionMoveR(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) override {}
    void MotionMoveRStop(int32_t) override {}
    bool MotionMoveRTest(int32_t) const override { return false; }
    void MotionMoveS2(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t,
                      int32_t) override {}
    void MotionMoveS2Stop(int32_t) override {}
    bool MotionMoveS2Test(int32_t) const override { return false; }
    void MotionMoveZ(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) override {}
    void MotionMoveZStop(int32_t) override {}
    bool MotionMoveZTest(int32_t) const override { return false; }
    void MotionPause(int32_t, bool) override {}
    void DissolveStart(const DissolveParams& p) override {
        last_dissolve = p;
        dissolve_remaining_ms = p.duration_ms;
    }
    bool IsDissolveActive() const override { return dissolve_remaining_ms > 0; }
    void DissolveFinish() override { dissolve_remaining_ms = 0; }
    void SnowConfigure(const SnowParams&) override {}
    void SnowStart(int32_t, int32_t) override {}
    void SnowStop(int32_t, int32_t) override {}
    void V3DSet(int32_t, int32_t, int32_t) override {}
    void V3DMotion(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) override {}
    void V3DMotionPause(bool) override {}
    void V3DMotionStop() override {}
    bool V3DMotionTest() const override { return false; }
    void GaijiLoad(std::string_view ch, int32_t sz, std::string_view p) override {
        gaiji_loads.emplace_back(std::string(ch), sz, std::string(p));
    }
    void TextBuff(int32_t, int32_t, int32_t) override {}
    void TextClear(int32_t) override {}
    void TextColor(int32_t, int32_t, int32_t, int32_t) override {}
    void TextFont(int32_t, int32_t, int32_t) override {}
    int32_t TextFontCount() const override { return 1; }
    int32_t TextFontGet() const override { return 0; }
    std::string TextFontName(int32_t) const override { return "LXGW WenKai"; }
    void TextFontSet(int32_t) override {}
    void TextFormat(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) override {}
    void TextFunction(int32_t, int32_t, int32_t, int32_t) override {}
    void TextOutSize(int32_t, int32_t, int32_t) override {}
    void TextPause(int32_t, bool) override {}
    void TextPos(int32_t, int32_t, int32_t) override {}
    void TextPrint(int32_t slot, std::string_view text) override {
        printed_texts.emplace_back(slot, std::string(text));
    }
    void TextRepaint() override {}
    void TextShadowDist(int32_t, int32_t) override {}
    void TextSize(int32_t, int32_t, int32_t) override {}
    void TextSkip(int32_t, bool instant) override { last_text_skip = instant; }
    void TextSpace(int32_t, int32_t, int32_t) override {}
    void TextSpeed(int32_t, int32_t speed) override { last_text_speed = speed; }
    void TextSuspendChr(int32_t, std::string_view) override {}
    bool TextTest(int32_t) const override { return text_test_active; }
    void LipAnim(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) override {}
    void LipSync(int32_t, int32_t) override {}
    SaveThumbnail CaptureThumbnail(uint32_t w, uint32_t h) override {
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4u, 255u);
        if (!custom_thumb_rgba.empty() && custom_thumb_rgba.size() == px.size()) {
            px = custom_thumb_rgba;
        }
        return SaveThumbnail{w, h, std::move(px)};
    }
    std::vector<uint8_t> SerializeSceneState() const override { return serialized_scene; }
    bool RestoreSceneState(std::span<const uint8_t> blob) override {
        restored_scene.assign(blob.begin(), blob.end());
        return true;
    }
    void CursorChange(int32_t) override {}
    void CursorMove(int32_t, int32_t, int32_t) override {}
    void CursorShow(bool) override {}
    int32_t WindowMode(int32_t) override { return 1; }

    int32_t last_anim_dt = 0;
    int32_t dissolve_remaining_ms = 0;
    int32_t color_sets = 0;
    std::vector<std::pair<int32_t, std::string>> graph_loads;
    std::vector<std::pair<int32_t, int32_t>> prim_sprts;
    std::vector<std::tuple<std::string, int32_t, std::string>> gaiji_loads;
    std::vector<std::pair<int32_t, std::string>> printed_texts;
    bool prim_hit_result = false;
    mutable int32_t last_prim_hit_id = -1;
    mutable bool last_prim_hit_alpha = false;
    mutable int32_t last_prim_hit_x = -999;
    mutable int32_t last_prim_hit_y = -999;
    int32_t last_motion_alpha_prim = -1;
    int32_t last_motion_alpha_from = 0;
    int32_t last_motion_alpha_to = 0;
    int32_t last_motion_alpha_dur = 0;
    int32_t last_motion_alpha_ease = -1;
    int32_t last_motion_alpha_ignore_skip = -1;
    DissolveParams last_dissolve{};
    int32_t last_text_speed = -999;
    bool last_text_skip = false;
    bool text_test_active = false;
    int32_t last_prim_draw_id = -1;
    bool last_prim_draw_visible = true;
    std::vector<uint8_t> serialized_scene;
    std::vector<uint8_t> restored_scene;
    std::vector<uint8_t> custom_thumb_rgba;
    int32_t last_rgba_slot = -1;
    int32_t last_rgba_w = 0;
    int32_t last_rgba_h = 0;
    std::vector<uint8_t> last_rgba_pixels;
    std::tuple<int32_t, int32_t, int32_t> last_prim_xy{0, 0, 0};
    std::tuple<int32_t, int32_t, int32_t> last_prim_wh{0, 0, 0};
    std::tuple<int32_t, int32_t, int32_t> last_prim_rs{0, 0, 0};
    std::tuple<int32_t, int32_t, int32_t, int32_t> last_prim_rs2{0, 0, 0, 0};
};

class MockAudioBackend final : public IAudioBackend {
   public:
    void AudioLoad(int32_t slot, std::string_view p) override {
        if (!p.empty()) audio_loads.emplace_back(slot, std::string(p));
    }
    void AudioPlay(int32_t slot, bool loop) override { audio_plays.emplace_back(slot, loop); }
    void AudioStop(int32_t, int32_t) override {}
    int32_t AudioState(int32_t) const override { return audio_state_result; }
    void AudioType(int32_t, AudioCategory) override {}
    void AudioVol(int32_t, int32_t, int32_t) override {}
    void AudioSilentOn(bool) override { ++audio_silent_calls; }
    void SoundLoad(int32_t slot, std::string_view p) override {
        if (!p.empty()) sound_loads.emplace_back(slot, std::string(p));
    }
    void SoundPlay(int32_t, bool, int32_t) override {}
    void SoundStop(int32_t, int32_t) override {}
    void SoundType(int32_t, AudioCategory) override {}
    void SoundTypeVol(AudioCategory, int32_t) override {}
    void SoundVol(int32_t, int32_t, int32_t) override {}
    void SoundMasterVol(int32_t) override {}
    void SoundSilentOn(bool) override { ++sound_silent_calls; }
    void AudioMarkSilentOnSave(int32_t slot) override { last_audio_silent_slot = slot; }
    void SoundMarkSilentOnSave(int32_t slot) override { last_sound_silent_slot = slot; }
    std::vector<uint8_t> SerializeAudioState() const override { return serialized_audio; }
    bool RestoreAudioState(std::span<const uint8_t> blob) override {
        restored_audio.assign(blob.begin(), blob.end());
        return true;
    }

    int32_t audio_state_result = 0;
    int32_t audio_silent_calls = 0;
    int32_t sound_silent_calls = 0;
    int32_t last_audio_silent_slot = -1;
    int32_t last_sound_silent_slot = -1;
    std::vector<uint8_t> serialized_audio;
    std::vector<uint8_t> restored_audio;
    std::vector<std::pair<int32_t, std::string>> audio_loads;
    std::vector<std::pair<int32_t, bool>> audio_plays;
    std::vector<std::pair<int32_t, std::string>> sound_loads;
};

class MockVideoBackend final : public IVideoBackend {
   public:
    bool MovieOpen(std::string_view p, int32_t) override {
        opened.emplace_back(p);
        playing = open_result;
        ready = false;
        return open_result;
    }
    int32_t MovieState(int32_t mode) const override {
        if (mode == 0) {
            return (ready || !playing) ? 1 : 0;
        }
        return playing ? 0 : 1;
    }
    void MovieStop() override { playing = false; }

    bool open_result = true;
    bool playing = false;
    bool ready = false;
    std::vector<std::string> opened;
};

class MockInputBackend final : public IInputBackend {
   public:
    void InputFlash() override {
        down = up = repeat = 0;
        wheel = 0;
    }
    bool InputGetCursIn() const override { return curs_in; }
    int32_t InputGetCursX() const override { return curs_x; }
    int32_t InputGetCursY() const override { return curs_y; }
    uint32_t InputGetDown() const override { return down; }
    uint32_t InputGetUp() const override { return up; }
    uint32_t InputGetState() const override { return state; }
    uint32_t InputGetRepeat() const override { return repeat; }
    int32_t InputGetWheel() const override { return wheel; }
    void ControlMask(int32_t m) override { last_control_mask = m; }
    void ControlPulse() override { ++control_pulse_calls; }

    bool curs_in = true;
    int32_t curs_x = 960;
    int32_t curs_y = 540;
    uint32_t down = 0;
    uint32_t up = 0;
    uint32_t state = 0;
    uint32_t repeat = 0;
    int32_t wheel = 0;
    int32_t last_control_mask = -1;
    int32_t control_pulse_calls = 0;
};

// Helper to build a synthetic HCB binary for unit testing opcodes.
std::vector<uint8_t> BuildSyntheticHcb(const std::vector<uint8_t>& code, uint32_t entry_point,
                                       const std::vector<std::pair<uint8_t, std::string>>& scs) {
    std::vector<uint8_t> buf;
    const uint32_t sys_off = static_cast<uint32_t>(4 + code.size());
    auto push_u16 = [&](uint16_t v) {
        buf.push_back(v & 0xFF);
        buf.push_back((v >> 8) & 0xFF);
    };
    auto push_u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) buf.push_back((v >> (i * 8)) & 0xFF);
    };
    push_u32(sys_off);
    buf.insert(buf.end(), code.begin(), code.end());

    // Trailer
    push_u32(entry_point);
    push_u16(16);  // volatile globals
    push_u16(16);  // non-volatile globals
    push_u16(14);  // 1920x1080
    buf.push_back(5);
    buf.insert(buf.end(), {'T', 'e', 's', 't', '\0'});
    push_u16(static_cast<uint16_t>(scs.size()));
    for (const auto& [argc, name] : scs) {
        buf.push_back(argc);
        buf.push_back(static_cast<uint8_t>(name.size() + 1));
        buf.insert(buf.end(), name.begin(), name.end());
        buf.push_back('\0');
    }
    push_u16(0);
    return buf;
}

TEST(FvpVmTest, Opcode0x1fIsBittestNotBitandAndArithmeticWorks) {
    // Bytecode starting at PC=4:
    //   initstack 0, 2
    //   G[0] = BITTEST(0x10, 4) -> true (1)
    //   G[1] = BITTEST(0x10, 16) -> false (0)! (Bitwise AND would have returned 16 != 0!)
    //   G[2] = (10 + 5) * 3 - 7 = 38
    //   G[3] = 38 / 5 = 7, G[4] = 38 % 5 = 3
    //   GA[5][12] = 777; G[6] = GA[5][12]
    //   L[0] = "BGM/" + IntToText(7, 3) -> "BGM/007" -> AudioLoad(0, L[0])
    //   ret
    std::vector<uint8_t> code = {
        0x01, 0x00, 0x02,                          // initstack args=0, locals=2
        0x0c, 0x10, 0x0c, 0x04, 0x1f,              // BITTEST(0x10, 4) -> true
        0x15, 0x00, 0x00,                          // popg G[0]
        0x0c, 0x10, 0x0c, 0x10, 0x1f,              // BITTEST(0x10, 16) -> false
        0x15, 0x01, 0x00,                          // popg G[1]
        0x0c, 10,   0x0c, 5,    0x1a,              // 10 + 5 = 15
        0x0c, 3,    0x1c,                          // * 3 = 45
        0x0c, 7,    0x1b,                          // - 7 = 38
        0x15, 0x02, 0x00,                          // popg G[2]
        0x0f, 0x02, 0x00, 0x0c, 5,    0x1d,        // 38 / 5 = 7
        0x15, 0x03, 0x00,                          // popg G[3]
        0x0f, 0x02, 0x00, 0x0c, 5,    0x1e,        // 38 % 5 = 3
        0x15, 0x04, 0x00,                          // popg G[4]
        0x0c, 12,   0x0b, 0x09, 0x03,              // push key=12, push val=777 (0x0309)
        0x17, 0x05, 0x00,                          // popga GA[5]
        0x0c, 12,   0x11, 0x05, 0x00,              // pushga GA[5][12]
        0x15, 0x06, 0x00,                          // popg G[6]
        0x0e, 5,    'B',  'G',  'M',  '/',  '\0',  // pushstr "BGM/"
        0x0c, 7,    0x0c, 3,    0x03, 0x00, 0x00,  // syscall IntToText(7, 3)
        0x14, 0x1a,                                // pushtemp; add -> "BGM/007"
        0x16, 0x00,                                // popl L[0]
        0x0c, 0,    0x10, 0x00, 0x03, 0x01, 0x00,  // syscall AudioLoad(0, L[0])
        0x04,                                      // ret
    };

    const auto hcb_bytes = BuildSyntheticHcb(code, 4, {{2, "IntToText"}, {2, "AudioLoad"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(hcb_bytes, prog), StatusCode::kOk);

    MockAudioBackend audio;
    FvpVm vm(&prog, VmBackends{.audio = &audio});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);
    (void)vm.StepFrame(16);

    EXPECT_EQ(vm.Stats().unknown_opcodes, 0u);
    EXPECT_EQ(vm.Stats().unhandled_syscalls, 0u);
    EXPECT_TRUE(FvpVm::IsTruthy(vm.GetGlobal(0)));
    EXPECT_FALSE(FvpVm::IsTruthy(vm.GetGlobal(1)));
    EXPECT_EQ(vm.GetGlobalInt(2), 38);
    EXPECT_EQ(vm.GetGlobalInt(3), 7);
    EXPECT_EQ(vm.GetGlobalInt(4), 3);
    EXPECT_EQ(vm.GetGlobalInt(6), 777);
    ASSERT_EQ(audio.audio_loads.size(), 1u);
    EXPECT_EQ(audio.audio_loads[0].second, "BGM/007");
}

TEST(FvpVmTest, CooperativeThreadsAndTimers) {
    // Main thread (PC=4):
    //   TimerSet(0, 0)
    //   ThreadStart(1, worker_pc)
    //   ThreadNext
    //   TimerGet(0) -> G[1]
    //   ret
    // Worker thread (worker_pc):
    //   initstack 0, 0
    //   G[0] = 42
    //   ThreadWait(30)
    //   G[0] = 84
    //   ret
    std::vector<uint8_t> code;
    // Main at offset 4:
    const uint32_t worker_pc = 4 + 27;
    code = {
        0x01, 0x00, 0x00,  // +0 (3B) initstack 0,0
        0x0c, 0,    0x0c, 0,
        0x03, 0x00, 0x00,                                   // +3 (7B) TimerSet(0, 0)
        0x0c, 1,    0x0c, static_cast<uint8_t>(worker_pc),  // +10 (4B) push 1, push worker_pc
        0x03, 0x02, 0x00,                                   // +14 (3B) ThreadStart(1, worker_pc)
        0x03, 0x03, 0x00,                                   // +17 (3B) ThreadNext()
        0x0c, 0,    0x0c, 0,
        0x03, 0x01, 0x00,  // +20 (7B) TimerGet(0, 0) -> wait adjust offset!
    };
    // Fix worker_pc precisely after adding popg + ret:
    code.push_back(0x14);  // pushtemp
    code.push_back(0x15);
    code.push_back(0x01);
    code.push_back(0x00);  // popg G[1]
    code.push_back(0x04);  // ret
    const uint32_t real_worker_pc = static_cast<uint32_t>(4 + code.size());
    code[13] = static_cast<uint8_t>(real_worker_pc);

    // Worker:
    const std::vector<uint8_t> worker = {
        0x01, 0x00, 0x00,           // initstack 0,0
        0x0c, 42,   0x15, 0,    0,  // G[0] = 42
        0x0c, 30,   0x03, 0x04, 0,  // ThreadWait(30)
        0x0c, 84,   0x15, 0,    0,  // G[0] = 84
        0x04,                       // ret
    };
    code.insert(code.end(), worker.begin(), worker.end());

    const auto hcb_bytes = BuildSyntheticHcb(code, 4,
                                             {{2, "TimerSet"},
                                              {2, "TimerGet"},
                                              {2, "ThreadStart"},
                                              {0, "ThreadNext"},
                                              {1, "ThreadWait"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(hcb_bytes, prog), StatusCode::kOk);

    FvpVm vm(&prog, VmBackends{});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);

    // Frame 1: main spawns worker & yields; worker sets G[0]=42 & waits 30ms; timer advances +16ms.
    EXPECT_TRUE(vm.StepFrame(16));
    EXPECT_EQ(vm.GetGlobalInt(0), 42);
    // Frame 2: main reads timer (16ms) & finishes; worker decrements wait (30-16=14ms left).
    EXPECT_TRUE(vm.StepFrame(16));
    EXPECT_EQ(vm.GetGlobalInt(1), 16);
    EXPECT_EQ(vm.GetGlobalInt(0), 42);
    // Frame 3: worker wakes up (14-16<=0), sets G[0]=84 & exits.
    (void)vm.StepFrame(16);
    EXPECT_EQ(vm.GetGlobalInt(0), 84);
}

TEST(FvpVmTest, RealWhiteEternityHcbBootToTitleDryRun) {
    const std::string hcb_path = "/home/dwchen/下载/White-Eternity/本体/WhiteEternity.hcb";
    if (!std::filesystem::exists(hcb_path)) {
        GTEST_SKIP() << "Source WhiteEternity.hcb not present at " << hcb_path;
    }

    HcbProgram prog;
    ASSERT_EQ(HcbLoader::LoadFromFile(hcb_path, prog), StatusCode::kOk);
    EXPECT_EQ(prog.entry_point, 0x403c5u);
    EXPECT_EQ(prog.volatile_global_count, kVolatileGlobalCount);
    EXPECT_EQ(prog.non_volatile_global_count, kNonVolatileGlobalCount);
    EXPECT_EQ(prog.game_mode, 14u);
    EXPECT_EQ(prog.width, kVirtualWidth);
    EXPECT_EQ(prog.height, kVirtualHeight);
    EXPECT_EQ(prog.syscalls.size(), 148u);
    EXPECT_EQ(TextDecoder::DecodeCp932ToUtf8(prog.title_cp932),
              "星辰恋曲的白色永恒 FHD Re:Eternity");

    MockRenderBackend render;
    MockAudioBackend audio;
    MockVideoBackend video;
    MockInputBackend input;
    TextDecoder decoder;

    FvpVm vm(&prog,
             VmBackends{
                 .render = &render,
                 .audio = &audio,
                 .video = &video,
                 .input = &input,
             },
             &decoder);
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);

    // Step 120 frames (~2s simulated, with periodic clicks after frame 15 to skip intro logos).
    for (int frame = 0; frame < 120; ++frame) {
        input.down = (frame >= 15 && frame % 10 == 0) ? InputBitMask(InputBit::kMouseLeft) : 0u;
        input.state = input.down;
        ASSERT_TRUE(vm.StepFrame(50, 200000))
            << "VM stopped early at frame " << frame << ": " << vm.LastError();
    }

    EXPECT_EQ(vm.Stats().unknown_opcodes, 0u);
    EXPECT_EQ(vm.Stats().unhandled_syscalls, 0u);
    EXPECT_GT(vm.Stats().instructions_executed, 5000u);
    EXPECT_GT(vm.Stats().syscalls_executed, 50u);

    // Boot sequence must initialize SaveThumbSize(160, 90), load gaiji (12 per init pass), and load
    // graphics!
    EXPECT_EQ(vm.GlobalSave().save_thumb_width, 160);
    EXPECT_EQ(vm.GlobalSave().save_thumb_height, 90);
    EXPECT_GE(render.gaiji_loads.size(), 12u);
    EXPECT_EQ(render.gaiji_loads.size() % 12u, 0u);
    EXPECT_GT(render.graph_loads.size(), 5u);
}

TEST(FvpVmTest, RealFdAstralAirFinaleHcbBootToTitleDryRun) {
    const std::string real_hcb = "/home/dwchen/下载/White-Eternity/FD/AstralAirFinale.hcb";
    if (!std::filesystem::exists(real_hcb)) {
        GTEST_SKIP() << "FD AstralAirFinale.hcb not present at " << real_hcb;
    }

    HcbProgram prog;
    ASSERT_EQ(HcbLoader::LoadFromFile(real_hcb, prog), StatusCode::kOk);
    EXPECT_EQ(prog.entry_point, 0x059612u);
    EXPECT_EQ(prog.volatile_global_count, 1935u);
    EXPECT_EQ(prog.non_volatile_global_count, 2813u);
    EXPECT_EQ(prog.game_mode, 14u);
    EXPECT_EQ(prog.width, kVirtualWidth);
    EXPECT_EQ(prog.height, kVirtualHeight);
    EXPECT_EQ(prog.syscalls.size(), 148u);
    EXPECT_EQ(TextDecoder::DecodeCp932ToUtf8(prog.title_cp932),
              "星辰恋曲的白色永恒 FHD Finale -白き星の夢-");

    MockRenderBackend render;
    MockAudioBackend audio;
    MockVideoBackend video;
    MockInputBackend input;
    TextDecoder decoder;

    FvpVm vm(&prog,
             VmBackends{
                 .render = &render,
                 .audio = &audio,
                 .video = &video,
                 .input = &input,
             },
             &decoder);
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);
    EXPECT_EQ(vm.GlobalSave().non_volatile_globals.size(), 2813u);

    for (int frame = 0; frame < 120; ++frame) {
        input.down = (frame >= 15 && frame % 10 == 0) ? InputBitMask(InputBit::kMouseLeft) : 0u;
        input.state = input.down;
        ASSERT_TRUE(vm.StepFrame(50, 200000))
            << "FD VM stopped early at frame " << frame << ": " << vm.LastError();
    }

    EXPECT_EQ(vm.Stats().unknown_opcodes, 0u);
    EXPECT_EQ(vm.Stats().unhandled_syscalls, 0u);
    EXPECT_GT(vm.Stats().instructions_executed, 5000u);
    EXPECT_GT(vm.Stats().syscalls_executed, 50u);
    EXPECT_EQ(vm.GlobalSave().save_thumb_width, 160);
    EXPECT_EQ(vm.GlobalSave().save_thumb_height, 90);
    EXPECT_GE(render.gaiji_loads.size(), 12u);
    EXPECT_GT(render.graph_loads.size(), 5u);
}

TEST(FvpVmTest, PrimHitReturnsBoolAndMotionNullPassesKeepCurrent) {
    // Syscall 0: PrimHit(2), Syscall 1: MotionAlpha(6)
    std::vector<uint8_t> code;
    code.push_back(0x01);  // initstack 0, 0
    code.push_back(0);
    code.push_back(0);
    // PrimHit(52, 1) -> G[0] = temp
    code.push_back(0x0c);
    code.push_back(52);
    code.push_back(0x09);  // push1
    code.push_back(0x03);
    code.push_back(0);
    code.push_back(0);
    code.push_back(0x14);  // pushtemp
    code.push_back(0x15);  // popglobal 0
    code.push_back(0);
    code.push_back(0);
    // MotionAlpha(210, Null, 0, 500, 0, 0)
    code.push_back(0x0b);  // pushi16 210
    code.push_back(210);
    code.push_back(0);
    code.push_back(0x08);  // push0 (Null -> kMotionKeepCurrent)
    code.push_back(0x0c);  // pushi8 0
    code.push_back(0);
    code.push_back(0x0b);  // pushi16 500
    code.push_back(0xF4);
    code.push_back(0x01);
    code.push_back(0x0c);
    code.push_back(0);
    code.push_back(0x0c);
    code.push_back(0);
    code.push_back(0x03);
    code.push_back(1);
    code.push_back(0);
    code.push_back(0x04);  // ret

    const auto bin = BuildSyntheticHcb(code, 4, {{2, "PrimHit"}, {6, "MotionAlpha"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

    MockRenderBackend render;
    MockInputBackend input;
    render.prim_hit_result = true;
    input.curs_in = true;
    input.curs_x = 640;
    input.curs_y = 360;

    FvpVm vm(&prog, VmBackends{.render = &render, .input = &input});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);
    ASSERT_TRUE(vm.StepFrame(16));

    EXPECT_TRUE(FvpVm::IsTruthy(vm.GetGlobal(0)));
    EXPECT_EQ(render.last_prim_hit_id, 52);
    EXPECT_TRUE(render.last_prim_hit_alpha);
    EXPECT_EQ(render.last_prim_hit_x, 640);
    EXPECT_EQ(render.last_prim_hit_y, 360);

    EXPECT_EQ(render.last_motion_alpha_prim, 210);
    EXPECT_EQ(render.last_motion_alpha_from, kMotionKeepCurrent);
    EXPECT_EQ(render.last_motion_alpha_to, 0);
    EXPECT_EQ(render.last_motion_alpha_dur, 500);

    // When cursor is out, PrimHit must receive (-1, -1).
    input.curs_in = false;
    render.prim_hit_result = false;
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);
    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_FALSE(FvpVm::IsTruthy(vm.GetGlobal(0)));
    EXPECT_EQ(render.last_prim_hit_x, -1);
    EXPECT_EQ(render.last_prim_hit_y, -1);
}

TEST(FvpVmTest, IntZeroIsTruthyInJzAndControlPulseNegatesSingleFrameDt) {
    // Verify FvpVm::IsTruthy matches WhiteEternity_FHD.exe (tag != kNull):
    //   Int(0) and Float(0.0f) are TRUTHY; Null is FALSY.
    EXPECT_FALSE(FvpVm::IsTruthy(FvpVm::MakeNull()));
    EXPECT_TRUE(FvpVm::IsTruthy(FvpVm::MakeBool(true)));
    EXPECT_TRUE(FvpVm::IsTruthy(FvpVm::MakeInt(0)));
    EXPECT_TRUE(FvpVm::IsTruthy(FvpVm::MakeFloat(0.0f)));

    // Bytecode:
    //   0x04: initstack 0, 0
    //   0x07: pushi8 0; jz skip_label (MUST NOT JUMP — Title Menu while(true) is `0c 00; 07 ...`)
    //   0x0e: pushi8 42; popg 0
    //   0x13: pushi8 7; pushi8 0; PrimSetDraw(7, 0)  (must set visible=false despite Int(0) truthy)
    //   0x1a: pushi8 0; ControlMask(Int(0))          (exe 0x437444 checks tag != kNull -> 1)
    //   0x1f: ControlPulse()                         (negates anim_dt for this frame only)
    //   0x22: ThreadNext()
    //   0x25: push0; ControlMask(Null)               (tag == kNull -> 0)
    //   0x29: ret
    //   skip_label (0x2a): pushi8 99; popg 0; ret
    std::vector<uint8_t> code;
    code.push_back(0x01);
    code.push_back(0);
    code.push_back(0);
    // pushi8 0; jz 0x2a
    code.push_back(0x0c);
    code.push_back(0);
    code.push_back(0x07);
    const size_t jz_patch = code.size();
    code.push_back(0);
    code.push_back(0);
    code.push_back(0);
    code.push_back(0);
    // G[0] = 42
    code.push_back(0x0c);
    code.push_back(42);
    code.push_back(0x15);
    code.push_back(0);
    code.push_back(0);
    // PrimSetDraw(7, 0) [syscall 0]
    code.push_back(0x0c);
    code.push_back(7);
    code.push_back(0x0c);
    code.push_back(0);
    code.push_back(0x03);
    code.push_back(0);
    code.push_back(0);
    // ControlMask(Int(0)) [syscall 1]
    code.push_back(0x0c);
    code.push_back(0);
    code.push_back(0x03);
    code.push_back(1);
    code.push_back(0);
    // ControlPulse() [syscall 2]
    code.push_back(0x03);
    code.push_back(2);
    code.push_back(0);
    // ThreadNext() [syscall 3]
    code.push_back(0x03);
    code.push_back(3);
    code.push_back(0);
    // ControlMask(Null) [syscall 1]
    code.push_back(0x08);
    code.push_back(0x03);
    code.push_back(1);
    code.push_back(0);
    code.push_back(0x04);  // ret

    const auto skip_pc = static_cast<uint32_t>(4u + code.size());
    code[jz_patch] = static_cast<uint8_t>(skip_pc & 0xFFu);
    code[jz_patch + 1] = static_cast<uint8_t>((skip_pc >> 8u) & 0xFFu);
    code[jz_patch + 2] = static_cast<uint8_t>((skip_pc >> 16u) & 0xFFu);
    code[jz_patch + 3] = static_cast<uint8_t>((skip_pc >> 24u) & 0xFFu);
    code.push_back(0x0c);
    code.push_back(99);
    code.push_back(0x15);
    code.push_back(0);
    code.push_back(0);
    code.push_back(0x04);

    const auto bin = BuildSyntheticHcb(
        code, 4, {{2, "PrimSetDraw"}, {1, "ControlMask"}, {0, "ControlPulse"}, {0, "ThreadNext"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

    MockRenderBackend render;
    MockInputBackend input;
    FvpVm vm(&prog, VmBackends{.render = &render, .input = &input});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);

    // Frame 1: PUSHI8 0 must NOT jump; PrimSetDraw(7, 0) sets visible=false;
    // ControlMask(Int(0)) passes 1; ControlPulse negates anim_dt (-16).
    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_EQ(vm.GetGlobalInt(0), 42);
    EXPECT_EQ(render.last_prim_draw_id, 7);
    EXPECT_FALSE(render.last_prim_draw_visible);
    EXPECT_EQ(input.last_control_mask, 1);
    EXPECT_EQ(input.control_pulse_calls, 1);
    EXPECT_EQ(render.last_anim_dt, -16);

    // Frame 2: ControlPulse was one-shot -> anim_dt is positive (+16); ControlMask(Null) passes 0.
    (void)vm.StepFrame(16);
    EXPECT_EQ(input.last_control_mask, 0);
    EXPECT_EQ(render.last_anim_dt, 16);
}

TEST(FvpVmTest, SaveCreateThreadNextWriteDataAndLoadResumesWithTempTrue) {
    // Minimal in-memory ISaveBackend for deterministic host verification.
    class MemSaveBackend final : public ISaveBackend {
       public:
        StatusCode ReadGlobalSave(std::vector<uint8_t>& out) const override {
            if (global.empty()) return StatusCode::kNotFound;
            out = global;
            return StatusCode::kOk;
        }
        StatusCode WriteGlobalSave(std::span<const uint8_t> bytes) override {
            global.assign(bytes.begin(), bytes.end());
            return StatusCode::kOk;
        }
        StatusCode ReadSlotSave(int32_t slot, std::vector<uint8_t>& out) const override {
            const auto it = slots.find(slot);
            if (it == slots.end()) return StatusCode::kNotFound;
            out = it->second;
            return StatusCode::kOk;
        }
        StatusCode WriteSlotSave(int32_t slot, std::span<const uint8_t> bytes) override {
            slots[slot].assign(bytes.begin(), bytes.end());
            return StatusCode::kOk;
        }
        bool SlotExists(int32_t slot) const override { return slots.contains(slot); }
        StatusCode DeleteSlotSave(int32_t slot) override {
            slots.erase(slot);
            return StatusCode::kOk;
        }

        std::vector<uint8_t> global;
        std::unordered_map<int32_t, std::vector<uint8_t>> slots;
    };

    // Syscalls: 0=SaveCreate(2), 1=SaveWrite(1), 2=SaveData(3), 3=Load(1), 4=ThreadNext(0)
    // Flow matches WhiteEternity.hcb 0x041310..0x04135a:
    //   Frame 1:
    //     G[0] = SaveData(1, 1, Null)   -> Null (slot 1 missing)
    //     G[1] = SaveData(7, 1, Null)   -> -1 (year missing)
    //     G[10] = 77                    (in-game Day 1 state)
    //     SaveCreate(0, "Day1Title")
    //     SaveCreate(2, "Day1Extra")
    //     SaveCreate(3, Null)
    //     ThreadNext()                  -> yields; snapshot captured here with temp = Bool(true)
    //   Frame 2 (live):
    //     L[0] = temp                   -> Null on live run; Bool(true) when restored via Load(1)!
    //     if (L[0] == true) { G[11] = G[10]; ret; }
    //     G[10] = 999                   (simulates entering Save UI, mutating state)
    //     SaveWrite(1)                  (writes staged Day 1 snapshot, NOT Save UI!)
    //     G[2] = SaveData(1, 1, Null)   -> Bool(true)
    //     G[3] = SaveData(4, 1, Null)   -> "Day1Title"
    //     G[4] = SaveData(6, 1, Null)   -> "Day1Extra"
    //     G[5] = SaveData(7, 1, Null)   -> year (>= 2024)
    //     G[6] = SaveData(8, 1, Null)   -> month (1..12)
    //     G[7] = SaveData(9, 1, Null)   -> day (1..31)
    //     G[8] = SaveData(10, 1, Null)  -> wDayOfWeek (0..6)
    //     G[9] = SaveData(11, 1, Null)  -> hour (0..23)
    //     G[12] = SaveData(12, 1, Null) -> min (0..59)
    //     Load(1)                       -> restores Day 1 snapshot (G[10]=77, PC right after
    //                                      ThreadNext, temp=Bool(true)) and stops Frame 2!
    //   Frame 3 (restored):
    //     L[0] = temp (Bool(true)) -> G[11] = G[10] (77); ret!
    std::vector<uint8_t> code;
    auto push_str = [&](std::string_view s) {
        code.push_back(0x0e);
        code.push_back(static_cast<uint8_t>(s.size() + 1u));
        for (char c : s) code.push_back(static_cast<uint8_t>(c));
        code.push_back(0);
    };
    auto emit_save_data = [&](uint8_t cmd, uint8_t slot, uint16_t dst_g) {
        code.push_back(0x0c);
        code.push_back(cmd);
        code.push_back(0x0c);
        code.push_back(slot);
        code.push_back(0x08);  // push0
        code.push_back(0x03);
        code.push_back(2);
        code.push_back(0);
        code.push_back(0x14);  // pushtemp
        code.push_back(0x15);  // popg dst_g
        code.push_back(static_cast<uint8_t>(dst_g & 0xFFu));
        code.push_back(static_cast<uint8_t>((dst_g >> 8u) & 0xFFu));
    };

    code.push_back(0x01);  // initstack 0, 1
    code.push_back(0);
    code.push_back(1);
    emit_save_data(1, 1, 0);  // G[0] = exists(1) -> Null
    emit_save_data(7, 1, 1);  // G[1] = year(1) -> -1
    // G[10] = 77
    code.push_back(0x0c);
    code.push_back(77);
    code.push_back(0x15);
    code.push_back(10);
    code.push_back(0);
    // SaveCreate(0, "Day1Title")
    code.push_back(0x0c);
    code.push_back(0);
    push_str("Day1Title");
    code.push_back(0x03);
    code.push_back(0);
    code.push_back(0);
    // SaveCreate(2, "Day1Extra")
    code.push_back(0x0c);
    code.push_back(2);
    push_str("Day1Extra");
    code.push_back(0x03);
    code.push_back(0);
    code.push_back(0);
    // SaveCreate(3, Null) + ThreadNext()
    code.push_back(0x0c);
    code.push_back(3);
    code.push_back(0x08);
    code.push_back(0x03);
    code.push_back(0);
    code.push_back(0);
    code.push_back(0x03);
    code.push_back(4);
    code.push_back(0);
    // After ThreadNext: L[0] = temp; if (L[0] == true) goto loaded_branch
    code.push_back(0x14);  // pushtemp
    code.push_back(0x16);  // popl 0
    code.push_back(0);
    code.push_back(0x10);  // pushl 0
    code.push_back(0);
    code.push_back(0x09);  // push1
    code.push_back(0x22);  // eq
    code.push_back(0x07);  // jz live_branch
    const size_t jz_live_patch = code.size();
    code.push_back(0);
    code.push_back(0);
    code.push_back(0);
    code.push_back(0);
    // Loaded branch: G[11] = G[10]; ret
    code.push_back(0x0f);
    code.push_back(10);
    code.push_back(0);
    code.push_back(0x15);
    code.push_back(11);
    code.push_back(0);
    code.push_back(0x04);
    // Live branch:
    const auto live_pc = static_cast<uint32_t>(4u + code.size());
    code[jz_live_patch] = static_cast<uint8_t>(live_pc & 0xFFu);
    code[jz_live_patch + 1] = static_cast<uint8_t>((live_pc >> 8u) & 0xFFu);
    code[jz_live_patch + 2] = static_cast<uint8_t>((live_pc >> 16u) & 0xFFu);
    code[jz_live_patch + 3] = static_cast<uint8_t>((live_pc >> 24u) & 0xFFu);
    // Mutate G[10] = 120 (Save UI state); SaveWrite(1); query SaveData(1/4/6/7..12); Load(1)
    code.push_back(0x0c);
    code.push_back(120);
    code.push_back(0x15);
    code.push_back(10);
    code.push_back(0);
    code.push_back(0x0c);
    code.push_back(1);
    code.push_back(0x03);
    code.push_back(1);
    code.push_back(0);
    emit_save_data(1, 1, 2);
    emit_save_data(4, 1, 3);
    emit_save_data(6, 1, 4);
    emit_save_data(7, 1, 5);
    emit_save_data(8, 1, 6);
    emit_save_data(9, 1, 7);
    emit_save_data(10, 1, 8);
    emit_save_data(11, 1, 9);
    emit_save_data(12, 1, 12);
    // Load(1)
    code.push_back(0x0c);
    code.push_back(1);
    code.push_back(0x03);
    code.push_back(3);
    code.push_back(0);
    code.push_back(0x04);

    const auto bin = BuildSyntheticHcb(
        code, 4,
        {{2, "SaveCreate"}, {1, "SaveWrite"}, {3, "SaveData"}, {1, "Load"}, {0, "ThreadNext"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

    MemSaveBackend mem_save;
    MockRenderBackend mock_render;
    mock_render.serialized_scene = {0x57, 0x45, 0x53, 0x43, 0x42};
    FvpVm vm(&prog, VmBackends{.render = &mock_render, .save = &mem_save});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);

    // Frame 1: checks missing slot 1, sets G[10]=77, stages SaveCreate(0/2/3)+ThreadNext.
    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_FALSE(FvpVm::IsTruthy(vm.GetGlobal(0)));  // Missing slot -> Null (falsy!)
    EXPECT_EQ(vm.GetGlobalInt(1), -1);               // Missing slot year -> -1
    EXPECT_FALSE(mem_save.SlotExists(1));

    // Frame 2: live branch writes slot 1, queries SaveData(1/4/6/7..12), then calls Load(1).
    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_TRUE(mem_save.SlotExists(1));
    EXPECT_EQ(mock_render.restored_scene, mock_render.serialized_scene);
    // Note: Load(1) restored volatile globals back to Day 1 snapshot (G[10]==77), so also verify
    // SaveData directly from disk via a second fresh VM or by inspecting before Load.
    EXPECT_EQ(vm.GetGlobalInt(10), 77);  // Restored from Day 1 snapshot, NOT 120!

    // Frame 3: resumed right after ThreadNext with temp == Bool(true) -> G[11] = G[10] (77)!
    (void)vm.StepFrame(16);
    EXPECT_EQ(vm.GetGlobalInt(11), 77);

    // Verify persisted slot 1 metadata via SaveData(1/4/6/7..12) on a fresh VM.
    std::vector<uint8_t> query_code;
    auto push_q = [&](uint8_t cmd, uint16_t dst_g) {
        query_code.push_back(0x0c);
        query_code.push_back(cmd);
        query_code.push_back(0x0c);
        query_code.push_back(1);
        query_code.push_back(0x08);
        query_code.push_back(0x03);
        query_code.push_back(0);
        query_code.push_back(0);
        query_code.push_back(0x14);
        query_code.push_back(0x15);
        query_code.push_back(static_cast<uint8_t>(dst_g & 0xFFu));
        query_code.push_back(static_cast<uint8_t>((dst_g >> 8u) & 0xFFu));
    };
    query_code.push_back(0x01);
    query_code.push_back(0);
    query_code.push_back(0);
    push_q(1, 0);
    push_q(4, 1);
    push_q(6, 2);
    push_q(7, 3);
    push_q(8, 4);
    push_q(9, 5);
    push_q(10, 6);
    push_q(11, 7);
    push_q(12, 8);
    query_code.push_back(0x04);

    const auto qbin = BuildSyntheticHcb(query_code, 4, {{3, "SaveData"}});
    HcbProgram qprog;
    ASSERT_EQ(HcbLoader::Parse(qbin, qprog), StatusCode::kOk);
    FvpVm qvm(&qprog, VmBackends{.save = &mem_save});
    ASSERT_EQ(qvm.Reset(), StatusCode::kOk);
    (void)qvm.StepFrame(16);

    SlotSaveData persisted_snap;
    ASSERT_EQ(SaveFormat::ParseSlotSave(mem_save.slots.at(1), persisted_snap), StatusCode::kOk);
    ASSERT_GT(persisted_snap.timestamp_unix, 0u);
    const auto saved_tt = static_cast<std::time_t>(persisted_snap.timestamp_unix);
    std::tm expected_tm{};
    ASSERT_NE(localtime_r(&saved_tt, &expected_tm), nullptr);

    EXPECT_TRUE(FvpVm::IsTruthy(qvm.GetGlobal(0)));
    EXPECT_EQ(qvm.ResolveRawString(qvm.GetGlobal(1)), "Day1Title");
    EXPECT_EQ(qvm.ResolveRawString(qvm.GetGlobal(2)), "Day1Extra");
    EXPECT_EQ(qvm.GetGlobalInt(3), expected_tm.tm_year + 1900);
    EXPECT_EQ(qvm.GetGlobalInt(4), expected_tm.tm_mon + 1);
    EXPECT_EQ(qvm.GetGlobalInt(5), expected_tm.tm_mday);
    EXPECT_EQ(qvm.GetGlobalInt(6), expected_tm.tm_wday);  // cmd 10 = wDayOfWeek (0..6)
    EXPECT_EQ(qvm.GetGlobalInt(7), expected_tm.tm_hour);  // cmd 11 = wHour (0..23)
    EXPECT_EQ(qvm.GetGlobalInt(8), expected_tm.tm_min);   // cmd 12 = wMinute (0..59)
}

TEST(FvpVmTest, AudioSilentOnNonMutingAudioStateBoolAndSkipVoiceSuppression) {
    // Syscalls: 0=AudioType(2), 1=AudioLoad(2), 2=AudioPlay(2), 3=AudioSilentOn(1),
    //           4=AudioState(1), 5=ThreadNext(0)
    // Frame 1 (normal): AudioType(3, 0/*kVoice*/); AudioSilentOn(3); AudioLoad(3, "voice/001");
    //                   AudioPlay(3, 0); G[0] = (AudioState(3) == Bool(true)); ThreadNext()
    // Frame 2 (Ctrl held -> fast-skip): AudioLoad(3, "voice/002"); AudioPlay(3, 0);
    //                                   AudioType(0, 1/*kBgm*/); AudioLoad(0, "BGM/001"); ret
    std::vector<uint8_t> code;
    auto push_sc = [&](uint16_t id) {
        code.push_back(0x03);
        code.push_back(static_cast<uint8_t>(id & 0xFFu));
        code.push_back(static_cast<uint8_t>((id >> 8u) & 0xFFu));
    };
    auto push_str = [&](std::string_view s) {
        code.push_back(0x0e);
        code.push_back(static_cast<uint8_t>(s.size() + 1u));
        code.insert(code.end(), s.begin(), s.end());
        code.push_back('\0');
    };
    code.insert(code.end(), {0x01, 0, 0});  // initstack
    // AudioType(3, 0)
    code.insert(code.end(), {0x0c, 3, 0x0c, 0});
    push_sc(0);
    // AudioSilentOn(3) — must NOT mute!
    code.insert(code.end(), {0x0c, 3});
    push_sc(3);
    // AudioLoad(3, "voice/001"), AudioPlay(3, 0)
    code.insert(code.end(), {0x0c, 3});
    push_str("voice/001");
    push_sc(1);
    code.insert(code.end(), {0x0c, 3, 0x08});
    push_sc(2);
    // G[0] = (AudioState(3) == Bool(true))
    code.insert(code.end(), {0x0c, 3});
    push_sc(4);
    code.insert(code.end(), {0x14, 0x09, 0x22, 0x15, 0, 0});
    // ThreadNext()
    push_sc(5);
    // Frame 2 (fast-skip active): voice/002 must be suppressed, BGM/001 must still load!
    code.insert(code.end(), {0x0c, 3});
    push_str("voice/002");
    push_sc(1);
    code.insert(code.end(), {0x0c, 3, 0x08});
    push_sc(2);
    code.insert(code.end(), {0x0c, 0, 0x0c, 1});
    push_sc(0);
    code.insert(code.end(), {0x0c, 0});
    push_str("BGM/001");
    push_sc(1);
    code.push_back(0x04);

    const auto bin = BuildSyntheticHcb(code, 4,
                                       {{2, "AudioType"},
                                        {2, "AudioLoad"},
                                        {2, "AudioPlay"},
                                        {1, "AudioSilentOn"},
                                        {1, "AudioState"},
                                        {0, "ThreadNext"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

    MockAudioBackend audio;
    MockInputBackend input;
    audio.audio_state_result = 1;
    FvpVm vm(&prog, VmBackends{.audio = &audio, .input = &input});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);

    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_EQ(audio.audio_silent_calls, 0);
    EXPECT_TRUE(FvpVm::IsTruthy(vm.GetGlobal(0)));
    ASSERT_EQ(audio.audio_loads.size(), 1u);
    EXPECT_EQ(audio.audio_loads[0].second, "voice/001");
    ASSERT_EQ(audio.audio_plays.size(), 1u);

    // Frame 2 with Ctrl held: IsFastSkipping() suppresses voice/002, keeps BGM/001.
    input.state = InputBitMask(InputBit::kCtrl);
    EXPECT_TRUE(vm.IsFastSkipping());
    (void)vm.StepFrame(16);
    ASSERT_EQ(audio.audio_loads.size(), 2u);
    EXPECT_EQ(audio.audio_loads[1].second, "BGM/001");
    EXPECT_EQ(audio.audio_plays.size(), 1u);
}

TEST(FvpVmTest, DissolveArgOrderMotionAlphaBoolTypeTextSpeedTimersAndFastSkip) {
    // Syscalls: 0=Dissolve(7), 1=DissolveWait(1), 2=MotionAlpha(6), 3=TextSpeed(2),
    //           4=TextSkip(2), 5=TimerSet(2), 6=TimerGet(2), 7=ThreadSleep(1), 8=ThreadNext(0)
    std::vector<uint8_t> code;
    auto push_sc = [&](uint16_t id) {
        code.push_back(0x03);
        code.push_back(static_cast<uint8_t>(id & 0xFFu));
        code.push_back(static_cast<uint8_t>((id >> 8u) & 0xFFu));
    };
    code.insert(code.end(), {0x01, 0, 0});  // initstack
    // Dissolve(500, color_id=1, Null, Null, Null, Null, Null) -> type=3, dur=500, p3=1
    code.insert(code.end(), {0x0b, 0xF4, 0x01, 0x0c, 1, 0x08, 0x08, 0x08, 0x08, 0x08});
    push_sc(0);
    // DissolveWait(Null) -> non-blocking query Bool(true) -> G[0]
    code.push_back(0x08);
    push_sc(1);
    code.insert(code.end(), {0x14, 0x15, 0, 0});
    // MotionAlpha(551, 0, 255, 200, Bool(true), Null) -> arg4 Bool(true) MUST map to type=0!
    code.insert(code.end(),
                {0x0b, 0x27, 0x02, 0x0c, 0, 0x0b, 0xFF, 0x00, 0x0b, 0xC8, 0x00, 0x09, 0x08});
    push_sc(2);
    // TextSpeed(0, -1) -> reads system_flags[0]==0 -> instant (0)
    code.insert(code.end(), {0x0c, 0, 0x0c, 0xFF});
    push_sc(3);
    // TextSkip(0, 3) -> stores mask 3, does NOT latch permanent instant skip!
    code.insert(code.end(), {0x0c, 0, 0x0c, 3});
    push_sc(4);
    // TimerSet(1, 1000)
    code.insert(code.end(), {0x0c, 1, 0x0b, 0xE8, 0x03});
    push_sc(5);
    // ThreadNext()
    push_sc(8);
    // Frame 2: TimerGet(1, 100) -> G[1] (after 250ms = 25); ThreadSleep(2000)
    code.insert(code.end(), {0x0c, 1, 0x0c, 100});
    push_sc(6);
    code.insert(code.end(), {0x14, 0x15, 1, 0});
    code.insert(code.end(), {0x0b, 0xD0, 0x07});
    push_sc(7);
    // Frame 3 (with Ctrl fast-skip): wakes immediately from ThreadSleep(2000), sets G[2]=99!
    code.insert(code.end(), {0x0c, 99, 0x15, 2, 0});
    code.push_back(0x04);

    const auto bin = BuildSyntheticHcb(code, 4,
                                       {{7, "Dissolve"},
                                        {1, "DissolveWait"},
                                        {6, "MotionAlpha"},
                                        {2, "TextSpeed"},
                                        {2, "TextSkip"},
                                        {2, "TimerSet"},
                                        {2, "TimerGet"},
                                        {1, "ThreadSleep"},
                                        {0, "ThreadNext"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

    MockRenderBackend render;
    MockInputBackend input;
    render.text_test_active = true;
    FvpVm vm(&prog, VmBackends{.render = &render, .input = &input});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);

    // Frame 1 (250ms): verify Dissolve args, MotionAlpha Bool->0, TextSpeed(-1)->0, TextSkip(3)
    ASSERT_TRUE(vm.StepFrame(250));
    EXPECT_EQ(render.last_dissolve.type, 3);
    EXPECT_EQ(render.last_dissolve.duration_ms, 500);
    EXPECT_EQ(render.last_dissolve.p3, 1);
    EXPECT_TRUE(FvpVm::IsTruthy(vm.GetGlobal(0)));
    EXPECT_EQ(render.last_motion_alpha_prim, 551);
    EXPECT_EQ(render.last_motion_alpha_ease, 0);
    EXPECT_EQ(render.last_text_speed, 0);
    EXPECT_FALSE(render.last_text_skip);

    // Frame 2: TimerGet(1, 100) == 25, click triggers per-line TextSkip, thread enters sleep(2000).
    input.down = InputBitMask(InputBit::kMouseLeft);
    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_EQ(vm.GetGlobalInt(1), 25);
    EXPECT_TRUE(render.last_text_skip);
    EXPECT_TRUE(vm.NeedsImmediateTick());
    EXPECT_EQ(vm.GetGlobalInt(2), 0);

    // Frame 3: Ctrl held -> IsFastSkipping() wakes ThreadSleep(2000) immediately!
    input.down = 0;
    input.state = InputBitMask(InputBit::kCtrl);
    EXPECT_TRUE(vm.IsFastSkipping());
    (void)vm.StepFrame(16);
    EXPECT_EQ(vm.GetGlobalInt(2), 99);
}

TEST(FvpVmTest, MovieAndMovieStateReturnBoolAndDistinguishReadyVsFinished) {
    // Mirrors WhiteEternity.hcb 0x064c08..0x064d1a & AstralAirFinale.hcb 0x07b0fe..0x07b210:
    //   if (Movie("movie/01.wmv", Null) == Null) { G[0] = -1; ret; }
    //   while (MovieState(0) != Bool(true)) ThreadNext();
    //   G[0] = 1;  // curtain lifted!
    //   while (MovieState(1) != Bool(true)) ThreadNext();
    //   G[0] = 2;  // playback completed!
    //   ret
    std::vector<uint8_t> code;
    auto push_sc = [&](uint16_t id) {
        code.push_back(0x03);
        code.push_back(static_cast<uint8_t>(id & 0xFFu));
        code.push_back(static_cast<uint8_t>((id >> 8u) & 0xFFu));
    };
    auto push_str = [&](std::string_view s) {
        code.push_back(0x0e);
        code.push_back(static_cast<uint8_t>(s.size() + 1u));
        code.insert(code.end(), s.begin(), s.end());
        code.push_back('\0');
    };
    auto push_u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            code.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
        }
    };
    auto patch_u32 = [&](size_t at, uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            code[at + i] = static_cast<uint8_t>((v >> (i * 8)) & 0xFFu);
        }
    };

    code.insert(code.end(), {0x01, 0, 0});  // initstack
    // Movie("movie/01.wmv", Null)
    push_str("movie/01.wmv");
    code.push_back(0x08);
    push_sc(0);
    // if (temp == Null) -> fail_label
    code.insert(code.end(), {0x14, 0x08, 0x22, 0x07});
    const size_t ok_jmp_patch = code.size();
    push_u32(0);
    code.insert(code.end(), {0x0c, 0xFF, 0x15, 0, 0, 0x04});  // G[0] = -1; ret

    // wait_ready loop: while (MovieState(0) != Bool(true)) ThreadNext();
    const uint32_t wait_ready_pc = static_cast<uint32_t>(4u + code.size());
    patch_u32(ok_jmp_patch, wait_ready_pc);
    code.insert(code.end(), {0x0c, 0});
    push_sc(1);
    code.insert(code.end(), {0x14, 0x09, 0x23, 0x07});
    const size_t ready_done_patch = code.size();
    push_u32(0);
    push_sc(2);  // ThreadNext()
    code.push_back(0x06);
    push_u32(wait_ready_pc);

    // G[0] = 1 (black curtain lifted!)
    const uint32_t after_ready_pc = static_cast<uint32_t>(4u + code.size());
    patch_u32(ready_done_patch, after_ready_pc);
    code.insert(code.end(), {0x0c, 1, 0x15, 0, 0});

    // wait_end loop: while (MovieState(1) != Bool(true)) ThreadNext();
    const uint32_t wait_end_pc = static_cast<uint32_t>(4u + code.size());
    code.insert(code.end(), {0x0c, 1});
    push_sc(1);
    code.insert(code.end(), {0x14, 0x09, 0x23, 0x07});
    const size_t end_done_patch = code.size();
    push_u32(0);
    push_sc(2);  // ThreadNext()
    code.push_back(0x06);
    push_u32(wait_end_pc);

    // G[0] = 2; ret
    const uint32_t after_end_pc = static_cast<uint32_t>(4u + code.size());
    patch_u32(end_done_patch, after_end_pc);
    code.insert(code.end(), {0x0c, 2, 0x15, 0, 0, 0x04});

    const auto bin =
        BuildSyntheticHcb(code, 4, {{2, "Movie"}, {1, "MovieState"}, {0, "ThreadNext"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

    MockVideoBackend video;
    FvpVm vm(&prog, VmBackends{.video = &video});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);

    // Frame 1: Movie opens, first frame not ready yet -> stays in MovieState(0) wait (G[0]==0).
    ASSERT_TRUE(vm.StepFrame(16));
    ASSERT_EQ(video.opened.size(), 1u);
    EXPECT_EQ(video.opened[0], "movie/01.wmv");
    EXPECT_EQ(vm.GetGlobalInt(0), 0);

    // Frame 2: First frame arrives -> MovieState(0) == Bool(true) -> lifts curtain (G[0]==1),
    //          then enters MovieState(1) playback wait!
    video.ready = true;
    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_EQ(vm.GetGlobalInt(0), 1);

    // Frame 3: Still playing -> stays at G[0]==1.
    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_EQ(vm.GetGlobalInt(0), 1);

    // Frame 4: Video finishes -> MovieState(1) == Bool(true) -> G[0]==2 and exits cleanly.
    video.playing = false;
    (void)vm.StepFrame(16);
    EXPECT_EQ(vm.GetGlobalInt(0), 2);

    // Failure path: MovieOpen returns false -> Movie() == Null -> G[0] == -1.
    video.open_result = false;
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);
    (void)vm.StepFrame(16);
    EXPECT_EQ(vm.GetGlobalInt(0), -1);
}

TEST(FvpVmTest, SaveThumbSizeCreateWriteAndSaveData13LoadsThumbnailIntoGraphSlot) {
    class MemSaveBackend final : public ISaveBackend {
       public:
        StatusCode ReadGlobalSave(std::vector<uint8_t>& out) const override {
            if (global.empty()) return StatusCode::kNotFound;
            out = global;
            return StatusCode::kOk;
        }
        StatusCode WriteGlobalSave(std::span<const uint8_t> bytes) override {
            global.assign(bytes.begin(), bytes.end());
            return StatusCode::kOk;
        }
        StatusCode ReadSlotSave(int32_t slot, std::vector<uint8_t>& out) const override {
            const auto it = slots.find(slot);
            if (it == slots.end()) return StatusCode::kNotFound;
            out = it->second;
            return StatusCode::kOk;
        }
        StatusCode WriteSlotSave(int32_t slot, std::span<const uint8_t> bytes) override {
            slots[slot].assign(bytes.begin(), bytes.end());
            return StatusCode::kOk;
        }
        bool SlotExists(int32_t slot) const override { return slots.contains(slot); }
        StatusCode DeleteSlotSave(int32_t slot) override {
            slots.erase(slot);
            return StatusCode::kOk;
        }
        std::vector<uint8_t> global;
        std::unordered_map<int32_t, std::vector<uint8_t>> slots;
    };

    // Syscalls: 0=SaveThumbSize(2), 1=SaveCreate(2), 2=ThreadNext(0), 3=SaveWrite(1), 4=SaveData(3)
    // Frame 1: SaveThumbSize(160, 90); SaveCreate(3, Null); ThreadNext()
    // Frame 2: SaveWrite(1); G[0] = SaveData(13, 1, 77); G[1] = SaveData(13, 2, 78); ret
    std::vector<uint8_t> code;
    auto push_sc = [&](uint16_t id) {
        code.push_back(0x03);
        code.push_back(static_cast<uint8_t>(id & 0xFFu));
        code.push_back(static_cast<uint8_t>((id >> 8u) & 0xFFu));
    };
    code.insert(code.end(), {0x01, 0, 0});              // initstack
    code.insert(code.end(), {0x0b, 160, 0, 0x0c, 90});  // SaveThumbSize(160, 90)
    push_sc(0);
    code.insert(code.end(), {0x0c, 3, 0x08});  // SaveCreate(3, Null)
    push_sc(1);
    push_sc(2);                          // ThreadNext()
    code.insert(code.end(), {0x0c, 1});  // SaveWrite(1)
    push_sc(3);
    code.insert(code.end(), {0x0c, 13, 0x0c, 1, 0x0c, 77});  // SaveData(13, 1, 77)
    push_sc(4);
    code.insert(code.end(), {0x14, 0x15, 0, 0});
    code.insert(code.end(), {0x0c, 13, 0x0c, 2, 0x0c, 78});  // SaveData(13, 2, 78) (empty slot!)
    push_sc(4);
    code.insert(code.end(), {0x14, 0x15, 1, 0, 0x04});

    const auto bin = BuildSyntheticHcb(code, 4,
                                       {{2, "SaveThumbSize"},
                                        {2, "SaveCreate"},
                                        {0, "ThreadNext"},
                                        {1, "SaveWrite"},
                                        {3, "SaveData"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

    MockRenderBackend render;
    render.custom_thumb_rgba.resize(160u * 90u * 4u);
    for (size_t i = 0; i < render.custom_thumb_rgba.size(); ++i) {
        render.custom_thumb_rgba[i] = static_cast<uint8_t>((i * 37u + 13u) & 0xFFu);
    }
    MemSaveBackend mem_save;
    FvpVm vm(&prog, VmBackends{.render = &render, .save = &mem_save});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);

    ASSERT_TRUE(vm.StepFrame(16));
    (void)vm.StepFrame(16);

    EXPECT_TRUE(FvpVm::IsTruthy(vm.GetGlobal(0)));
    EXPECT_FALSE(FvpVm::IsTruthy(vm.GetGlobal(1)));
    EXPECT_EQ(render.last_rgba_slot, 77);
    EXPECT_EQ(render.last_rgba_w, 160);
    EXPECT_EQ(render.last_rgba_h, 90);
    EXPECT_EQ(render.last_rgba_pixels, render.custom_thumb_rgba);
}

TEST(FvpVmTest, ExitModeModalAndThreadExitZeroRequestsCleanExit) {
    class CountingSaveBackend final : public ISaveBackend {
       public:
        StatusCode ReadGlobalSave(std::vector<uint8_t>&) const override {
            return StatusCode::kNotFound;
        }
        StatusCode WriteGlobalSave(std::span<const uint8_t> bytes) override {
            ++global_writes;
            last_global.assign(bytes.begin(), bytes.end());
            return StatusCode::kOk;
        }
        StatusCode ReadSlotSave(int32_t, std::vector<uint8_t>&) const override {
            return StatusCode::kNotFound;
        }
        StatusCode WriteSlotSave(int32_t, std::span<const uint8_t>) override {
            return StatusCode::kOk;
        }
        bool SlotExists(int32_t) const override { return false; }
        StatusCode DeleteSlotSave(int32_t) override { return StatusCode::kOk; }
        int32_t global_writes = 0;
        std::vector<uint8_t> last_global;
    };

    // Syscalls: 0=ExitMode(1), 1=ThreadStart(2), 2=ThreadNext(0), 3=ThreadExit(1)
    // Main thread (tid 0):
    //   Frame 1: G[0] = ExitMode(0) (Null); G[1] = ExitMode(0) (after RequestWindowClose -> True);
    //            G[2] = ExitMode(0) (cleared -> Null); ThreadStart(1, worker); ExitMode(3);
    //            ThreadNext()
    //   Frame 2: ExitMode(4) (Cancel/No: MUST NOT quit, resumes worker); ThreadNext()
    //   Frame 3: ThreadNext() (worker increments G[3] again)
    //   Frame 4: ThreadExit(0) (Yes -> ExitFunc end: flushes save.bin, stops worker, sets exit!)
    std::vector<uint8_t> code;
    auto push_sc = [&](uint16_t id) {
        code.push_back(0x03);
        code.push_back(static_cast<uint8_t>(id & 0xFFu));
        code.push_back(static_cast<uint8_t>((id >> 8u) & 0xFFu));
    };
    auto push_u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            code.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
        }
    };

    code.insert(code.end(), {0x01, 0, 0});  // initstack 0, 0
    // G[0] = ExitMode(0)
    code.insert(code.end(), {0x0c, 0});
    push_sc(0);
    code.insert(code.end(), {0x14, 0x15, 0, 0});
    push_sc(2);  // ThreadNext() -> host calls RequestWindowClose() between Frame 1 and Frame 2
    // G[1] = ExitMode(0) (True)
    code.insert(code.end(), {0x0c, 0});
    push_sc(0);
    code.insert(code.end(), {0x14, 0x15, 1, 0});
    // G[2] = ExitMode(0) (Null again)
    code.insert(code.end(), {0x0c, 0});
    push_sc(0);
    code.insert(code.end(), {0x14, 0x15, 2, 0});
    // ThreadStart(1, worker_pc)
    code.insert(code.end(), {0x0c, 1, 0x0a});
    const size_t worker_pc_patch = code.size();
    push_u32(0);
    push_sc(1);
    // ExitMode(3) -> pauses worker thread 1 during Frame 2!
    code.insert(code.end(), {0x0c, 3});
    push_sc(0);
    push_sc(2);  // ThreadNext() (end of Frame 2)
    // ExitMode(4) -> Cancel/No resumes worker thread 1 in Frame 3 (MUST NOT exit!)
    code.insert(code.end(), {0x0c, 4});
    push_sc(0);
    push_sc(2);  // ThreadNext() (end of Frame 3)
    // ThreadExit(0) -> clean game exit in Frame 4!
    code.insert(code.end(), {0x0c, 0});
    push_sc(3);
    code.push_back(0x04);

    // Worker thread (tid 1): infinite loop G[3] += 1; ThreadNext();
    const uint32_t worker_pc = static_cast<uint32_t>(4u + code.size());
    for (int i = 0; i < 4; ++i) {
        code[worker_pc_patch + i] = static_cast<uint8_t>((worker_pc >> (i * 8)) & 0xFFu);
    }
    code.insert(code.end(), {0x01, 0, 0});
    const uint32_t loop_pc = static_cast<uint32_t>(4u + code.size());
    code.insert(code.end(), {0x0f, 3, 0, 0x0c, 1, 0x1a, 0x15, 3, 0});  // G[3] = G[3] + 1
    push_sc(2);                                                        // ThreadNext()
    code.push_back(0x06);                                              // JMP loop_pc
    push_u32(loop_pc);

    const auto bin = BuildSyntheticHcb(
        code, 4, {{1, "ExitMode"}, {2, "ThreadStart"}, {0, "ThreadNext"}, {1, "ThreadExit"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

    CountingSaveBackend save;
    FvpVm vm(&prog, VmBackends{.save = &save});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);

    // Frame 1: ExitMode(0) == Null.
    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_FALSE(FvpVm::IsTruthy(vm.GetGlobal(0)));
    EXPECT_FALSE(vm.HasExitRequested());

    // Frame 2: RequestWindowClose -> ExitMode(0) == True once then Null; ExitMode(3) freezes tid 1.
    vm.RequestWindowClose();
    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_EQ(static_cast<ValueTag>(vm.GetGlobal(1).tag), ValueTag::kBool);
    EXPECT_FALSE(FvpVm::IsTruthy(vm.GetGlobal(2)));
    EXPECT_EQ(vm.GetGlobalInt(3), 0);  // worker was paused by ExitMode(3)!
    EXPECT_FALSE(vm.HasExitRequested());

    // Frame 3: ExitMode(4) (Cancel/No) resumes worker and MUST NOT request exit!
    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_EQ(vm.GetGlobalInt(3), 1);  // worker resumed!
    EXPECT_FALSE(vm.HasExitRequested());
    EXPECT_TRUE(vm.IsRunning());

    // Frame 4: ThreadExit(0) stops VM + worker, flushes global save, sets HasExitRequested()!
    EXPECT_FALSE(vm.StepFrame(16));
    EXPECT_TRUE(vm.HasExitRequested());
    EXPECT_TRUE(vm.ExitRequested());
    EXPECT_FALSE(vm.IsRunning());
    EXPECT_EQ(vm.ActiveThreadCount(), 0);
    EXPECT_EQ(save.global_writes, 1);
}

TEST(FvpVmTest, TextTestReadBitsetAndReadOnlySkipStopsAtUnreadBaseAndFd) {
    // Helper to build a synthetic HCB with configurable volatile/non-volatile global counts
    // matching Base (1867/2060) and FD (1935/2813).
    auto build_hcb_with_globals = [](const std::vector<uint8_t>& code, uint16_t vol_count,
                                     uint16_t nv_count,
                                     const std::vector<std::pair<uint8_t, std::string>>& scs) {
        std::vector<uint8_t> buf;
        auto push_u16 = [&](uint16_t v) {
            buf.push_back(static_cast<uint8_t>(v & 0xFFu));
            buf.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
        };
        auto push_u32 = [&](uint32_t v) {
            for (int i = 0; i < 4; ++i) {
                buf.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
            }
        };
        push_u32(static_cast<uint32_t>(4u + code.size()));
        buf.insert(buf.end(), code.begin(), code.end());
        push_u32(4u);  // entry_point
        push_u16(vol_count);
        push_u16(nv_count);
        push_u16(14u);
        buf.push_back(5u);
        buf.insert(buf.end(), {'T', 'e', 's', 't', '\0'});
        push_u16(static_cast<uint16_t>(scs.size()));
        for (const auto& [argc, name] : scs) {
            buf.push_back(argc);
            buf.push_back(static_cast<uint8_t>(name.size() + 1u));
            buf.insert(buf.end(), name.begin(), name.end());
            buf.push_back('\0');
        }
        push_u16(0u);
        return buf;
    };

    // Part 1: Verify TextTest(ConstStr) marks read_bitset and returns Bool(true) ONLY when unread,
    //         Null when already read, while TextTest(Int) delegates to renderer typewriter state.
    std::vector<uint8_t> code;
    auto push_sc = [&](uint16_t id) {
        code.push_back(0x03);
        code.push_back(static_cast<uint8_t>(id & 0xFFu));
        code.push_back(static_cast<uint8_t>((id >> 8u) & 0xFFu));
    };
    code.insert(code.end(), {0x01, 0, 0});  // initstack 0, 0
    // G[237] = ConstStr("Line1") (payload points to string text after opcode 0x0e + len byte)
    const uint32_t line1_offset = static_cast<uint32_t>(4u + code.size() + 2u);
    code.insert(code.end(), {0x0e, 6, 'L', 'i', 'n', 'e', '1', '\0'});
    code.insert(code.end(), {0x15, 237, 0});  // POPG G[237]
    // First visit: G[0] = TextTest(G[237]) -> Bool(true) (UNREAD / 未読)
    code.insert(code.end(), {0x0f, 237, 0});
    push_sc(0);
    code.insert(code.end(), {0x14, 0x15, 0, 0});
    // Second visit: G[1] = TextTest(G[237]) -> Null (ALREADY READ / 既読)
    code.insert(code.end(), {0x0f, 237, 0});
    push_sc(0);
    code.insert(code.end(), {0x14, 0x15, 1, 0});
    // Renderer fallback: G[2] = TextTest(Int(0)) -> ren->TextTest(0)
    code.insert(code.end(), {0x0c, 0});
    push_sc(0);
    code.insert(code.end(), {0x14, 0x15, 2, 0});
    // Keep thread alive for IsFastSkipping() matrix verification via ThreadNext loop
    const uint32_t spin_pc = static_cast<uint32_t>(4u + code.size());
    push_sc(1);  // ThreadNext()
    code.push_back(0x06);
    for (int i = 0; i < 4; ++i) {
        code.push_back(static_cast<uint8_t>((spin_pc >> (i * 8)) & 0xFFu));
    }

    struct EditionCase {
        uint16_t vol_count;
        uint16_t nv_count;
        uint16_t skip_mode_g;
        uint16_t skip_active_g;
        uint16_t ctrl_all_g;
    };
    const EditionCase cases[] = {
        {1867u, 2060u, 1883u, 1884u, 1904u},  // Base (WhiteEternity.hcb)
        {1935u, 2813u, 1951u, 1952u, 1970u},  // FD (AstralAirFinale.hcb)
    };

    for (const auto& ed : cases) {
        const auto bin = build_hcb_with_globals(code, ed.vol_count, ed.nv_count,
                                                {{1, "TextTest"}, {0, "ThreadNext"}});
        HcbProgram prog;
        ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

        MockRenderBackend render;
        MockInputBackend input;
        render.text_test_active = true;

        FvpVm vm(&prog, VmBackends{.render = &render, .input = &input});
        ASSERT_EQ(vm.Reset(), StatusCode::kOk);
        ASSERT_TRUE(vm.StepFrame(16));

        // 1. TextTest(ConstStr) semantics
        EXPECT_EQ(static_cast<ValueTag>(vm.GetGlobal(0).tag), ValueTag::kBool);
        EXPECT_EQ(static_cast<ValueTag>(vm.GetGlobal(1).tag), ValueTag::kNull);
        EXPECT_TRUE(vm.GlobalSave().IsTextRead(line1_offset));
        EXPECT_EQ(static_cast<ValueTag>(vm.GetGlobal(2).tag), ValueTag::kBool);

        // 2. Read-only mode (G[skip_mode] = 0, G[ctrl_all] = Null):
        vm.SetGlobalInt(ed.skip_mode_g, 0);
        vm.SetGlobal(ed.ctrl_all_g, FvpVm::MakeNull());

        // 2a. In-game SKIP ON + READ line (G[239] == Null) -> fast-skip active!
        vm.SetGlobalInt(ed.skip_active_g, 1);
        vm.SetGlobal(239, FvpVm::MakeNull());
        EXPECT_TRUE(vm.IsFastSkipping());

        // 2b. In-game SKIP ON + UNREAD line (G[239] == Bool(true)) -> MUST STOP!
        vm.SetGlobal(239, FvpVm::MakeBool(true));
        EXPECT_FALSE(vm.IsFastSkipping());
        ASSERT_TRUE(vm.StepFrame(16));
        EXPECT_GT(render.last_anim_dt, 0);

        // 2c. In-game SKIP ON + UNREAD line + 全部跳过 (G[skip_mode] = 1) -> fast-skip active!
        vm.SetGlobalInt(ed.skip_mode_g, 1);
        EXPECT_TRUE(vm.IsFastSkipping());

        // 2d. Ctrl held + read-only (G[skip_mode] = 0, G[ctrl_all] = Null) + UNREAD -> MUST STOP!
        vm.SetGlobalInt(ed.skip_active_g, 0);
        vm.SetGlobalInt(ed.skip_mode_g, 0);
        input.state = InputBitMask(InputBit::kCtrl);
        EXPECT_FALSE(vm.IsFastSkipping());
        ASSERT_TRUE(vm.StepFrame(16));
        EXPECT_GT(render.last_anim_dt, 0);

        // 2e. Ctrl held + READ line (G[239] == Null) -> fast-skip active!
        vm.SetGlobal(239, FvpVm::MakeNull());
        EXPECT_TRUE(vm.IsFastSkipping());

        // 2f. Ctrl held + UNREAD line + Ctrl全部跳过 (G[ctrl_all] = Bool(true)) -> fast-skip!
        vm.SetGlobal(239, FvpVm::MakeBool(true));
        vm.SetGlobal(ed.ctrl_all_g, FvpVm::MakeBool(true));
        EXPECT_TRUE(vm.IsFastSkipping());
    }
}

TEST(FvpVmTest, BacklogHistoryRingBufferAndQuickBarHoverBlocksDialogueAdvance) {
    // Part 1: Backlog HistorySet / HistoryGet across 5 dialogue lines (including unvoiced
    // narration with speaker=Null, voice=Null), matching WhiteEternity.hcb 0x05c3ec..0x05c932
    // & 0x09eeb6..0x0a023b!
    // Syscalls: 0=HistorySet(2), 1=HistoryGet(2), 2=TextPrint(2)
    std::vector<uint8_t> code;
    auto push_sc = [&](uint16_t id) {
        code.push_back(0x03);
        code.push_back(static_cast<uint8_t>(id & 0xFFu));
        code.push_back(static_cast<uint8_t>((id >> 8u) & 0xFFu));
    };
    auto push_str = [&](const std::string& s) {
        code.push_back(0x0e);
        code.push_back(static_cast<uint8_t>(s.size() + 1u));
        code.insert(code.end(), s.begin(), s.end());
        code.push_back('\0');
    };
    code.insert(code.end(), {0x01, 0, 0});  // initstack 0, 0

    // Push 5 lines: lines 1..4 voiced with speaker; line 5 narration (Null speaker, Null voice)
    for (int i = 1; i <= 5; ++i) {
        code.insert(code.end(), {0x0c, 0});
        if (i == 5) {
            code.push_back(0x08);  // Null speaker (narration)
        } else {
            push_str("Speaker" + std::to_string(i));
        }
        push_sc(0);  // HistorySet(0, speaker)

        code.insert(code.end(), {0x0c, 1});
        push_str("Line" + std::to_string(i));
        push_sc(0);  // HistorySet(1, text)

        code.insert(code.end(), {0x0c, 2});
        if (i == 5) {
            code.push_back(0x08);  // Null voice
        } else {
            push_str("v00" + std::to_string(i));
        }
        push_sc(0);  // HistorySet(2, voice)

        if (i < 5) {
            // Commit entry at end of line (WhiteEternity.hcb 0x05c932: HistorySet(Null, Null))
            code.insert(code.end(), {0x08, 0x08});
            push_sc(0);
        }
    }

    // G[0] = HistoryGet(Null, Null) -> count (5)
    code.insert(code.end(), {0x08, 0x08});
    push_sc(1);
    code.insert(code.end(), {0x14, 0x15, 0, 0});

    // Read all 5 entries newest-first (idx 0..4) into TextPrint(20+idx, text) & globals
    for (uint8_t idx = 0; idx < 5; ++idx) {
        // TextPrint(20 + idx, HistoryGet(1, idx))
        code.insert(code.end(), {0x0c, static_cast<uint8_t>(20 + idx)});
        code.insert(code.end(), {0x0c, 1, 0x0c, idx});
        push_sc(1);
        code.push_back(0x14);  // PUSHTEMP
        push_sc(2);            // TextPrint
    }
    // Check newest (idx 0 = narration): G[1] = HistoryGet(0, 0) (""), G[2] = HistoryGet(2, 0)
    // (Null)
    code.insert(code.end(), {0x0c, 0, 0x0c, 0});
    push_sc(1);
    code.insert(code.end(), {0x14, 0x15, 1, 0});
    code.insert(code.end(), {0x0c, 2, 0x0c, 0});
    push_sc(1);
    code.insert(code.end(), {0x14, 0x15, 2, 0});
    // Check oldest (idx 4 = Line 1): G[3] = HistoryGet(0, 4) ("Speaker1"), G[4] = HistoryGet(2, 4)
    code.insert(code.end(), {0x0c, 0, 0x0c, 4});
    push_sc(1);
    code.insert(code.end(), {0x14, 0x15, 3, 0});
    code.insert(code.end(), {0x0c, 2, 0x0c, 4});
    push_sc(1);
    code.insert(code.end(), {0x14, 0x15, 4, 0});
    code.push_back(0x04);

    const auto bin =
        BuildSyntheticHcb(code, 4, {{2, "HistorySet"}, {2, "HistoryGet"}, {2, "TextPrint"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

    MockRenderBackend render;
    FvpVm vm(&prog, VmBackends{.render = &render});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);
    (void)vm.StepFrame(16);

    EXPECT_EQ(vm.GetGlobalInt(0), 5);
    EXPECT_EQ(vm.ResolveRawString(vm.GetGlobal(1)), "");
    EXPECT_EQ(static_cast<ValueTag>(vm.GetGlobal(2).tag), ValueTag::kNull);
    EXPECT_EQ(vm.ResolveRawString(vm.GetGlobal(3)), "Speaker1");
    EXPECT_EQ(vm.ResolveRawString(vm.GetGlobal(4)), "v001");
    ASSERT_EQ(render.printed_texts.size(), 5u);
    EXPECT_EQ(render.printed_texts[0], std::make_pair(20, std::string("Line5")));
    EXPECT_EQ(render.printed_texts[1], std::make_pair(21, std::string("Line4")));
    EXPECT_EQ(render.printed_texts[2], std::make_pair(22, std::string("Line3")));
    EXPECT_EQ(render.printed_texts[3], std::make_pair(23, std::string("Line2")));
    EXPECT_EQ(render.printed_texts[4], std::make_pair(24, std::string("Line1")));

    // Part 2: Verify two-thread Quick-Bar Settings tap (WhiteEternity.hcb 0x05d04f + 0x08d802):
    //   tid 0 (dialogue): if (InputGetDown & kConfirm && G[12] == Null) G[11] = 1 (advanced!)
    //   tid 1 (watcher):  if (PrimHit(73, true)) { G[12] = True; if (InputGetDown & kConfirm) G[10]
    //   = 1; } With 1+ hover frame before kConfirm fires (InputBackend hover settle), Settings
    //   opens (G[10] == 1) and dialogue does NOT advance (G[11] == 0)!
    std::vector<uint8_t> qb;
    auto push_sc2 = [&](uint16_t id) {
        qb.push_back(0x03);
        qb.push_back(static_cast<uint8_t>(id & 0xFFu));
        qb.push_back(static_cast<uint8_t>((id >> 8u) & 0xFFu));
    };
    auto push_u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            qb.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
        }
    };
    auto patch_u32 = [&](size_t at, uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            qb[at + i] = static_cast<uint8_t>((v >> (i * 8)) & 0xFFu);
        }
    };

    // Syscalls: 0=ThreadStart(2), 1=ThreadNext(0), 2=InputGetDown(0), 3=PrimHit(2)
    qb.insert(qb.end(), {0x01, 0, 0});
    qb.insert(qb.end(), {0x0c, 1, 0x0a});
    const size_t w_patch = qb.size();
    push_u32(0);
    push_sc2(0);  // ThreadStart(1, watcher_pc)

    const uint32_t dlg_loop = static_cast<uint32_t>(4u + qb.size());
    push_sc2(2);                                           // InputGetDown()
    qb.insert(qb.end(), {0x14, 0x0c, 2, 0x1f});            // BITTEST kConfirm (bit 2)
    qb.insert(qb.end(), {0x0f, 12, 0, 0x08, 0x22, 0x20});  // && (G[12] == Null)
    qb.push_back(0x07);
    const size_t dlg_skip = qb.size();
    push_u32(0);
    qb.insert(qb.end(), {0x0c, 1, 0x15, 11, 0});  // G[11] = 1 (dialogue advanced!)
    patch_u32(dlg_skip, static_cast<uint32_t>(4u + qb.size()));
    push_sc2(1);  // ThreadNext()
    qb.push_back(0x06);
    push_u32(dlg_loop);

    // Watcher thread (tid 1):
    patch_u32(w_patch, static_cast<uint32_t>(4u + qb.size()));
    qb.insert(qb.end(), {0x01, 0, 0});
    const uint32_t w_loop = static_cast<uint32_t>(4u + qb.size());
    qb.insert(qb.end(), {0x0c, 73, 0x09});  // PrimHit(73, true)
    push_sc2(3);
    qb.insert(qb.end(), {0x14, 0x07});
    const size_t w_miss = qb.size();
    push_u32(0);
    qb.insert(qb.end(), {0x09, 0x15, 12, 0});  // G[12] = Bool(true) (hover blocks dialogue!)
    push_sc2(2);
    qb.insert(qb.end(), {0x14, 0x0c, 2, 0x1f, 0x07});
    const size_t w_noclick = qb.size();
    push_u32(0);
    qb.insert(qb.end(), {0x0c, 1, 0x15, 10, 0});  // G[10] = 1 (Settings opened!)
    patch_u32(w_miss, static_cast<uint32_t>(4u + qb.size()));
    patch_u32(w_noclick, static_cast<uint32_t>(4u + qb.size()));
    push_sc2(1);  // ThreadNext()
    qb.push_back(0x06);
    push_u32(w_loop);

    const auto qb_bin = BuildSyntheticHcb(
        qb, 4, {{2, "ThreadStart"}, {0, "ThreadNext"}, {0, "InputGetDown"}, {2, "PrimHit"}});
    HcbProgram qb_prog;
    ASSERT_EQ(HcbLoader::Parse(qb_bin, qb_prog), StatusCode::kOk);

    MockRenderBackend qb_render;
    MockInputBackend qb_input;
    qb_render.prim_hit_result = true;

    FvpVm qb_vm(&qb_prog, VmBackends{.render = &qb_render, .input = &qb_input});
    ASSERT_EQ(qb_vm.Reset(), StatusCode::kOk);

    // Frame 1 (hover settle frame): cursor moved onto Settings prim 73, kConfirm NOT fired yet.
    qb_input.down = 0;
    ASSERT_TRUE(qb_vm.StepFrame(16));
    EXPECT_EQ(qb_vm.GetGlobalInt(10), 0);
    EXPECT_EQ(qb_vm.GetGlobalInt(11), 0);
    EXPECT_TRUE(FvpVm::IsTruthy(qb_vm.GetGlobal(12)));

    // Frame 2 (click frame): kConfirm fires -> Settings opens (G[10]==1), dialogue stays
    // (G[11]==0)!
    qb_input.down = InputBitMask(InputBit::kConfirm) | InputBitMask(InputBit::kMouseLeft);
    ASSERT_TRUE(qb_vm.StepFrame(16));
    EXPECT_EQ(qb_vm.GetGlobalInt(10), 1);
    EXPECT_EQ(qb_vm.GetGlobalInt(11), 0);
}

TEST(FvpVmTest, BacklogVoiceIntIdPrimSetNullKeepCurrentAndLoadAudioSnapshot) {
    class MemSaveBackend final : public ISaveBackend {
       public:
        StatusCode ReadGlobalSave(std::vector<uint8_t>&) const override {
            return StatusCode::kNotFound;
        }
        StatusCode WriteGlobalSave(std::span<const uint8_t>) override { return StatusCode::kOk; }
        StatusCode ReadSlotSave(int32_t slot, std::vector<uint8_t>& out) const override {
            const auto it = slots.find(slot);
            if (it == slots.end()) return StatusCode::kNotFound;
            out = it->second;
            return StatusCode::kOk;
        }
        StatusCode WriteSlotSave(int32_t slot, std::span<const uint8_t> bytes) override {
            slots[slot].assign(bytes.begin(), bytes.end());
            return StatusCode::kOk;
        }
        bool SlotExists(int32_t slot) const override { return slots.contains(slot); }
        StatusCode DeleteSlotSave(int32_t slot) override {
            slots.erase(slot);
            return StatusCode::kOk;
        }
        std::unordered_map<int32_t, std::vector<uint8_t>> slots;
    };

    std::vector<uint8_t> code;
    auto push_sc = [&](uint16_t id) {
        code.push_back(0x03);
        code.push_back(static_cast<uint8_t>(id & 0xFFu));
        code.push_back(static_cast<uint8_t>((id >> 8u) & 0xFFu));
    };
    auto push_str = [&](const std::string& s) {
        code.push_back(0x0e);
        code.push_back(static_cast<uint8_t>(s.size() + 1u));
        code.insert(code.end(), s.begin(), s.end());
        code.push_back('\0');
    };
    auto push_i32 = [&](int32_t v) {
        code.push_back(0x0a);
        const auto u = static_cast<uint32_t>(v);
        for (int i = 0; i < 4; ++i) {
            code.push_back(static_cast<uint8_t>((u >> (i * 8)) & 0xFFu));
        }
    };

    code.insert(code.end(), {0x01, 0, 0});  // initstack 0, 0

    // 1. Backlog voice integer ID (WhiteEternity.hcb 0x05c3fc & 0x09fca0):
    code.insert(code.end(), {0x0c, 0});
    push_str("Hazuki");
    push_sc(0);
    code.insert(code.end(), {0x0c, 1});
    push_str("Hello");
    push_sc(0);
    code.insert(code.end(), {0x0c, 2});
    push_i32(12345);
    push_sc(0);
    code.insert(code.end(), {0x08, 0x08});
    push_sc(0);

    code.insert(code.end(), {0x0c, 2});  // audio slot 2 (G[217])
    push_str("voice/");
    code.insert(code.end(), {0x0c, 2, 0x0c, 0});  // HistoryGet(2, 0) -> Int(12345)
    push_sc(1);
    code.insert(code.end(), {0x14, 0x0c, 9});  // PUSHTEMP, PUSHI 9 -> IntToText(12345, 9)
    push_sc(2);
    code.insert(code.end(), {0x14, 0x1a});  // "voice/" + "000012345"
    push_sc(3);                             // AudioLoad(2, "voice/000012345")
    code.insert(code.end(), {0x0c, 2, 0x08});
    push_sc(4);  // AudioPlay(2, false)

    // 2. PrimSet* Null -> kMotionKeepCurrent (WhiteEternity.hcb 0x05d418 HIDE mode!)
    code.insert(code.end(), {0x0b, 191, 0, 0x0c, 0, 0x08});  // PrimSetRS(191, 0, Null)
    push_sc(5);
    code.insert(code.end(), {0x0c, 52, 0x08, 0x0b, 0xE8, 0x03, 0x0b, 0xE8, 0x03});
    push_sc(6);  // PrimSetRS2(52, Null, 1000, 1000)
    code.insert(code.end(), {0x0b, 0xDC, 0x09, 0x08, 0x0c, 99});  // PrimSetXY(2524, Null, 99)
    push_sc(7);
    code.insert(code.end(), {0x0c, 92, 0x0c, 50, 0x08});  // PrimSetWH(92, 50, Null)
    push_sc(8);

    // 3. AudioSilentOn(3) / SoundSilentOn(5) + SaveCreate/SaveWrite -> Load audio_blob restore!
    code.insert(code.end(), {0x0c, 3});
    push_sc(9);
    code.insert(code.end(), {0x0c, 5});
    push_sc(10);
    code.insert(code.end(), {0x0c, 3, 0x08});  // SaveCreate(3, Null)
    push_sc(11);
    push_sc(12);  // ThreadNext() -> captures audio_blob
    code.insert(code.end(), {0x0c, 1});
    push_sc(13);  // SaveWrite(1)
    code.insert(code.end(), {0x0c, 1});
    push_sc(14);  // Load(1) -> restores audio_blob!
    code.push_back(0x04);

    const auto bin = BuildSyntheticHcb(code, 4,
                                       {{2, "HistorySet"},
                                        {2, "HistoryGet"},
                                        {2, "IntToText"},
                                        {2, "AudioLoad"},
                                        {2, "AudioPlay"},
                                        {3, "PrimSetRS"},
                                        {4, "PrimSetRS2"},
                                        {3, "PrimSetXY"},
                                        {3, "PrimSetWH"},
                                        {1, "AudioSilentOn"},
                                        {1, "SoundSilentOn"},
                                        {2, "SaveCreate"},
                                        {0, "ThreadNext"},
                                        {1, "SaveWrite"},
                                        {1, "Load"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

    MockRenderBackend render;
    MockAudioBackend audio;
    audio.serialized_audio = {'W', 'E', 'A', 'U', 1, 2, 3, 4};
    MemSaveBackend save;
    FvpVm vm(&prog, VmBackends{.render = &render, .audio = &audio, .save = &save});
    ASSERT_EQ(vm.Reset(), StatusCode::kOk);

    ASSERT_TRUE(vm.StepFrame(16));
    ASSERT_EQ(audio.audio_loads.size(), 1u);
    EXPECT_EQ(audio.audio_loads[0], std::make_pair(2, std::string("voice/000012345")));
    ASSERT_EQ(audio.audio_plays.size(), 1u);
    EXPECT_EQ(audio.audio_plays[0], std::make_pair(2, false));

    EXPECT_EQ(render.last_prim_rs, std::make_tuple(191, 0, kMotionKeepCurrent));
    EXPECT_EQ(render.last_prim_rs2, std::make_tuple(52, kMotionKeepCurrent, 1000, 1000));
    EXPECT_EQ(render.last_prim_xy, std::make_tuple(2524, kMotionKeepCurrent, 99));
    EXPECT_EQ(render.last_prim_wh, std::make_tuple(92, 50, kMotionKeepCurrent));
    EXPECT_EQ(audio.last_audio_silent_slot, 3);
    EXPECT_EQ(audio.last_sound_silent_slot, 5);

    // Frame 2: SaveWrite(1) then Load(1) restores audio_blob cleanly!
    ASSERT_TRUE(vm.StepFrame(16));
    EXPECT_EQ(audio.restored_audio, audio.serialized_audio);
}

TEST(FvpVmTest, CooperativeUiRebuildDoesNotPreemptMidFrame) {
    // Reproduces ALBUM/CG MODE character-tab switch (WhiteEternity.hcb 0x055401 -> 0x048fa3 ->
    // 0x09dd78): wipes UI prims (PrimSetNull), scans >250k instructions of CG/unlock tables, then
    // rebuilds UI sprites (PrimSetSprt) before yielding via ThreadNext. With the old 100k cap,
    // StepFrame preempted mid-scan and rendered 2-3 completely blank UI frames!
    std::vector<uint8_t> code;
    auto push_sc = [&](uint16_t id) {
        code.push_back(0x03);
        code.push_back(static_cast<uint8_t>(id & 0xFFu));
        code.push_back(static_cast<uint8_t>((id >> 8) & 0xFFu));
    };
    auto push_u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            code.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
        }
    };

    code.insert(code.end(), {0x01, 0, 1});        // initstack args=0, locals=1 (L[0] = counter)
    code.insert(code.end(), {0x0b, 0x28, 0x0a});  // PUSHI16 2600
    push_sc(0);                                   // PrimSetNull(2600) — wipe UI!

    // L[0] = 35000; while (L[0] > 0) { L[0] = L[0] - 1; } -> 35000 * 8 = 280,000 insns!
    code.push_back(0x0a);
    push_u32(35000u);
    code.insert(code.end(), {0x16, 0});  // POPL L[0]

    const uint32_t loop_pc = 4u + static_cast<uint32_t>(code.size());
    code.insert(code.end(), {0x10, 0, 0x0c, 0, 0x24});  // PUSHL L[0], PUSHI8 0, GT
    code.push_back(0x07);                               // JZ after_loop
    const size_t jz_patch = code.size();
    push_u32(0u);
    code.insert(code.end(), {0x10, 0, 0x0c, 1, 0x1b, 0x16, 0});  // L[0] = L[0] - 1
    code.push_back(0x06);                                        // JMP loop_pc
    push_u32(loop_pc);

    const uint32_t after_loop_pc = 4u + static_cast<uint32_t>(code.size());
    for (int i = 0; i < 4; ++i) {
        code[jz_patch + static_cast<size_t>(i)] =
            static_cast<uint8_t>((after_loop_pc >> (i * 8)) & 0xFFu);
    }

    // Rebuild UI sprite 2600 -> graph 2505 and yield for presentation!
    code.insert(code.end(), {0x0b, 0x28, 0x0a, 0x0b, 0xc9, 0x09, 0x08, 0x08});
    push_sc(1);  // PrimSetSprt(2600, 2505, 0, 0)
    push_sc(2);  // ThreadNext()
    code.push_back(0x04);

    const auto bin =
        BuildSyntheticHcb(code, 4, {{1, "PrimSetNull"}, {4, "PrimSetSprt"}, {0, "ThreadNext"}});
    HcbProgram prog;
    ASSERT_EQ(HcbLoader::Parse(bin, prog), StatusCode::kOk);

    // 1. Default StepFrame(16) completes all ~280k insns atomically in ONE frame (zero blank flash)
    {
        MockRenderBackend render;
        FvpVm vm(&prog, VmBackends{.render = &render});
        ASSERT_EQ(vm.Reset(), StatusCode::kOk);
        ASSERT_TRUE(vm.StepFrame(16));
        ASSERT_EQ(render.prim_sprts.size(), 1u);
        EXPECT_EQ(render.prim_sprts[0], std::make_pair(2600, 2505));
        EXPECT_GT(vm.Stats().instructions_executed, 250000u);
        EXPECT_FALSE(vm.NeedsImmediateTick());
    }

    // 2. If a caller explicitly forces a tight cap, NeedsImmediateTick() stays true so we resume
    //    immediately rather than idling on a half-executed frame.
    {
        MockRenderBackend render;
        FvpVm vm(&prog, VmBackends{.render = &render});
        ASSERT_EQ(vm.Reset(), StatusCode::kOk);
        ASSERT_TRUE(vm.StepFrame(16, 1000));
        EXPECT_TRUE(render.prim_sprts.empty());
        EXPECT_TRUE(vm.NeedsImmediateTick());
    }
}

}  // namespace
}  // namespace we::vm
