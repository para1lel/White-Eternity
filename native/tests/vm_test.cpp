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
    void PrimSetXY(int32_t, int32_t, int32_t) override {}
    void PrimSetWH(int32_t, int32_t, int32_t) override {}
    void PrimSetUV(int32_t, int32_t, int32_t) override {}
    void PrimSetOP(int32_t, int32_t, int32_t) override {}
    void PrimSetZ(int32_t, int32_t) override {}
    void PrimSetRS(int32_t, int32_t, int32_t) override {}
    void PrimSetRS2(int32_t, int32_t, int32_t, int32_t) override {}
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
    void MotionAlpha(int32_t prim_id, int32_t from_a, int32_t to_a, int32_t dur_ms, int32_t,
                     int32_t) override {
        last_motion_alpha_prim = prim_id;
        last_motion_alpha_from = from_a;
        last_motion_alpha_to = to_a;
        last_motion_alpha_dur = dur_ms;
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
    void DissolveStart(const DissolveParams& p) override { dissolve_remaining_ms = p.duration_ms; }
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
    void TextSkip(int32_t, bool) override {}
    void TextSpace(int32_t, int32_t, int32_t) override {}
    void TextSpeed(int32_t, int32_t) override {}
    void TextSuspendChr(int32_t, std::string_view) override {}
    bool TextTest(int32_t) const override { return false; }
    void LipAnim(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) override {}
    void LipSync(int32_t, int32_t) override {}
    SaveThumbnail CaptureThumbnail(uint32_t w, uint32_t h) override {
        return SaveThumbnail{w, h, std::vector<uint8_t>(w * h * 4, 255)};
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
    int32_t last_prim_draw_id = -1;
    bool last_prim_draw_visible = true;
};

class MockAudioBackend final : public IAudioBackend {
   public:
    void AudioLoad(int32_t slot, std::string_view p) override {
        if (!p.empty()) audio_loads.emplace_back(slot, std::string(p));
    }
    void AudioPlay(int32_t slot, bool loop) override { audio_plays.emplace_back(slot, loop); }
    void AudioStop(int32_t, int32_t) override {}
    int32_t AudioState(int32_t) const override { return 0; }
    void AudioType(int32_t, AudioCategory) override {}
    void AudioVol(int32_t, int32_t, int32_t) override {}
    void AudioSilentOn(bool) override {}
    void SoundLoad(int32_t slot, std::string_view p) override {
        if (!p.empty()) sound_loads.emplace_back(slot, std::string(p));
    }
    void SoundPlay(int32_t, bool, int32_t) override {}
    void SoundStop(int32_t, int32_t) override {}
    void SoundType(int32_t, AudioCategory) override {}
    void SoundTypeVol(AudioCategory, int32_t) override {}
    void SoundVol(int32_t, int32_t, int32_t) override {}
    void SoundMasterVol(int32_t) override {}
    void SoundSilentOn(bool) override {}

    std::vector<std::pair<int32_t, std::string>> audio_loads;
    std::vector<std::pair<int32_t, bool>> audio_plays;
    std::vector<std::pair<int32_t, std::string>> sound_loads;
};

class MockVideoBackend final : public IVideoBackend {
   public:
    bool MovieOpen(std::string_view p, int32_t) override {
        opened.emplace_back(p);
        playing = true;
        return true;
    }
    int32_t MovieState(int32_t) const override { return playing ? 0 : 1; }
    void MovieStop() override { playing = false; }

    bool playing = false;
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

}  // namespace
}  // namespace we::vm
