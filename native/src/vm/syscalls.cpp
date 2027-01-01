#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "we/vm/fvp_vm.h"

namespace we::vm {

void FvpVm::BuildSyscallDispatchTable() {
    syscall_ops_.clear();
    if (program_ == nullptr) {
        return;
    }

    static const std::unordered_map<std::string_view, SyscallOp> kNameMap = {
        {"AudioLoad", SyscallOp::kAudioLoad},
        {"AudioPlay", SyscallOp::kAudioPlay},
        {"AudioSilentOn", SyscallOp::kAudioSilentOn},
        {"AudioState", SyscallOp::kAudioState},
        {"AudioStop", SyscallOp::kAudioStop},
        {"AudioType", SyscallOp::kAudioType},
        {"AudioVol", SyscallOp::kAudioVol},
        {"ColorSet", SyscallOp::kColorSet},
        {"ControlMask", SyscallOp::kControlMask},
        {"ControlPulse", SyscallOp::kControlPulse},
        {"CursorChange", SyscallOp::kCursorChange},
        {"CursorMove", SyscallOp::kCursorMove},
        {"CursorShow", SyscallOp::kCursorShow},
        {"Debmess", SyscallOp::kDebmess},
        {"Dissolve", SyscallOp::kDissolve},
        {"DissolveWait", SyscallOp::kDissolveWait},
        {"ExitDialog", SyscallOp::kExitDialog},
        {"ExitMode", SyscallOp::kExitMode},
        {"FlagGet", SyscallOp::kFlagGet},
        {"FlagSet", SyscallOp::kFlagSet},
        {"FloatToInt", SyscallOp::kFloatToInt},
        {"GaijiLoad", SyscallOp::kGaijiLoad},
        {"GraphLoad", SyscallOp::kGraphLoad},
        {"GraphRGB", SyscallOp::kGraphRGB},
        {"IntToText", SyscallOp::kIntToText},
        {"HistoryGet", SyscallOp::kHistoryGet},
        {"HistorySet", SyscallOp::kHistorySet},
        {"InputFlash", SyscallOp::kInputFlash},
        {"InputGetCursIn", SyscallOp::kInputGetCursIn},
        {"InputGetCursX", SyscallOp::kInputGetCursX},
        {"InputGetCursY", SyscallOp::kInputGetCursY},
        {"InputGetDown", SyscallOp::kInputGetDown},
        {"InputGetEvent", SyscallOp::kInputGetEvent},
        {"InputGetRepeat", SyscallOp::kInputGetRepeat},
        {"InputGetState", SyscallOp::kInputGetState},
        {"InputGetUp", SyscallOp::kInputGetUp},
        {"InputGetWheel", SyscallOp::kInputGetWheel},
        {"InputSetClick", SyscallOp::kInputSetClick},
        {"LipAnim", SyscallOp::kLipAnim},
        {"LipSync", SyscallOp::kLipSync},
        {"Load", SyscallOp::kLoad},
        {"MenuMessSkip", SyscallOp::kMenuMessSkip},
        {"MotionAlpha", SyscallOp::kMotionAlpha},
        {"MotionAlphaStop", SyscallOp::kMotionAlphaStop},
        {"MotionAlphaTest", SyscallOp::kMotionAlphaTest},
        {"MotionAnim", SyscallOp::kMotionAnim},
        {"MotionAnimStop", SyscallOp::kMotionAnimStop},
        {"MotionAnimTest", SyscallOp::kMotionAnimTest},
        {"MotionMove", SyscallOp::kMotionMove},
        {"MotionMoveStop", SyscallOp::kMotionMoveStop},
        {"MotionMoveTest", SyscallOp::kMotionMoveTest},
        {"MotionMoveR", SyscallOp::kMotionMoveR},
        {"MotionMoveRStop", SyscallOp::kMotionMoveRStop},
        {"MotionMoveRTest", SyscallOp::kMotionMoveRTest},
        {"MotionMoveS2", SyscallOp::kMotionMoveS2},
        {"MotionMoveS2Stop", SyscallOp::kMotionMoveS2Stop},
        {"MotionMoveS2Test", SyscallOp::kMotionMoveS2Test},
        {"MotionMoveZ", SyscallOp::kMotionMoveZ},
        {"MotionMoveZStop", SyscallOp::kMotionMoveZStop},
        {"MotionMoveZTest", SyscallOp::kMotionMoveZTest},
        {"MotionPause", SyscallOp::kMotionPause},
        {"Movie", SyscallOp::kMovie},
        {"MovieState", SyscallOp::kMovieState},
        {"MovieStop", SyscallOp::kMovieStop},
        {"PartsAssign", SyscallOp::kPartsAssign},
        {"PartsLoad", SyscallOp::kPartsLoad},
        {"PartsMotion", SyscallOp::kPartsMotion},
        {"PartsMotionPause", SyscallOp::kPartsMotionPause},
        {"PartsMotionStop", SyscallOp::kPartsMotionStop},
        {"PartsMotionTest", SyscallOp::kPartsMotionTest},
        {"PartsRGB", SyscallOp::kPartsRGB},
        {"PartsSelect", SyscallOp::kPartsSelect},
        {"PrimExitGroup", SyscallOp::kPrimExitGroup},
        {"PrimGroupIn", SyscallOp::kPrimGroupIn},
        {"PrimGroupMove", SyscallOp::kPrimGroupMove},
        {"PrimGroupOut", SyscallOp::kPrimGroupOut},
        {"PrimHit", SyscallOp::kPrimHit},
        {"PrimSetAlpha", SyscallOp::kPrimSetAlpha},
        {"PrimSetBlend", SyscallOp::kPrimSetBlend},
        {"PrimSetDraw", SyscallOp::kPrimSetDraw},
        {"PrimSetNull", SyscallOp::kPrimSetNull},
        {"PrimSetOP", SyscallOp::kPrimSetOP},
        {"PrimSetRS", SyscallOp::kPrimSetRS},
        {"PrimSetRS2", SyscallOp::kPrimSetRS2},
        {"PrimSetSnow", SyscallOp::kPrimSetSnow},
        {"PrimSetSprt", SyscallOp::kPrimSetSprt},
        {"PrimSetText", SyscallOp::kPrimSetText},
        {"PrimSetTile", SyscallOp::kPrimSetTile},
        {"PrimSetUV", SyscallOp::kPrimSetUV},
        {"PrimSetWH", SyscallOp::kPrimSetWH},
        {"PrimSetXY", SyscallOp::kPrimSetXY},
        {"PrimSetZ", SyscallOp::kPrimSetZ},
        {"Rand", SyscallOp::kRand},
        {"SaveCreate", SyscallOp::kSaveCreate},
        {"SaveThumbSize", SyscallOp::kSaveThumbSize},
        {"SaveData", SyscallOp::kSaveData},
        {"SaveWrite", SyscallOp::kSaveWrite},
        {"Snow", SyscallOp::kSnow},
        {"SnowStart", SyscallOp::kSnowStart},
        {"SnowStop", SyscallOp::kSnowStop},
        {"SoundLoad", SyscallOp::kSoundLoad},
        {"SoundMasterVol", SyscallOp::kSoundMasterVol},
        {"SoundPlay", SyscallOp::kSoundPlay},
        {"SoundSilentOn", SyscallOp::kSoundSilentOn},
        {"SoundStop", SyscallOp::kSoundStop},
        {"SoundType", SyscallOp::kSoundType},
        {"SoundTypeVol", SyscallOp::kSoundTypeVol},
        {"SoundVol", SyscallOp::kSoundVol},
        {"SysAtSkipName", SyscallOp::kSysAtSkipName},
        {"SysProjFolder", SyscallOp::kSysProjFolder},
        {"TextBuff", SyscallOp::kTextBuff},
        {"TextClear", SyscallOp::kTextClear},
        {"TextColor", SyscallOp::kTextColor},
        {"TextFont", SyscallOp::kTextFont},
        {"TextFontCount", SyscallOp::kTextFontCount},
        {"TextFontGet", SyscallOp::kTextFontGet},
        {"TextFontName", SyscallOp::kTextFontName},
        {"TextFontSet", SyscallOp::kTextFontSet},
        {"TextFormat", SyscallOp::kTextFormat},
        {"TextFunction", SyscallOp::kTextFunction},
        {"TextOutSize", SyscallOp::kTextOutSize},
        {"TextPause", SyscallOp::kTextPause},
        {"TextPos", SyscallOp::kTextPos},
        {"TextPrint", SyscallOp::kTextPrint},
        {"TextRepaint", SyscallOp::kTextRepaint},
        {"TextShadowDist", SyscallOp::kTextShadowDist},
        {"TextSize", SyscallOp::kTextSize},
        {"TextSkip", SyscallOp::kTextSkip},
        {"TextSpace", SyscallOp::kTextSpace},
        {"TextSpeed", SyscallOp::kTextSpeed},
        {"TextSuspendChr", SyscallOp::kTextSuspendChr},
        {"TextTest", SyscallOp::kTextTest},
        {"ThreadExit", SyscallOp::kThreadExit},
        {"ThreadNext", SyscallOp::kThreadNext},
        {"ThreadRaise", SyscallOp::kThreadRaise},
        {"ThreadSleep", SyscallOp::kThreadSleep},
        {"ThreadStart", SyscallOp::kThreadStart},
        {"ThreadWait", SyscallOp::kThreadWait},
        {"TimerGet", SyscallOp::kTimerGet},
        {"TimerSet", SyscallOp::kTimerSet},
        {"TimerSuspend", SyscallOp::kTimerSuspend},
        {"TitleMenu", SyscallOp::kTitleMenu},
        {"V3DMotion", SyscallOp::kV3DMotion},
        {"V3DMotionPause", SyscallOp::kV3DMotionPause},
        {"V3DMotionStop", SyscallOp::kV3DMotionStop},
        {"V3DMotionTest", SyscallOp::kV3DMotionTest},
        {"V3DSet", SyscallOp::kV3DSet},
        {"WindowMode", SyscallOp::kWindowMode},
    };

    syscall_ops_.resize(program_->syscalls.size(), SyscallOp::kUnknown);
    for (size_t i = 0; i < program_->syscalls.size(); ++i) {
        const auto it = kNameMap.find(program_->syscalls[i].name);
        if (it != kNameMap.end()) {
            syscall_ops_[i] = it->second;
        }
    }
}

void FvpVm::InvokeSyscall(uint32_t tid, Thread& t, uint16_t syscall_id) {
    ++stats_.syscalls_executed;
    if (program_ == nullptr || syscall_id >= program_->syscalls.size()) {
        ++stats_.unhandled_syscalls;
        t.temp = MakeNull();
        return;
    }

    const uint8_t argc = program_->syscalls[syscall_id].arg_count;
    std::array<RawFvpValue, 20> a{};
    const size_t avail = t.stack.size();
    const size_t take = std::min<size_t>(argc, avail);
    const size_t base = avail - take;
    for (size_t i = 0; i < take && i < a.size(); ++i) {
        a[i] = t.stack[base + i];
    }
    t.stack.resize(base);

    t.temp = MakeNull();
    const SyscallOp op =
        syscall_id < syscall_ops_.size() ? syscall_ops_[syscall_id] : SyscallOp::kUnknown;
    auto* ren = backends_.render;
    auto* aud = backends_.audio;
    auto* vid = backends_.video;
    auto* inp = backends_.input;

    auto motion_val = [](RawFvpValue v) noexcept -> int32_t {
        return v.tag == static_cast<uint8_t>(ValueTag::kNull) ? kMotionKeepCurrent : AsInt(v);
    };
    // Integer/flag boolean helper for syscalls where HCB passes pushi8 0/1 or push0/push1
    // (e.g. PrimSetDraw has 107 pushi8 0 call sites, TextPause/TextSkip pass pushi8 0).
    auto as_flag = [](RawFvpValue v) noexcept -> bool { return AsInt(v) != 0; };

    switch (op) {
        // ---- Audio (BGM / BGM2 / Voice / Voice_SV) ----
        case SyscallOp::kAudioLoad:
            if (aud != nullptr) {
                const int32_t slot = AsInt(a[0]);
                // Per WhiteEternity_FHD.exe 0x441069..0x441085: suppress loading voice streams
                // (category == kVoice) during fast-skip to avoid wasted Opus decode CPU.
                if (slot >= 0 && slot < 4 &&
                    audio_slot_categories_[slot] == AudioCategory::kVoice && IsFastSkipping()) {
                    aud->AudioStop(slot, 0);
                    return;
                }
                aud->AudioLoad(slot, ResolveRawString(a[1]));
            }
            return;
        case SyscallOp::kAudioPlay:
            if (aud != nullptr) {
                const int32_t slot = AsInt(a[0]);
                if (slot >= 0 && slot < 4 &&
                    audio_slot_categories_[slot] == AudioCategory::kVoice && IsFastSkipping()) {
                    return;
                }
                aud->AudioPlay(slot, as_flag(a[1]));
            }
            return;
        case SyscallOp::kAudioSilentOn:
            // Verified at WhiteEternity_FHD.exe 0x439d30: AudioSilentOn(slot_id) sets ONLY the
            // per-slot save-resume flag [ch+0x14]=1 ("do not replay finished voice on Load").
            // It NEVER globally mutes audio playback (WhiteEternity.hcb:05d243 calls it with
            // G[216]=3 after every dialogue line!).
            if (aud != nullptr) {
                aud->AudioMarkSilentOnSave(AsInt(a[0]));
            }
            return;
        case SyscallOp::kAudioState:
            // Verified at WhiteEternity_FHD.exe 0x439da8: returns Bool(true)/Null, NOT Int(1/0)!
            t.temp = MakeBool(aud != nullptr && aud->AudioState(AsInt(a[0])) != 0);
            return;
        case SyscallOp::kAudioStop:
            if (aud != nullptr) {
                aud->AudioStop(AsInt(a[0]), AsInt(a[1]));
            }
            return;
        case SyscallOp::kAudioType: {
            const int32_t slot = AsInt(a[0]);
            const auto cat = static_cast<AudioCategory>(AsInt(a[1]));
            if (slot >= 0 && slot < 4) {
                audio_slot_categories_[slot] = cat;
            }
            if (aud != nullptr) {
                aud->AudioType(slot, cat);
            }
            return;
        }
        case SyscallOp::kAudioVol:
            if (aud != nullptr) {
                aud->AudioVol(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]));
            }
            return;

        // ---- Sound Effects (SE / SE_Env / SE_Sys) ----
        case SyscallOp::kSoundLoad:
            if (aud != nullptr) {
                aud->SoundLoad(AsInt(a[0]), ResolveRawString(a[1]));
            }
            return;
        case SyscallOp::kSoundMasterVol:
            if (aud != nullptr) {
                aud->SoundMasterVol(AsInt(a[0]));
            }
            return;
        case SyscallOp::kSoundPlay:
            if (aud != nullptr) {
                aud->SoundPlay(AsInt(a[0]), as_flag(a[1]), AsInt(a[2]));
            }
            return;
        case SyscallOp::kSoundSilentOn:
            // Verified at WhiteEternity_FHD.exe 0x43c650: per-slot save-resume flag, never global
            // mute.
            if (aud != nullptr) {
                aud->SoundMarkSilentOnSave(AsInt(a[0]));
            }
            return;
        case SyscallOp::kSoundStop:
            if (aud != nullptr) {
                aud->SoundStop(AsInt(a[0]), AsInt(a[1]));
            }
            return;
        case SyscallOp::kSoundType:
            if (aud != nullptr) {
                aud->SoundType(AsInt(a[0]), static_cast<AudioCategory>(AsInt(a[1])));
            }
            return;
        case SyscallOp::kSoundTypeVol:
            if (aud != nullptr) {
                aud->SoundTypeVol(static_cast<AudioCategory>(AsInt(a[0])), AsInt(a[1]));
            }
            return;
        case SyscallOp::kSoundVol:
            if (aud != nullptr) {
                aud->SoundVol(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]));
            }
            return;

        // ---- Palette / Graphics / Parts ----
        case SyscallOp::kColorSet:
            if (ren != nullptr) {
                ren->ColorSet(AsInt(a[0]), ColorRgba{.r = static_cast<uint8_t>(AsInt(a[1])),
                                                     .g = static_cast<uint8_t>(AsInt(a[2])),
                                                     .b = static_cast<uint8_t>(AsInt(a[3])),
                                                     .a = static_cast<uint8_t>(AsInt(a[4]))});
            }
            return;
        case SyscallOp::kGraphLoad:
            if (ren != nullptr) {
                ren->GraphLoad(AsInt(a[0]), ResolveRawString(a[1]));
            }
            return;
        case SyscallOp::kGraphRGB:
            if (ren != nullptr) {
                ren->GraphRgb(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), AsInt(a[3]));
            }
            return;
        case SyscallOp::kPartsAssign:
            if (ren != nullptr) {
                ren->PartsAssign(AsInt(a[0]), AsInt(a[1]));
            }
            return;
        case SyscallOp::kPartsLoad:
            if (ren != nullptr) {
                ren->PartsLoad(AsInt(a[0]), ResolveRawString(a[1]));
            }
            return;
        case SyscallOp::kPartsMotion:
            if (ren != nullptr) {
                ren->PartsMotion(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]));
            }
            return;
        case SyscallOp::kPartsMotionPause:
            if (ren != nullptr) {
                ren->PartsMotionPause(AsInt(a[0]), as_flag(a[1]));
            }
            return;
        case SyscallOp::kPartsMotionStop:
            if (ren != nullptr) {
                ren->PartsMotionStop(AsInt(a[0]));
            }
            return;
        case SyscallOp::kPartsMotionTest:
            t.temp = MakeBool(ren != nullptr && ren->PartsMotionTest(AsInt(a[0])));
            return;
        case SyscallOp::kPartsRGB:
            if (ren != nullptr) {
                ren->PartsRgb(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), AsInt(a[3]));
            }
            return;
        case SyscallOp::kPartsSelect:
            if (ren != nullptr) {
                ren->PartsSelect(AsInt(a[0]), AsInt(a[1]));
            }
            return;

        // ---- Primitives ----
        case SyscallOp::kPrimExitGroup:
            if (ren != nullptr) ren->PrimExitGroup(AsInt(a[0]));
            return;
        case SyscallOp::kPrimGroupIn:
            if (ren != nullptr) ren->PrimGroupIn(AsInt(a[0]), AsInt(a[1]));
            return;
        case SyscallOp::kPrimGroupMove:
            if (ren != nullptr) ren->PrimGroupMove(AsInt(a[0]), AsInt(a[1]));
            return;
        case SyscallOp::kPrimGroupOut:
            if (ren != nullptr) ren->PrimGroupOut(AsInt(a[0]));
            return;
        case SyscallOp::kPrimHit: {
            const bool curs_in = inp != nullptr && inp->InputGetCursIn();
            const int32_t cx = curs_in ? inp->InputGetCursX() : -1;
            const int32_t cy = curs_in ? inp->InputGetCursY() : -1;
            t.temp = MakeBool(ren != nullptr && ren->PrimHit(AsInt(a[0]), as_flag(a[1]), cx, cy));
            return;
        }
        case SyscallOp::kPrimSetAlpha:
            if (ren != nullptr) ren->PrimSetAlpha(AsInt(a[0]), AsInt(a[1]));
            return;
        case SyscallOp::kPrimSetBlend:
            if (ren != nullptr) {
                ren->PrimSetBlend(AsInt(a[0]),
                                  AsInt(a[1]) == 1 ? BlendMode::kAdditive : BlendMode::kNormal);
            }
            return;
        case SyscallOp::kPrimSetDraw:
            if (ren != nullptr) ren->PrimSetDraw(AsInt(a[0]), as_flag(a[1]));
            return;
        case SyscallOp::kPrimSetNull:
            if (ren != nullptr) ren->PrimSetNull(AsInt(a[0]));
            return;
        case SyscallOp::kPrimSetOP:
            if (ren != nullptr) ren->PrimSetOP(AsInt(a[0]), motion_val(a[1]), motion_val(a[2]));
            return;
        case SyscallOp::kPrimSetRS:
            // Verified in WhiteEternity.hcb 0x05d418 (HIDE mode: PrimSetRS(191, 0, Null)) &
            // 0x01e405 (PrimSetRS(240, Null, 2000)): Null means keep current rot/scale!
            if (ren != nullptr) ren->PrimSetRS(AsInt(a[0]), motion_val(a[1]), motion_val(a[2]));
            return;
        case SyscallOp::kPrimSetRS2:
            if (ren != nullptr) {
                ren->PrimSetRS2(AsInt(a[0]), motion_val(a[1]), motion_val(a[2]), motion_val(a[3]));
            }
            return;
        case SyscallOp::kPrimSetSnow:
            if (ren != nullptr) {
                ren->PrimSetSnow(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), AsInt(a[3]));
            }
            return;
        case SyscallOp::kPrimSetSprt:
            if (ren != nullptr) {
                ren->PrimSetSprt(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), AsInt(a[3]));
            }
            return;
        case SyscallOp::kPrimSetText:
            if (ren != nullptr) {
                ren->PrimSetText(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), AsInt(a[3]));
            }
            return;
        case SyscallOp::kPrimSetTile:
            if (ren != nullptr) {
                ren->PrimSetTile(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), AsInt(a[3]), AsInt(a[4]),
                                 AsInt(a[5]));
            }
            return;
        case SyscallOp::kPrimSetUV:
            if (ren != nullptr) ren->PrimSetUV(AsInt(a[0]), motion_val(a[1]), motion_val(a[2]));
            return;
        case SyscallOp::kPrimSetWH:
            if (ren != nullptr) ren->PrimSetWH(AsInt(a[0]), motion_val(a[1]), motion_val(a[2]));
            return;
        case SyscallOp::kPrimSetXY:
            if (ren != nullptr) ren->PrimSetXY(AsInt(a[0]), motion_val(a[1]), motion_val(a[2]));
            return;
        case SyscallOp::kPrimSetZ:
            if (ren != nullptr) ren->PrimSetZ(AsInt(a[0]), AsInt(a[1]));
            return;

        // ---- Motions / Dissolve / Snow / V3D ----
        // Per WhiteEternity_FHD.exe (0x43a8b0/0x43abd0/0x43ad30/0x43ae50/0x43af70):
        // The last argument of MotionAlpha/Move/MoveR/MoveS2/MoveZ is `bool ignore_skip`
        // checked via `cmp byte ptr [arg], 0` (IsTruthy), NEVER a loop mode.
        case SyscallOp::kMotionAlpha:
            if (ren != nullptr) {
                // Per WhiteEternity_FHD.exe 0x43a949: arg4 (type) checks `cmp byte ptr [a4], 2`
                // (ValueTag::kInt only!). Bool(true) (pushed by HCB on every dialogue line!) is
                // NOT kInt and MUST default to type=0 (linear), never type=1 (step-hold alpha=0!).
                const int32_t alpha_type =
                    (a[4].tag == static_cast<uint8_t>(ValueTag::kInt)) ? AsInt(a[4]) : 0;
                ren->MotionAlpha(AsInt(a[0]), motion_val(a[1]), motion_val(a[2]), AsInt(a[3]),
                                 alpha_type, IsTruthy(a[5]) ? 1 : 0);
            }
            return;
        case SyscallOp::kMotionAlphaStop:
            if (ren != nullptr) ren->MotionAlphaStop(AsInt(a[0]));
            return;
        case SyscallOp::kMotionAlphaTest:
            t.temp = MakeBool(ren != nullptr && ren->MotionAlphaTest(AsInt(a[0])));
            return;
        case SyscallOp::kMotionAnim:
            if (ren != nullptr) {
                ren->MotionAnim(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), motion_val(a[3]));
            }
            return;
        case SyscallOp::kMotionAnimStop:
            if (ren != nullptr) ren->MotionAnimStop(AsInt(a[0]));
            return;
        case SyscallOp::kMotionAnimTest:
            t.temp = MakeBool(ren != nullptr && ren->MotionAnimTest(AsInt(a[0])));
            return;
        case SyscallOp::kMotionMove:
            if (ren != nullptr) {
                ren->MotionMove(AsInt(a[0]), motion_val(a[1]), motion_val(a[2]), motion_val(a[3]),
                                motion_val(a[4]), AsInt(a[5]), AsInt(a[6]), IsTruthy(a[7]) ? 1 : 0);
            }
            return;
        case SyscallOp::kMotionMoveStop:
            if (ren != nullptr) ren->MotionMoveStop(AsInt(a[0]));
            return;
        case SyscallOp::kMotionMoveTest:
            t.temp = MakeBool(ren != nullptr && ren->MotionMoveTest(AsInt(a[0])));
            return;
        case SyscallOp::kMotionMoveR:
            if (ren != nullptr) {
                ren->MotionMoveR(AsInt(a[0]), motion_val(a[1]), motion_val(a[2]), AsInt(a[3]),
                                 AsInt(a[4]), IsTruthy(a[5]) ? 1 : 0);
            }
            return;
        case SyscallOp::kMotionMoveRStop:
            if (ren != nullptr) ren->MotionMoveRStop(AsInt(a[0]));
            return;
        case SyscallOp::kMotionMoveRTest:
            t.temp = MakeBool(ren != nullptr && ren->MotionMoveRTest(AsInt(a[0])));
            return;
        case SyscallOp::kMotionMoveS2:
            if (ren != nullptr) {
                ren->MotionMoveS2(AsInt(a[0]), motion_val(a[1]), motion_val(a[2]), motion_val(a[3]),
                                  motion_val(a[4]), AsInt(a[5]), AsInt(a[6]),
                                  IsTruthy(a[7]) ? 1 : 0);
            }
            return;
        case SyscallOp::kMotionMoveS2Stop:
            if (ren != nullptr) ren->MotionMoveS2Stop(AsInt(a[0]));
            return;
        case SyscallOp::kMotionMoveS2Test:
            t.temp = MakeBool(ren != nullptr && ren->MotionMoveS2Test(AsInt(a[0])));
            return;
        case SyscallOp::kMotionMoveZ:
            if (ren != nullptr) {
                ren->MotionMoveZ(AsInt(a[0]), motion_val(a[1]), motion_val(a[2]), AsInt(a[3]),
                                 AsInt(a[4]), IsTruthy(a[5]) ? 1 : 0);
            }
            return;
        case SyscallOp::kMotionMoveZStop:
            if (ren != nullptr) ren->MotionMoveZStop(AsInt(a[0]));
            return;
        case SyscallOp::kMotionMoveZTest:
            t.temp = MakeBool(ren != nullptr && ren->MotionMoveZTest(AsInt(a[0])));
            return;
        case SyscallOp::kMotionPause:
            if (ren != nullptr) ren->MotionPause(AsInt(a[0]), as_flag(a[1]));
            return;

        case SyscallOp::kDissolve:
            if (ren != nullptr) {
                // Verified at WhiteEternity_FHD.exe 0x43a010..0x43a19a:
                //   a[0] = duration_ms (kInt in 1..300000)
                //   a[1] = color_id (kInt 1..255 -> type 3 fade-to-color + hold type 1),
                //          string (mask path -> type 4 sharp / type 5 soft / type 6 crossfade),
                //          or Null (-> type 2 fade-out from held color curtain)
                //   a[2] = blur/soft flag (Bool(true) -> type 5)
                //   a[3..6] = optional (x, y, w, h) rect
                if (a[0].tag != static_cast<uint8_t>(ValueTag::kInt)) {
                    return;
                }
                const int32_t dur_ms = AsInt(a[0]);
                if (dur_ms < 1 || dur_ms > 300000) {
                    return;
                }
                DissolveParams dp;
                dp.duration_ms = dur_ms;
                const auto a1_tag = static_cast<ValueTag>(a[1].tag);
                if (a1_tag == ValueTag::kInt && AsInt(a[1]) >= 1 && AsInt(a[1]) <= 255) {
                    dp.type = 3;
                    dp.p3 = AsInt(a[1]);  // palette color_id
                    dp.p4 = AsInt(a[3]);
                    dp.p5 = AsInt(a[4]);
                    dp.p6 = AsInt(a[5]);
                } else if (a1_tag == ValueTag::kConstStr || a1_tag == ValueTag::kDynStr) {
                    dp.mask_path_cp932 = ResolveRawString(a[1]);
                    if (dp.mask_path_cp932.empty()) {
                        dp.type = 6;  // Crossfade
                    } else {
                        dp.type = (a[2].tag == static_cast<uint8_t>(ValueTag::kBool) &&
                                   a[2].payload != 0u)
                                      ? 5
                                      : 4;
                    }
                    dp.p3 = AsInt(a[3]);
                    dp.p4 = AsInt(a[4]);
                    dp.p5 = AsInt(a[5]);
                    dp.p6 = AsInt(a[6]);
                } else {
                    dp.type = 2;  // Fade-out from held color curtain
                }
                ren->DissolveStart(dp);
            }
            return;
        case SyscallOp::kDissolveWait: {
            // Verified at WhiteEternity_FHD.exe 0x437520:
            //   a[0] == Null -> non-blocking query returning Bool(active)
            //   a[0] != Null -> block thread until dissolve transitions out (type <= 1)
            const bool active = ren != nullptr && ren->IsDissolveActive();
            if (a[0].tag == static_cast<uint8_t>(ValueTag::kNull)) {
                t.temp = MakeBool(active);
            } else if (active) {
                t.waiting_dissolve = true;
                t.yielded = true;
            }
            return;
        }

        case SyscallOp::kSnow:
            if (ren != nullptr) {
                SnowParams sp;
                sp.snow_id = AsInt(a[0]);
                sp.graph_slot = AsInt(a[1]);
                sp.count = AsInt(a[2]);
                sp.p3 = AsInt(a[3]);
                sp.p4 = AsInt(a[4]);
                sp.p5 = AsInt(a[5]);
                sp.p6 = AsInt(a[6]);
                sp.p7 = AsInt(a[7]);
                sp.p8 = AsInt(a[8]);
                sp.p9 = AsInt(a[9]);
                sp.p10 = AsInt(a[10]);
                sp.p11 = AsInt(a[11]);
                sp.p12 = AsInt(a[12]);
                sp.p13 = AsInt(a[13]);
                sp.p14 = AsInt(a[14]);
                sp.p15 = AsInt(a[15]);
                sp.p16 = AsInt(a[16]);
                sp.p17 = AsInt(a[17]);
                ren->SnowConfigure(sp);
            }
            return;
        case SyscallOp::kSnowStart:
            if (ren != nullptr) ren->SnowStart(AsInt(a[0]), AsInt(a[1]));
            return;
        case SyscallOp::kSnowStop:
            if (ren != nullptr) ren->SnowStop(AsInt(a[0]), AsInt(a[1]));
            return;

        case SyscallOp::kV3DSet:
            if (ren != nullptr) ren->V3DSet(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]));
            return;
        case SyscallOp::kV3DMotion:
            if (ren != nullptr) {
                ren->V3DMotion(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), AsInt(a[3]), AsInt(a[4]),
                               AsInt(a[5]));
            }
            return;
        case SyscallOp::kV3DMotionPause:
            if (ren != nullptr) ren->V3DMotionPause(as_flag(a[0]));
            return;
        case SyscallOp::kV3DMotionStop:
            if (ren != nullptr) ren->V3DMotionStop();
            return;
        case SyscallOp::kV3DMotionTest:
            t.temp = MakeBool(ren != nullptr && ren->V3DMotionTest());
            return;

        // ---- Video (Movie / meffect) ----
        case SyscallOp::kMovie: {
            // Verified in WhiteEternity.hcb 0x064c08 & AstralAirFinale.hcb:
            // script compares `Movie(...) == Null` for failure -> MUST return Bool(ok)!
            const bool ok = vid != nullptr && vid->MovieOpen(ResolveRawString(a[0]), AsInt(a[1]));
            t.temp = MakeBool(ok);
            return;
        }
        case SyscallOp::kMovieState:
            // Verified in WhiteEternity.hcb 0x064c89 (`MovieState(0) != Bool(true)`) &
            // 0x064d14 (`MovieState(1) != Bool(true)`): MUST return Bool, NOT Int!
            t.temp = MakeBool(vid == nullptr || vid->MovieState(AsInt(a[0])) != 0);
            return;
        case SyscallOp::kMovieStop:
            if (vid != nullptr) vid->MovieStop();
            return;

        // ---- Text Engine ----
        case SyscallOp::kGaijiLoad:
            if (ren != nullptr) {
                // Gaiji char stays CP932->UTF-8 (NOT snow-remapped) so '怒'/'汗'/'汁'/'ハ' match!
                const std::string ch_utf8 = TextDecoder::DecodeCp932ToUtf8(ResolveRawString(a[0]));
                ren->GaijiLoad(ch_utf8, AsInt(a[1]), ResolveRawString(a[2]));
            }
            return;
        case SyscallOp::kTextBuff:
            if (ren != nullptr) ren->TextBuff(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]));
            return;
        case SyscallOp::kTextClear: {
            const int32_t slot = AsInt(a[0]);
            if (ren != nullptr) {
                ren->TextSkip(slot, false);
                ren->TextClear(slot);
            }
            return;
        }
        case SyscallOp::kTextColor:
            if (ren != nullptr) {
                ren->TextColor(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), AsInt(a[3]));
            }
            return;
        case SyscallOp::kTextFont:
            if (ren != nullptr) ren->TextFont(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]));
            return;
        case SyscallOp::kTextFontCount:
            t.temp = MakeInt(ren != nullptr ? ren->TextFontCount() : 1);
            return;
        case SyscallOp::kTextFontGet:
            t.temp = MakeInt(ren != nullptr ? ren->TextFontGet() : 0);
            return;
        case SyscallOp::kTextFontName: {
            const std::string fname =
                ren != nullptr ? ren->TextFontName(AsInt(a[0])) : std::string("LXGW WenKai");
            t.temp = AllocDynString(fname);
            return;
        }
        case SyscallOp::kTextFontSet:
            if (ren != nullptr) ren->TextFontSet(AsInt(a[0]));
            return;
        case SyscallOp::kTextFormat:
            if (ren != nullptr) {
                ren->TextFormat(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), AsInt(a[3]), AsInt(a[4]),
                                AsInt(a[5]), AsInt(a[6]));
            }
            return;
        case SyscallOp::kTextFunction:
            if (ren != nullptr) {
                ren->TextFunction(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), AsInt(a[3]));
            }
            return;
        case SyscallOp::kTextOutSize:
            if (ren != nullptr) ren->TextOutSize(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]));
            return;
        case SyscallOp::kTextPause:
            if (ren != nullptr) ren->TextPause(AsInt(a[0]), as_flag(a[1]));
            return;
        case SyscallOp::kTextPos:
            if (ren != nullptr) ren->TextPos(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]));
            return;
        case SyscallOp::kTextPrint: {
            const int32_t slot = AsInt(a[0]);
            const std::string decoded = ResolveDisplayString(a[1]);
            if (ren != nullptr) {
                ren->TextSkip(slot, false);
                ren->TextPrint(slot, decoded);
            }
            // Verified at WhiteEternity_FHD.exe 0x43cb56..0x43cb9d:
            // If arg1 is a ConstString (tag == 4), mark its HCB byte offset in read_bitset
            // and return Bool(true) if previously unread, Null/false if already read!
            if (static_cast<ValueTag>(a[1].tag) == ValueTag::kConstStr) {
                const bool was_unread = global_save_.MarkTextRead(a[1].payload);
                t.temp = MakeBool(was_unread);
            }
            return;
        }
        case SyscallOp::kTextRepaint:
            if (ren != nullptr) ren->TextRepaint();
            return;
        case SyscallOp::kTextShadowDist:
            if (ren != nullptr) ren->TextShadowDist(AsInt(a[0]), AsInt(a[1]));
            return;
        case SyscallOp::kTextSize:
            if (ren != nullptr) ren->TextSize(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]));
            return;
        case SyscallOp::kTextSkip: {
            // Verified at WhiteEternity_FHD.exe 0x43cdd0 & 0x431084:
            // arg1 is a 2-bit input mask (0..3) selecting which buttons skip the current line
            // on click, NOT a permanent instant-reveal flag!
            const int32_t slot = AsInt(a[0]);
            const int32_t mask = AsInt(a[1]);
            if (slot >= 0 && std::cmp_less(slot, kMaxTextBuffers) && mask >= 0 && mask <= 3) {
                text_skip_masks_[static_cast<size_t>(slot)] = static_cast<uint8_t>(mask);
            }
            return;
        }
        case SyscallOp::kTextSpace:
            if (ren != nullptr) ren->TextSpace(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]));
            return;
        case SyscallOp::kTextSpeed: {
            // Verified at WhiteEternity_FHD.exe 0x43ce70 & 0x431060:
            // speed == -1 delegates to system_flags[0] (0 = instant, >0 = delay in ms/char);
            // speed >= 0 is delay in ms/char directly (0 = instant).
            const int32_t slot = AsInt(a[0]);
            const int32_t raw_speed = AsInt(a[1]);
            const bool use_sys = (raw_speed < 0);
            if (slot >= 0 && std::cmp_less(slot, kMaxTextBuffers)) {
                text_uses_system_speed_[static_cast<size_t>(slot)] = use_sys;
            }
            const int32_t effective_ms = use_sys ? ResolveSystemTextSpeedMs() : raw_speed;
            if (ren != nullptr) {
                ren->TextSpeed(slot, effective_ms);
            }
            return;
        }
        case SyscallOp::kTextSuspendChr:
            if (ren != nullptr) ren->TextSuspendChr(AsInt(a[0]), ResolveDisplayString(a[1]));
            return;
        case SyscallOp::kTextTest:
            // Verified in WhiteEternity.hcb (0x05c402, 0x05c593, 0x09ca77) & AstralAirFinale.hcb
            // (0x0728b8, 0x072a49, 0x0ba9dd):
            //   TextTest(ConstStr) tests & marks the HCB byte offset in save.bin's 1 MiB
            //   read_bitset, returning Bool(true) if UNREAD (未読) and Null if ALREADY READ (既読).
            //   (TextPrint receives concatenated G[230] DynStr, so TextTest(G[237]) is the sole
            //   site that queries & marks dialogue lines read!)
            //   If called with an integer buffer slot, fall back to renderer typewriter status.
            if (static_cast<ValueTag>(a[0].tag) == ValueTag::kConstStr) {
                const bool was_unread = global_save_.MarkTextRead(a[0].payload);
                t.temp = MakeBool(was_unread);
            } else {
                t.temp = MakeBool(ren != nullptr && ren->TextTest(AsInt(a[0])));
            }
            return;

        // ---- Input & Control ----
        case SyscallOp::kControlMask:
            ctrl_masked_ = IsTruthy(a[0]);
            if (inp != nullptr) inp->ControlMask(ctrl_masked_ ? 1 : 0);
            return;
        case SyscallOp::kControlPulse:
            control_pulse_pending_ = true;
            if (inp != nullptr) inp->ControlPulse();
            return;
        case SyscallOp::kInputFlash:
            if (inp != nullptr) inp->InputFlash();
            return;
        case SyscallOp::kInputGetCursIn:
            t.temp = MakeBool(inp != nullptr && inp->InputGetCursIn());
            return;
        case SyscallOp::kInputGetCursX:
            t.temp = MakeInt(inp != nullptr ? inp->InputGetCursX() : 0);
            return;
        case SyscallOp::kInputGetCursY:
            t.temp = MakeInt(inp != nullptr ? inp->InputGetCursY() : 0);
            return;
        case SyscallOp::kInputGetDown:
            t.temp = MakeInt(inp != nullptr ? static_cast<int32_t>(inp->InputGetDown()) : 0);
            return;
        case SyscallOp::kInputGetUp:
            t.temp = MakeInt(inp != nullptr ? static_cast<int32_t>(inp->InputGetUp()) : 0);
            return;
        case SyscallOp::kInputGetState:
            t.temp = MakeInt(inp != nullptr ? static_cast<int32_t>(inp->InputGetState()) : 0);
            return;
        case SyscallOp::kInputGetRepeat:
            t.temp = MakeInt(inp != nullptr ? static_cast<int32_t>(inp->InputGetRepeat()) : 0);
            return;
        case SyscallOp::kInputGetWheel:
            t.temp = MakeInt(inp != nullptr ? inp->InputGetWheel() : 0);
            return;
        case SyscallOp::kInputGetEvent:
        case SyscallOp::kInputSetClick:
            return;

        // ---- Cursor / Window / Exit / System ----
        case SyscallOp::kCursorChange:
            if (ren != nullptr) ren->CursorChange(AsInt(a[0]));
            return;
        case SyscallOp::kCursorMove:
            if (ren != nullptr) ren->CursorMove(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]));
            return;
        case SyscallOp::kCursorShow:
            if (ren != nullptr) ren->CursorShow(as_flag(a[0]));
            return;
        case SyscallOp::kWindowMode:
            t.temp = MakeInt(ren != nullptr ? ren->WindowMode(AsInt(a[0])) : 1);
            return;
        case SyscallOp::kExitMode: {
            // Verified against WhiteEternity_FHD.exe 0x43a1a0 + WhiteEternity.hcb
            // (0x0409ec, 0x089a90, 0x08a032, 0x08e5a0, 0x08e614) & AstralAirFinale.hcb:
            //   0: query & clear pending close request -> Bool(true)/Null
            //   1: allow direct close; 2: route close to ExitMode(0)
            //   3: enter exit-modal (pause other threads while exit confirm/byebye runs on tid)
            //   4: leave exit-modal (resume other threads — called on Cancel/No, NEVER quits!)
            const int32_t cmd = AsInt(a[0]);
            exit_mode_ = cmd;
            if (cmd == 0) {
                const bool was_requested = close_requested_;
                close_requested_ = false;
                t.temp = MakeBool(was_requested);
            } else if (cmd == 3) {
                exit_modal_tid_ = static_cast<int32_t>(tid);
            } else if (cmd == 4) {
                exit_modal_tid_ = -1;
            }
            return;
        }
        case SyscallOp::kExitDialog:
            return;
        case SyscallOp::kTitleMenu:
            in_title_menu_ = as_flag(a[0]);
            return;
        case SyscallOp::kSysProjFolder:
            proj_folder_ = ResolveRawString(a[0]);
            return;
        case SyscallOp::kSysAtSkipName:
        case SyscallOp::kMenuMessSkip:
        case SyscallOp::kDebmess:
            return;

        // ---- Utilities & Flags & History ----
        case SyscallOp::kFloatToInt:
            t.temp = MakeInt(static_cast<int32_t>(AsFloat(a[0])));
            return;
        case SyscallOp::kIntToText: {
            const int32_t val = AsInt(a[0]);
            const int32_t digits = std::clamp(AsInt(a[1]), 0, 16);
            char buf[32];
            if (digits > 0) {
                std::snprintf(buf, sizeof(buf), "%0*d", digits, val);
            } else {
                std::snprintf(buf, sizeof(buf), "%d", val);
            }
            t.temp = AllocDynString(std::string(buf));
            return;
        }
        case SyscallOp::kRand:
            t.temp = MakeInt(static_cast<int32_t>(rng_() & 0x7FFFFFFFu));
            return;
        case SyscallOp::kFlagGet: {
            const int32_t idx = AsInt(a[0]);
            if (idx >= 0 && std::cmp_less(idx, kSystemFlagsCount)) {
                t.temp = MakeInt(static_cast<int32_t>(global_save_.system_flags[idx]));
            }
            return;
        }
        case SyscallOp::kFlagSet: {
            const int32_t idx = AsInt(a[0]);
            if (idx >= 0 && std::cmp_less(idx, kSystemFlagsCount)) {
                global_save_.system_flags[idx] = static_cast<uint32_t>(AsInt(a[1]));
                if (idx == 0 && ren != nullptr) {
                    const int32_t sys_ms = ResolveSystemTextSpeedMs();
                    for (uint32_t slot = 0; slot < kMaxTextBuffers; ++slot) {
                        if (text_uses_system_speed_[slot]) {
                            ren->TextSpeed(static_cast<int32_t>(slot), sys_ms);
                        }
                    }
                }
            }
            return;
        }
        case SyscallOp::kHistoryGet: {
            // Verified in WhiteEternity.hcb (0x05fa06, 0x09eeb6, 0x0a01be..0x0a01d2, 0x09fca0) &
            // AstralAirFinale.hcb (0x075ebc, 0x0bd0ad, 0x0be3b5..0x0be3c9, 0x0bde97):
            //   HistoryGet(Null, Null)   -> returns total entry count (Int)
            //   HistoryGet(field, index) -> field 0=name (Str), 1=text (Str), 2=voice ID
            //   (Int/Null);
            //                               index 0=newest!
            if (a[0].tag == static_cast<uint8_t>(ValueTag::kNull) &&
                a[1].tag == static_cast<uint8_t>(ValueTag::kNull)) {
                t.temp = MakeInt(static_cast<int32_t>(history_.size()));
                return;
            }
            const int32_t field = AsInt(a[0]);
            const int32_t idx = AsInt(a[1]);
            if (field < 0 || field >= 3 || idx < 0 ||
                std::cmp_greater_equal(idx, history_.size())) {
                t.temp = MakeNull();
                return;
            }
            const HistoryField& hf =
                history_[static_cast<size_t>(idx)].fields[static_cast<size_t>(field)];
            if (hf.str.has_value()) {
                t.temp = AllocDynString(*hf.str);
            } else if (hf.is_set && hf.value.tag != static_cast<uint8_t>(ValueTag::kNull)) {
                t.temp = hf.value;
            } else if (field == 0 || field == 1) {
                // Backlog checks `HistoryGet(0, idx) != ""` to decide whether to show nameplate.
                t.temp = AllocDynString(std::string{});
            } else {
                // Backlog checks `HistoryGet(2, idx) != Null` to decide whether to show voice icon.
                t.temp = MakeNull();
            }
            return;
        }
        case SyscallOp::kHistorySet: {
            // Verified in WhiteEternity.hcb (0x05c3ec..0x05c3fc, 0x05c932) & AstralAirFinale.hcb
            // (0x0728a2..0x0728b2, 0x072de8):
            //   HistorySet(Null, Null)  -> commits/closes current entry so next line pushes new
            //   HistorySet(0, speaker)  -> speaker name string (or Null) of newest entry
            //   HistorySet(1, text)     -> dialogue body string of newest entry
            //   HistorySet(2, voice_id) -> 9-digit integer voice ID (G[292]) or Null
            if (a[0].tag == static_cast<uint8_t>(ValueTag::kNull) &&
                a[1].tag == static_cast<uint8_t>(ValueTag::kNull)) {
                history_entry_open_ = false;
                return;
            }
            const int32_t field = AsInt(a[0]);
            if (field < 0 || field >= 3) {
                return;
            }
            if (!history_entry_open_ || history_.empty() ||
                (field == 0 && history_.front().fields[0].is_set)) {
                history_.emplace_front();
                if (history_.size() > kMaxHistoryEntries) {
                    history_.pop_back();
                }
                history_entry_open_ = true;
            }
            HistoryField& hf = history_.front().fields[static_cast<size_t>(field)];
            hf.is_set = true;
            const auto vtag = static_cast<ValueTag>(a[1].tag);
            if (vtag == ValueTag::kConstStr || vtag == ValueTag::kDynStr) {
                hf.str = ResolveRawString(a[1]);
                hf.value = MakeNull();
            } else {
                hf.str.reset();
                hf.value = a[1];
            }
            return;
        }

        // ---- Save / Load ----
        case SyscallOp::kSaveThumbSize:
            global_save_.save_thumb_width = std::max(1, AsInt(a[0]));
            global_save_.save_thumb_height = std::max(1, AsInt(a[1]));
            return;
        case SyscallOp::kSaveCreate: {
            const int32_t cmd = AsInt(a[0]);
            if (cmd == 0) {
                pending_save_title_cp932_ = ResolveRawString(a[1]);
                if (pending_save_.has_value()) {
                    pending_save_->title_cp932 = pending_save_title_cp932_;
                }
            } else if (cmd == 1) {
                pending_save_comment_cp932_ = ResolveRawString(a[1]);
                if (pending_save_.has_value()) {
                    pending_save_->comment_cp932 = pending_save_comment_cp932_;
                }
            } else if (cmd == 2) {
                pending_save_extra_cp932_ = ResolveRawString(a[1]);
                if (pending_save_.has_value()) {
                    pending_save_->extra_cp932 = pending_save_extra_cp932_;
                }
            } else if (cmd == 3) {
                // Defer snapshot capture to end of current StepFrame() (after ThreadNext yields).
                // arg1 == Null stages into pending_save_; integer arg1 also writes to that slot.
                pending_save_capture_ = true;
                pending_save_caller_tid_ = tid;
                if (a[1].tag != static_cast<uint8_t>(ValueTag::kNull)) {
                    pending_save_write_slot_ = AsInt(a[1]);
                } else {
                    pending_save_write_slot_.reset();
                }
            }
            return;
        }
        case SyscallOp::kSaveWrite: {
            const int32_t slot = AsInt(a[0]);
            if (pending_save_.has_value()) {
                if (backends_.save != nullptr) {
                    SlotSaveData snap = *pending_save_;
                    snap.slot_id = slot;
                    snap.timestamp_unix = static_cast<uint64_t>(std::time(nullptr));
                    std::vector<uint8_t> bytes;
                    if (SaveFormat::SerializeSlotSave(snap, bytes) == StatusCode::kOk) {
                        (void)backends_.save->WriteSlotSave(slot, bytes);
                    }
                    (void)FlushGlobalSave();
                }
            } else {
                // Quick-save without prior SaveCreate(3): defer capture+write to end of frame.
                pending_save_capture_ = true;
                pending_save_caller_tid_ = tid;
                pending_save_write_slot_ = slot;
            }
            return;
        }
        case SyscallOp::kSaveData: {
            const int32_t cmd = AsInt(a[0]);
            const int32_t slot = AsInt(a[1]);
            auto load_slot = [&](SlotSaveData& out_snap) -> bool {
                if (backends_.save == nullptr) {
                    return false;
                }
                std::vector<uint8_t> bytes;
                return backends_.save->ReadSlotSave(slot, bytes) == StatusCode::kOk &&
                       SaveFormat::ParseSlotSave(bytes, out_snap) == StatusCode::kOk;
            };
            switch (cmd) {
                case 0:  // Refresh slot cache (void)
                    return;
                case 1: {  // Exists (Bool: true or Null)
                    const bool exists =
                        backends_.save != nullptr && backends_.save->SlotExists(slot);
                    t.temp = MakeBool(exists);
                    return;
                }
                case 2:  // Delete
                    if (backends_.save != nullptr) {
                        (void)backends_.save->DeleteSlotSave(slot);
                    }
                    return;
                case 3:  // Copy slot -> arg2
                    if (backends_.save != nullptr) {
                        std::vector<uint8_t> bytes;
                        if (backends_.save->ReadSlotSave(slot, bytes) == StatusCode::kOk) {
                            (void)backends_.save->WriteSlotSave(AsInt(a[2]), bytes);
                        }
                    }
                    return;
                case 4: {  // Title string (raw CP932)
                    SlotSaveData snap;
                    if (load_slot(snap)) {
                        t.temp = AllocDynString(std::move(snap.title_cp932));
                    }
                    return;
                }
                case 5: {  // Comment string (raw CP932)
                    SlotSaveData snap;
                    if (load_slot(snap)) {
                        t.temp = AllocDynString(std::move(snap.comment_cp932));
                    }
                    return;
                }
                case 6: {  // Extra string (raw CP932)
                    SlotSaveData snap;
                    if (load_slot(snap)) {
                        t.temp = AllocDynString(std::move(snap.extra_cp932));
                    }
                    return;
                }
                case 7:
                case 8:
                case 9:
                case 10:
                case 11:
                case 12: {  // Windows SYSTEMTIME: Year / Month / Day / DayOfWeek / Hour / Min
                    SlotSaveData snap;
                    if (load_slot(snap) && snap.timestamp_unix > 0u) {
                        const auto tt = static_cast<std::time_t>(snap.timestamp_unix);
                        std::tm tm_buf{};
                        if (localtime_r(&tt, &tm_buf) != nullptr) {
                            int32_t val = -1;
                            if (cmd == 7)
                                val = tm_buf.tm_year + 1900;
                            else if (cmd == 8)
                                val = tm_buf.tm_mon + 1;
                            else if (cmd == 9)
                                val = tm_buf.tm_mday;
                            else if (cmd == 10)
                                val = tm_buf.tm_wday;
                            else if (cmd == 11)
                                val = tm_buf.tm_hour;
                            else if (cmd == 12)
                                val = tm_buf.tm_min;
                            t.temp = MakeInt(val);
                            return;
                        }
                    }
                    t.temp = MakeInt(-1);
                    return;
                }
                case 13: {  // Load saved thumbnail RGBA into GraphSlot[arg2]
                    SlotSaveData snap;
                    const int32_t graph_slot = AsInt(a[2]);
                    if (load_slot(snap) && snap.thumbnail.width > 0u &&
                        snap.thumbnail.height > 0u &&
                        snap.thumbnail.rgba.size() == static_cast<size_t>(snap.thumbnail.width) *
                                                          snap.thumbnail.height * 4u) {
                        if (ren != nullptr) {
                            ren->GraphLoadRgba(
                                graph_slot, static_cast<int32_t>(snap.thumbnail.width),
                                static_cast<int32_t>(snap.thumbnail.height), snap.thumbnail.rgba);
                        }
                        t.temp = MakeBool(true);
                    } else {
                        t.temp = MakeBool(false);
                    }
                    return;
                }
                default:
                    return;
            }
        }
        case SyscallOp::kLoad: {
            const int32_t slot = AsInt(a[0]);
            if (backends_.save != nullptr) {
                std::vector<uint8_t> bytes;
                if (backends_.save->ReadSlotSave(slot, bytes) == StatusCode::kOk) {
                    SlotSaveData snap;
                    if (SaveFormat::ParseSlotSave(bytes, snap) == StatusCode::kOk) {
                        (void)RestoreSlotSnapshot(snap);
                        load_triggered_ = true;
                        t.yielded = true;
                        return;
                    }
                }
            }
            t.temp = MakeBool(false);
            return;
        }

        // ---- Cooperative Threads & Timers ----
        case SyscallOp::kThreadStart: {
            const int32_t slot = AsInt(a[0]);
            const auto pc = static_cast<uint32_t>(AsInt(a[1]));
            if (slot >= 0 && std::cmp_less(slot, kMaxThreads) && pc < program_->bytecode.size()) {
                Thread& nt = threads_[slot];
                nt = Thread{};
                nt.active = true;
                nt.pc = pc;
            }
            return;
        }
        case SyscallOp::kThreadExit: {
            const int32_t target = a[0].tag == static_cast<uint8_t>(ValueTag::kNull)
                                       ? static_cast<int32_t>(tid)
                                       : AsInt(a[0]);
            if (target >= 0 && std::cmp_less(target, kMaxThreads)) {
                threads_[target].active = false;
                threads_[target].yielded = true;
                if (exit_modal_tid_ == target) {
                    exit_modal_tid_ = -1;
                }
                // Verified in BOTH WhiteEternity.hcb (0x0415cf) and AstralAirFinale.hcb (0x05a861):
                // ThreadExit(0) is the sole exit syscall at the end of ExitFunc (after
                // menu_byebye). Terminating main thread 0 exits the entire FVP engine even if
                // helper threads run.
                if (target == 0) {
                    (void)FlushGlobalSave();
                    for (auto& th : threads_) {
                        th.active = false;
                        th.yielded = true;
                    }
                    exit_requested_ = true;
                    running_ = false;
                }
            }
            return;
        }
        case SyscallOp::kThreadNext:
            t.yielded = true;
            return;
        case SyscallOp::kThreadWait:
        case SyscallOp::kThreadSleep:
            t.wait_ms = std::max(0, AsInt(a[0]));
            t.yielded = true;
            return;
        case SyscallOp::kThreadRaise:
            if (const int32_t target = AsInt(a[0]);
                target >= 0 && std::cmp_less(target, kMaxThreads)) {
                threads_[target].wait_ms = 0;
            }
            return;

        case SyscallOp::kTimerSet: {
            // Verified at WhiteEternity_FHD.exe 0x43cf90: TimerSet(id, dur_ms) starts timer id
            // with elapsed=0, duration=dur_ms (dur_ms==0 supported as free-running ms timer).
            const int32_t id = AsInt(a[0]);
            const int32_t dur_ms = std::clamp(AsInt(a[1]), 0, 100000);
            timers_[id] = TimerState{.active = true, .elapsed_ms = 0, .duration_ms = dur_ms};
            return;
        }
        case SyscallOp::kTimerGet: {
            // Verified at WhiteEternity_FHD.exe 0x43cec0:
            //   max_val in [1..10000] -> returns max_val if done, else elapsed * max_val / duration
            //   otherwise             -> returns raw elapsed_ms (or 0 if countdown completed)
            const int32_t id = AsInt(a[0]);
            const auto it = timers_.find(id);
            const bool has_scale = (a[1].tag == static_cast<uint8_t>(ValueTag::kInt) &&
                                    AsInt(a[1]) >= 1 && AsInt(a[1]) <= 10000);
            const int32_t scale = has_scale ? AsInt(a[1]) : 0;
            if (it == timers_.end()) {
                t.temp = MakeInt(has_scale ? scale : 0);
                return;
            }
            const TimerState& ts = it->second;
            if (has_scale) {
                if (!ts.active || ts.duration_ms <= 0) {
                    t.temp = MakeInt(scale);
                } else {
                    const int64_t scaled =
                        (static_cast<int64_t>(ts.elapsed_ms) * scale) / ts.duration_ms;
                    t.temp = MakeInt(static_cast<int32_t>(std::clamp<int64_t>(scaled, 0, scale)));
                }
            } else {
                t.temp = MakeInt(ts.active ? ts.elapsed_ms : 0);
            }
            return;
        }
        case SyscallOp::kTimerSuspend:
            timers_suspended_ = as_flag(a[0]);
            return;

        // ---- Unused LipSync (safe stubs) ----
        case SyscallOp::kLipAnim:
            if (ren != nullptr) {
                ren->LipAnim(AsInt(a[0]), AsInt(a[1]), AsInt(a[2]), AsInt(a[3]), AsInt(a[4]),
                             AsInt(a[5]), AsInt(a[6]), AsInt(a[7]));
            }
            return;
        case SyscallOp::kLipSync:
            if (ren != nullptr) ren->LipSync(AsInt(a[0]), AsInt(a[1]));
            return;

        case SyscallOp::kUnknown:
            ++stats_.unhandled_syscalls;
            return;
    }
}

}  // namespace we::vm
