#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "we/subsystems.h"
#include "we/types.h"
#include "we/vm/hcb_loader.h"
#include "we/vm/save_format.h"
#include "we/vm/text_decoder.h"

namespace we::vm {

struct VmBackends {
    IRenderBackend* render = nullptr;
    IAudioBackend* audio = nullptr;
    IVideoBackend* video = nullptr;
    IInputBackend* input = nullptr;
    ISaveBackend* save = nullptr;
};

struct VmStats {
    uint64_t instructions_executed = 0;
    uint64_t syscalls_executed = 0;
    uint64_t unknown_opcodes = 0;
    uint64_t unhandled_syscalls = 0;
    uint64_t frames_stepped = 0;
};

struct HistoryField {
    bool is_set = false;
    std::optional<std::string> str;  // Raw CP932 bytes for kConstStr / kDynStr (safe across Load)
    RawFvpValue value{};  // Preserves kInt (e.g. 9-digit voice ID!), kFloat, kBool, kNull
};

struct HistoryEntry {
    // Field 0 = speaker name, Field 1 = dialogue text, Field 2 = voice ID (Int or Null).
    std::array<HistoryField, 3> fields{};
};

class FvpVm {
   public:
    FvpVm(const HcbProgram* program, VmBackends backends,
          const TextDecoder* text_decoder = nullptr);

    // Initializes globals (loading save.bin if ISaveBackend provides one) and starts thread 0 at
    // entry_point.
    [[nodiscard]] StatusCode Reset();

    // Runs one frame of all active cooperative threads + timers + animations (matching 0x43f64d
    // loop). Returns false if VM has exited (ExitMode quit or all threads terminated) or hit a
    // fatal error. Real FVP is strictly cooperative (yields only on ThreadNext/Wait/DissolveWait);
    // ALBUM/CG character switches (0x048fa3) scan 1,022 CG entries 16+ times after wiping prims
    // 2600..3499 (~250k-350k insns before 0x09dd78 rebuilds UI), so default cap must stay well
    // above 1M to avoid preempting mid-rebuild and flashing blank UI frames.
    [[nodiscard]] bool StepFrame(int32_t dt_ms, uint32_t max_insns_per_thread = 4000000);

    // Direct global & state inspection (for tests, Save/Load, and Android native settings bridge).
    [[nodiscard]] RawFvpValue GetGlobal(uint16_t index) const noexcept;
    void SetGlobal(uint16_t index, RawFvpValue value) noexcept;
    [[nodiscard]] int32_t GetGlobalInt(uint16_t index) const noexcept;
    void SetGlobalInt(uint16_t index, int32_t val) noexcept;

    [[nodiscard]] GlobalSaveData& GlobalSave() noexcept { return global_save_; }
    [[nodiscard]] const GlobalSaveData& GlobalSave() const noexcept { return global_save_; }

    // Synchronizes non-volatile globals G[1867..3926] <-> global_save_ and writes save.bin.
    [[nodiscard]] StatusCode FlushGlobalSave();
    [[nodiscard]] StatusCode LoadGlobalSave();

    // Helper conversions for FVP values.
    [[nodiscard]] static RawFvpValue MakeNull() noexcept {
        return RawFvpValue{.tag = 0, .aux0 = 0, .aux1 = 0, .payload = 0};
    }
    [[nodiscard]] static RawFvpValue MakeBool(bool b) noexcept {
        return b ? RawFvpValue{.tag = static_cast<uint8_t>(ValueTag::kBool),
                               .aux0 = 0,
                               .aux1 = 0,
                               .payload = 1}
                 : MakeNull();
    }
    [[nodiscard]] static RawFvpValue MakeInt(int32_t v) noexcept;
    [[nodiscard]] static RawFvpValue MakeFloat(float v) noexcept;
    [[nodiscard]] static RawFvpValue MakeConstStr(uint32_t hcb_offset) noexcept {
        return RawFvpValue{.tag = static_cast<uint8_t>(ValueTag::kConstStr),
                           .aux0 = 0,
                           .aux1 = 0,
                           .payload = hcb_offset};
    }

    [[nodiscard]] static bool IsTruthy(RawFvpValue v) noexcept;
    [[nodiscard]] static int32_t AsInt(RawFvpValue v) noexcept;
    [[nodiscard]] static float AsFloat(RawFvpValue v) noexcept;
    [[nodiscard]] std::string ResolveRawString(RawFvpValue v) const;
    [[nodiscard]] std::string ResolveDisplayString(RawFvpValue v) const;
    [[nodiscard]] RawFvpValue AllocDynString(std::string raw_cp932);
    [[nodiscard]] RawFvpValue AllocArray();

    [[nodiscard]] const VmStats& Stats() const noexcept { return stats_; }
    [[nodiscard]] bool IsRunning() const noexcept { return running_; }
    [[nodiscard]] bool HasExitRequested() const noexcept { return exit_requested_; }
    [[nodiscard]] bool ExitRequested() const noexcept { return exit_requested_; }
    void RequestWindowClose() noexcept { close_requested_ = true; }
    [[nodiscard]] bool IsFastSkipping() const noexcept;
    [[nodiscard]] bool NeedsImmediateTick() const noexcept;
    [[nodiscard]] int32_t ActiveThreadCount() const noexcept;
    [[nodiscard]] const std::string& LastError() const noexcept { return last_error_; }
    [[nodiscard]] const std::string& ProjectFolder() const noexcept { return proj_folder_; }

   private:
    struct CallFrame {
        uint32_t return_pc = 0;
        uint32_t base_sp = 0;
        uint8_t arg_count = 0;
        uint8_t local_count = 0;
    };

    struct Thread {
        bool active = false;
        bool yielded = false;
        bool waiting_dissolve = false;
        int32_t wait_ms = 0;
        uint32_t pc = 0;
        RawFvpValue temp{};
        std::vector<RawFvpValue> stack;
        std::vector<CallFrame> frames;
    };

    struct ArrayStore {
        std::unordered_map<int32_t, RawFvpValue> items;
    };

    struct TimerState {
        bool active = false;
        int32_t elapsed_ms = 0;
        int32_t duration_ms = 0;
    };

    // Syscall ID enum resolved once at construction by name for O(1) dispatch!
    enum class SyscallOp : uint16_t {
        kUnknown = 0,
        kAudioLoad,
        kAudioPlay,
        kAudioSilentOn,
        kAudioState,
        kAudioStop,
        kAudioType,
        kAudioVol,
        kColorSet,
        kControlMask,
        kControlPulse,
        kCursorChange,
        kCursorMove,
        kCursorShow,
        kDebmess,
        kDissolve,
        kDissolveWait,
        kExitDialog,
        kExitMode,
        kFlagGet,
        kFlagSet,
        kFloatToInt,
        kGaijiLoad,
        kGraphLoad,
        kGraphRGB,
        kIntToText,
        kHistoryGet,
        kHistorySet,
        kInputFlash,
        kInputGetCursIn,
        kInputGetCursX,
        kInputGetCursY,
        kInputGetDown,
        kInputGetEvent,
        kInputGetRepeat,
        kInputGetState,
        kInputGetUp,
        kInputGetWheel,
        kInputSetClick,
        kLipAnim,
        kLipSync,
        kLoad,
        kMenuMessSkip,
        kMotionAlpha,
        kMotionAlphaStop,
        kMotionAlphaTest,
        kMotionAnim,
        kMotionAnimStop,
        kMotionAnimTest,
        kMotionMove,
        kMotionMoveStop,
        kMotionMoveTest,
        kMotionMoveR,
        kMotionMoveRStop,
        kMotionMoveRTest,
        kMotionMoveS2,
        kMotionMoveS2Stop,
        kMotionMoveS2Test,
        kMotionMoveZ,
        kMotionMoveZStop,
        kMotionMoveZTest,
        kMotionPause,
        kMovie,
        kMovieState,
        kMovieStop,
        kPartsAssign,
        kPartsLoad,
        kPartsMotion,
        kPartsMotionPause,
        kPartsMotionStop,
        kPartsMotionTest,
        kPartsRGB,
        kPartsSelect,
        kPrimExitGroup,
        kPrimGroupIn,
        kPrimGroupMove,
        kPrimGroupOut,
        kPrimHit,
        kPrimSetAlpha,
        kPrimSetBlend,
        kPrimSetDraw,
        kPrimSetNull,
        kPrimSetOP,
        kPrimSetRS,
        kPrimSetRS2,
        kPrimSetSnow,
        kPrimSetSprt,
        kPrimSetText,
        kPrimSetTile,
        kPrimSetUV,
        kPrimSetWH,
        kPrimSetXY,
        kPrimSetZ,
        kRand,
        kSaveCreate,
        kSaveThumbSize,
        kSaveData,
        kSaveWrite,
        kSnow,
        kSnowStart,
        kSnowStop,
        kSoundLoad,
        kSoundMasterVol,
        kSoundPlay,
        kSoundSilentOn,
        kSoundStop,
        kSoundType,
        kSoundTypeVol,
        kSoundVol,
        kSysAtSkipName,
        kSysProjFolder,
        kTextBuff,
        kTextClear,
        kTextColor,
        kTextFont,
        kTextFontCount,
        kTextFontGet,
        kTextFontName,
        kTextFontSet,
        kTextFormat,
        kTextFunction,
        kTextOutSize,
        kTextPause,
        kTextPos,
        kTextPrint,
        kTextRepaint,
        kTextShadowDist,
        kTextSize,
        kTextSkip,
        kTextSpace,
        kTextSpeed,
        kTextSuspendChr,
        kTextTest,
        kThreadExit,
        kThreadNext,
        kThreadRaise,
        kThreadSleep,
        kThreadStart,
        kThreadWait,
        kTimerGet,
        kTimerSet,
        kTimerSuspend,
        kTitleMenu,
        kV3DMotion,
        kV3DMotionPause,
        kV3DMotionStop,
        kV3DMotionTest,
        kV3DSet,
        kWindowMode,
    };

    void BuildSyscallDispatchTable();
    bool RunThread(uint32_t tid, int32_t dt_ms, uint32_t max_insns, bool fast_skip);
    bool StepInstruction(uint32_t tid, Thread& t);
    void InvokeSyscall(uint32_t tid, Thread& t, uint16_t syscall_id);
    [[nodiscard]] int32_t ResolveSystemTextSpeedMs() const noexcept;

    // Local/array stack helpers
    [[nodiscard]] RawFvpValue& AccessLocal(Thread& t, int8_t idx);
    [[nodiscard]] RawFvpValue ArrayGet(RawFvpValue& container, int32_t key);
    void ArraySet(RawFvpValue& container, int32_t key, RawFvpValue val);

    // Value arithmetic / comparisons
    [[nodiscard]] RawFvpValue EvalAdd(RawFvpValue lhs, RawFvpValue rhs);
    [[nodiscard]] RawFvpValue EvalNumericBinOp(uint8_t op, RawFvpValue lhs, RawFvpValue rhs);
    [[nodiscard]] bool EvalEqual(RawFvpValue lhs, RawFvpValue rhs) const;
    [[nodiscard]] int32_t EvalCompare(RawFvpValue lhs, RawFvpValue rhs) const;

    // Save helpers
    [[nodiscard]] SlotSaveData CaptureSlotSnapshot(int32_t slot_id) const;
    [[nodiscard]] StatusCode RestoreSlotSnapshot(const SlotSaveData& snap);
    void SyncNonVolatileToGlobalSave();
    void SyncGlobalSaveToNonVolatile();

    const HcbProgram* program_ = nullptr;
    VmBackends backends_{};
    const TextDecoder* text_decoder_ = nullptr;

    std::vector<SyscallOp> syscall_ops_;
    std::vector<RawFvpValue> globals_;
    std::vector<std::string> dyn_strings_;
    std::vector<ArrayStore> arrays_;
    std::array<Thread, kMaxThreads> threads_{};

    // Timers (slots 0..15, exact WhiteEternity_FHD.exe 0x43cf90 / 0x43cec0 / 0x436ec0 layout)
    std::unordered_map<int32_t, TimerState> timers_;
    bool timers_suspended_ = false;
    std::array<AudioCategory, 4> audio_slot_categories_{AudioCategory::kBgm, AudioCategory::kBgm,
                                                        AudioCategory::kBgm, AudioCategory::kVoice};
    std::array<uint8_t, kMaxTextBuffers> text_skip_masks_{};
    std::array<bool, kMaxTextBuffers> text_uses_system_speed_{};

    // Backlog history ring buffer (index 0 = newest, capped at 200) & save slot staging
    static constexpr size_t kMaxHistoryEntries = 200;
    std::deque<HistoryEntry> history_;
    bool history_entry_open_ = false;
    std::optional<SlotSaveData> pending_save_;
    std::string pending_save_title_cp932_;
    std::string pending_save_comment_cp932_;
    std::string pending_save_extra_cp932_;
    bool pending_save_capture_ = false;
    uint32_t pending_save_caller_tid_ = 0;
    std::optional<int32_t> pending_save_write_slot_;
    bool load_triggered_ = false;
    GlobalSaveData global_save_;

    std::mt19937 rng_{std::random_device{}()};
    std::string proj_folder_;
    std::string last_error_;
    bool running_ = false;
    bool exit_requested_ = false;
    bool close_requested_ = false;
    bool in_title_menu_ = false;
    bool ctrl_masked_ = false;
    bool control_pulse_pending_ = false;
    int32_t exit_mode_ = 0;
    int32_t exit_modal_tid_ = -1;
    VmStats stats_{};
};

}  // namespace we::vm
