#include "we/vm/fvp_vm.h"

#include <cmath>
#include <cstring>
#include <ctime>
#include <utility>

namespace we::vm {
namespace {

uint16_t ReadU16Le(const std::vector<uint8_t>& b, uint32_t off) noexcept {
    return static_cast<uint16_t>(static_cast<uint32_t>(b[off]) |
                                 (static_cast<uint32_t>(b[off + 1]) << 8u));
}

int16_t ReadI16Le(const std::vector<uint8_t>& b, uint32_t off) noexcept {
    return static_cast<int16_t>(ReadU16Le(b, off));
}

uint32_t ReadU32Le(const std::vector<uint8_t>& b, uint32_t off) noexcept {
    return static_cast<uint32_t>(b[off]) | (static_cast<uint32_t>(b[off + 1]) << 8u) |
           (static_cast<uint32_t>(b[off + 2]) << 16u) | (static_cast<uint32_t>(b[off + 3]) << 24u);
}

int32_t ReadI32Le(const std::vector<uint8_t>& b, uint32_t off) noexcept {
    return static_cast<int32_t>(ReadU32Le(b, off));
}

float ReadF32Le(const std::vector<uint8_t>& b, uint32_t off) noexcept {
    const uint32_t bits = ReadU32Le(b, off);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(float));
    return f;
}

}  // namespace

RawFvpValue FvpVm::MakeInt(int32_t v) noexcept {
    RawFvpValue r;
    r.tag = static_cast<uint8_t>(ValueTag::kInt);
    r.payload = static_cast<uint32_t>(v);
    return r;
}

RawFvpValue FvpVm::MakeFloat(float v) noexcept {
    RawFvpValue r;
    r.tag = static_cast<uint8_t>(ValueTag::kFloat);
    std::memcpy(&r.payload, &v, sizeof(float));
    return r;
}

bool FvpVm::IsTruthy(RawFvpValue v) noexcept {
    // Verified against WhiteEternity_FHD.exe: JZ (0x445a56), AND (0x444eb5), OR (0x444ef5)
    // only check `cmp byte ptr [val], 0` (tag != kNull). Int(0) (PUSHI8 0) & Float(0.0f) are
    // TRUTHY (e.g. Title Menu `while(true)` at 0x08ba14 is `PUSHI8 0; JZ`).
    return static_cast<ValueTag>(v.tag) != ValueTag::kNull;
}

int32_t FvpVm::AsInt(RawFvpValue v) noexcept {
    switch (static_cast<ValueTag>(v.tag)) {
        case ValueTag::kNull:
            return 0;
        case ValueTag::kBool:
            return v.payload != 0 ? 1 : 0;
        case ValueTag::kInt:
            return static_cast<int32_t>(v.payload);
        case ValueTag::kFloat: {
            float f = 0.0f;
            std::memcpy(&f, &v.payload, sizeof(float));
            return static_cast<int32_t>(f);
        }
        default:
            return 0;
    }
}

float FvpVm::AsFloat(RawFvpValue v) noexcept {
    switch (static_cast<ValueTag>(v.tag)) {
        case ValueTag::kFloat: {
            float f = 0.0f;
            std::memcpy(&f, &v.payload, sizeof(float));
            return f;
        }
        default:
            return static_cast<float>(AsInt(v));
    }
}

FvpVm::FvpVm(const HcbProgram* program, VmBackends backends, const TextDecoder* text_decoder)
    : program_(program), backends_(backends), text_decoder_(text_decoder) {
    BuildSyscallDispatchTable();
}

StatusCode FvpVm::Reset() {
    if (program_ == nullptr || program_->bytecode.size() <= 4) {
        return StatusCode::kInvalidArgument;
    }

    const uint32_t total_g = program_->TotalGlobalCount();
    globals_.assign(total_g, MakeNull());
    dyn_strings_.clear();
    arrays_.clear();
    timers_.clear();
    timers_suspended_ = false;
    audio_slot_categories_ = {AudioCategory::kBgm, AudioCategory::kBgm, AudioCategory::kBgm,
                              AudioCategory::kVoice};
    text_skip_masks_.fill(0);
    text_uses_system_speed_.fill(false);
    history_.clear();
    history_entry_open_ = false;
    pending_save_.reset();
    pending_save_title_cp932_.clear();
    pending_save_comment_cp932_.clear();
    pending_save_extra_cp932_.clear();
    pending_save_capture_ = false;
    pending_save_caller_tid_ = 0;
    pending_save_write_slot_.reset();
    load_triggered_ = false;
    proj_folder_.clear();
    last_error_.clear();
    stats_ = VmStats{};
    exit_requested_ = false;
    close_requested_ = false;
    in_title_menu_ = false;
    ctrl_masked_ = false;
    control_pulse_pending_ = false;
    exit_mode_ = 0;
    exit_modal_tid_ = -1;

    global_save_ = GlobalSaveData();
    global_save_.non_volatile_globals.assign(program_->non_volatile_global_count, MakeNull());
    if (backends_.save != nullptr) {
        (void)LoadGlobalSave();
    }

    for (auto& th : threads_) {
        th = Thread{};
    }

    // Spawn main thread 0 at program_->entry_point.
    Thread& t0 = threads_[0];
    t0.active = true;
    t0.pc = program_->entry_point;
    t0.stack.reserve(256);
    t0.frames.reserve(32);

    running_ = true;
    return StatusCode::kOk;
}

RawFvpValue FvpVm::GetGlobal(uint16_t index) const noexcept {
    if (index >= globals_.size()) {
        return MakeNull();
    }
    return globals_[index];
}

void FvpVm::SetGlobal(uint16_t index, RawFvpValue value) noexcept {
    if (index < globals_.size()) {
        globals_[index] = value;
    }
}

int32_t FvpVm::GetGlobalInt(uint16_t index) const noexcept {
    return AsInt(GetGlobal(index));
}

void FvpVm::SetGlobalInt(uint16_t index, int32_t val) noexcept {
    SetGlobal(index, MakeInt(val));
}

void FvpVm::SyncNonVolatileToGlobalSave() {
    if (program_ == nullptr) {
        return;
    }
    const uint32_t base = program_->volatile_global_count;
    const uint32_t count = program_->non_volatile_global_count;
    global_save_.non_volatile_globals.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t idx = base + i;
        global_save_.non_volatile_globals[i] = idx < globals_.size() ? globals_[idx] : MakeNull();
    }
}

void FvpVm::SyncGlobalSaveToNonVolatile() {
    if (program_ == nullptr) {
        return;
    }
    const uint32_t base = program_->volatile_global_count;
    const uint32_t count = program_->non_volatile_global_count;
    for (uint32_t i = 0; i < count && i < global_save_.non_volatile_globals.size(); ++i) {
        const uint32_t idx = base + i;
        if (idx < globals_.size()) {
            globals_[idx] = global_save_.non_volatile_globals[i];
        }
    }
}

StatusCode FvpVm::FlushGlobalSave() {
    if (backends_.save == nullptr) {
        return StatusCode::kOk;
    }
    SyncNonVolatileToGlobalSave();
    std::vector<uint8_t> bytes;
    const StatusCode ser = SaveFormat::SerializeGlobalSave(global_save_, bytes);
    if (ser != StatusCode::kOk) {
        return ser;
    }
    return backends_.save->WriteGlobalSave(bytes);
}

StatusCode FvpVm::LoadGlobalSave() {
    if (backends_.save == nullptr || program_ == nullptr) {
        return StatusCode::kInvalidArgument;
    }
    std::vector<uint8_t> bytes;
    const StatusCode rc = backends_.save->ReadGlobalSave(bytes);
    if (rc != StatusCode::kOk) {
        return rc;
    }
    GlobalSaveData loaded;
    const StatusCode parsed =
        SaveFormat::ParseGlobalSave(bytes, program_->non_volatile_global_count, loaded);
    if (parsed != StatusCode::kOk) {
        return parsed;
    }
    global_save_ = std::move(loaded);
    SyncGlobalSaveToNonVolatile();
    return StatusCode::kOk;
}

std::string FvpVm::ResolveRawString(RawFvpValue v) const {
    const auto tag = static_cast<ValueTag>(v.tag);
    if (tag == ValueTag::kConstStr && program_ != nullptr) {
        return std::string(program_->ReadConstString(v.payload));
    }
    if (tag == ValueTag::kDynStr && v.payload < dyn_strings_.size()) {
        return dyn_strings_[v.payload];
    }
    return {};
}

std::string FvpVm::ResolveDisplayString(RawFvpValue v) const {
    const std::string raw = ResolveRawString(v);
    if (raw.empty()) {
        return {};
    }
    if (text_decoder_ != nullptr) {
        return text_decoder_->DecodeDisplayText(raw);
    }
    return TextDecoder::DecodeCp932ToUtf8(raw);
}

RawFvpValue FvpVm::AllocDynString(std::string raw_cp932) {
    const auto idx = static_cast<uint32_t>(dyn_strings_.size());
    dyn_strings_.push_back(std::move(raw_cp932));
    return RawFvpValue{
        .tag = static_cast<uint8_t>(ValueTag::kDynStr), .aux0 = 0, .aux1 = 0, .payload = idx};
}

RawFvpValue FvpVm::AllocArray() {
    const auto idx = static_cast<uint32_t>(arrays_.size());
    arrays_.emplace_back();
    return RawFvpValue{
        .tag = static_cast<uint8_t>(ValueTag::kArray), .aux0 = 0, .aux1 = 0, .payload = idx};
}

int32_t FvpVm::ActiveThreadCount() const noexcept {
    int32_t n = 0;
    for (const auto& th : threads_) {
        if (th.active) {
            ++n;
        }
    }
    return n;
}

int32_t FvpVm::ResolveSystemTextSpeedMs() const noexcept {
    // Verified at WhiteEternity_FHD.exe 0x431066..0x431084:
    // TextSpeed(slot, -1) delegates to system_flags[0] (0 = instant, >0 = proportional delay).
    const uint32_t flag0 = global_save_.system_flags[0];
    return flag0 == 0u ? 0 : static_cast<int32_t>(flag0 * 20u);
}

bool FvpVm::IsFastSkipping() const noexcept {
    if (!running_ || in_title_menu_ || ctrl_masked_) {
        return false;
    }
    if (backends_.video != nullptr && backends_.video->MovieState(1) == 0) {
        return false;
    }
    // Verified in BOTH WhiteEternity.hcb (Base: vol=1867) and AstralAirFinale.hcb (FD: vol=1935):
    //   G[239]            = Bool(true) when current line is UNREAD (未読), Null when READ (既読)
    //   G[vol + 16]       = 文本快进模式: 0 = 仅已读, 1 = 全部跳过 (Base G[1883], FD G[1951])
    //   G[vol + 17]       = in-game SKIP active toggle: 1 = ON       (Base G[1884], FD G[1952])
    //   G[1904] / G[1970] = Ctrl键快进模式: Bool(true) = 全部跳过, Null = 仅已读
    const bool is_real_game =
        program_ != nullptr && program_->volatile_global_count >= kVolatileGlobalCount;
    const bool line_unread = is_real_game && IsTruthy(GetGlobal(239));
    const bool skip_all =
        !is_real_game ||
        GetGlobalInt(static_cast<uint16_t>(program_->volatile_global_count + 16u)) == 1;
    const uint16_t ctrl_all_idx =
        (program_ != nullptr && program_->volatile_global_count == 1935u)
            ? static_cast<uint16_t>(1970u)
            : static_cast<uint16_t>((program_ != nullptr ? program_->volatile_global_count : 0u) +
                                    37u);
    const bool ctrl_all = !is_real_game || IsTruthy(GetGlobal(ctrl_all_idx));

    const bool ctrl_held = backends_.input != nullptr &&
                           (backends_.input->InputGetState() & InputBitMask(InputBit::kCtrl)) != 0u;
    if (ctrl_held && (!line_unread || skip_all || ctrl_all)) {
        return true;
    }
    if (program_ != nullptr) {
        const uint32_t skip_idx = program_->volatile_global_count + 17u;
        if (skip_idx < globals_.size() && GetGlobalInt(static_cast<uint16_t>(skip_idx)) == 1 &&
            (!line_unread || skip_all)) {
            return true;
        }
    }
    return false;
}

bool FvpVm::NeedsImmediateTick() const noexcept {
    if (!running_) {
        return false;
    }
    if (IsFastSkipping() || control_pulse_pending_ || pending_save_capture_) {
        return true;
    }
    for (const auto& th : threads_) {
        if (th.active && (!th.yielded || th.wait_ms > 0 || th.waiting_dissolve)) {
            return true;
        }
    }
    return false;
}

RawFvpValue& FvpVm::AccessLocal(Thread& t, int8_t idx) {
    static RawFvpValue dummy_null{};
    if (t.frames.empty()) {
        dummy_null = MakeNull();
        return dummy_null;
    }
    const uint32_t base = t.frames.back().base_sp;
    // Verified from WhiteEternity.hcb 0x58847 -> 0x56fca:
    // L[0..] = locals starting at base; L[-2] = last pushed arg (base - 1), L[-3] = base - 2, ...
    const int64_t slot =
        idx >= 0 ? static_cast<int64_t>(base) + idx : static_cast<int64_t>(base) + idx + 1;
    if (slot < 0) {
        dummy_null = MakeNull();
        return dummy_null;
    }
    const auto uslot = static_cast<size_t>(slot);
    if (uslot >= t.stack.size()) {
        t.stack.resize(uslot + 1, MakeNull());
    }
    return t.stack[uslot];
}

RawFvpValue FvpVm::ArrayGet(RawFvpValue& container, int32_t key) {
    if (static_cast<ValueTag>(container.tag) != ValueTag::kArray ||
        container.payload >= arrays_.size()) {
        return MakeNull();
    }
    const auto& map = arrays_[container.payload].items;
    const auto it = map.find(key);
    return it != map.end() ? it->second : MakeNull();
}

void FvpVm::ArraySet(RawFvpValue& container, int32_t key, RawFvpValue val) {
    if (static_cast<ValueTag>(container.tag) != ValueTag::kArray ||
        container.payload >= arrays_.size()) {
        container = AllocArray();
    }
    arrays_[container.payload].items[key] = val;
}

RawFvpValue FvpVm::EvalAdd(RawFvpValue lhs, RawFvpValue rhs) {
    const auto lt = static_cast<ValueTag>(lhs.tag);
    const auto rt = static_cast<ValueTag>(rhs.tag);
    if (lt == ValueTag::kConstStr || lt == ValueTag::kDynStr || rt == ValueTag::kConstStr ||
        rt == ValueTag::kDynStr) {
        std::string out = ResolveRawString(lhs);
        out += ResolveRawString(rhs);
        return AllocDynString(std::move(out));
    }
    if (lt == ValueTag::kFloat || rt == ValueTag::kFloat) {
        return MakeFloat(AsFloat(lhs) + AsFloat(rhs));
    }
    return MakeInt(AsInt(lhs) + AsInt(rhs));
}

RawFvpValue FvpVm::EvalNumericBinOp(uint8_t op, RawFvpValue lhs, RawFvpValue rhs) {
    const bool is_float = static_cast<ValueTag>(lhs.tag) == ValueTag::kFloat ||
                          static_cast<ValueTag>(rhs.tag) == ValueTag::kFloat;
    if (is_float && op != 0x1e) {
        const float a = AsFloat(lhs);
        const float b = AsFloat(rhs);
        switch (op) {
            case 0x1b:
                return MakeFloat(a - b);
            case 0x1c:
                return MakeFloat(a * b);
            case 0x1d:
                return MakeFloat(b != 0.0f ? a / b : 0.0f);
            default:
                return MakeFloat(0.0f);
        }
    }
    const int32_t a = AsInt(lhs);
    const int32_t b = AsInt(rhs);
    switch (op) {
        case 0x1b:
            return MakeInt(a - b);
        case 0x1c:
            return MakeInt(a * b);
        case 0x1d:
            return MakeInt(b != 0 ? a / b : 0);
        case 0x1e:
            return MakeInt(b != 0 ? a % b : 0);
        default:
            return MakeInt(0);
    }
}

bool FvpVm::EvalEqual(RawFvpValue lhs, RawFvpValue rhs) const {
    const auto lt = static_cast<ValueTag>(lhs.tag);
    const auto rt = static_cast<ValueTag>(rhs.tag);
    if (lt == ValueTag::kNull && rt == ValueTag::kNull) {
        return true;
    }
    if (lt == ValueTag::kNull || rt == ValueTag::kNull) {
        // In FVP, scripts check unset optional args with `pushl L[-x]; push0; eq`.
        // Null equals only Null (NOT Int(0) or Bool(1) — verified in HCB `pushl L[-2]; push0; eq;
        // jz ...; pushi 0; popl L[-2]`)!
        return false;
    }
    if ((lt == ValueTag::kConstStr || lt == ValueTag::kDynStr) &&
        (rt == ValueTag::kConstStr || rt == ValueTag::kDynStr)) {
        return ResolveRawString(lhs) == ResolveRawString(rhs);
    }
    if (lt == ValueTag::kFloat || rt == ValueTag::kFloat) {
        return AsFloat(lhs) == AsFloat(rhs);
    }
    if ((lt == ValueTag::kInt || lt == ValueTag::kBool) &&
        (rt == ValueTag::kInt || rt == ValueTag::kBool)) {
        return AsInt(lhs) == AsInt(rhs);
    }
    return lt == rt && lhs.payload == rhs.payload;
}

int32_t FvpVm::EvalCompare(RawFvpValue lhs, RawFvpValue rhs) const {
    const auto lt = static_cast<ValueTag>(lhs.tag);
    const auto rt = static_cast<ValueTag>(rhs.tag);
    if (lt == ValueTag::kFloat || rt == ValueTag::kFloat) {
        const float a = AsFloat(lhs);
        const float b = AsFloat(rhs);
        return (a > b) ? 1 : ((a < b) ? -1 : 0);
    }
    const int32_t a = AsInt(lhs);
    const int32_t b = AsInt(rhs);
    return (a > b) ? 1 : ((a < b) ? -1 : 0);
}

bool FvpVm::StepFrame(int32_t dt_ms, uint32_t max_insns_per_thread) {
    if (!running_ || exit_requested_ || program_ == nullptr) {
        return false;
    }

    // 1. Run cooperative threads 0..31 (matching WhiteEternity_FHD.exe 0x43f652).
    //    When ExitMode(3) is active, only exit_modal_tid_ runs until ExitMode(4) or thread exit.
    const bool fast_skip_pre = IsFastSkipping();
    load_triggered_ = false;
    if (exit_modal_tid_ >= 0 &&
        (!std::cmp_less(exit_modal_tid_, kMaxThreads) || !threads_[exit_modal_tid_].active)) {
        exit_modal_tid_ = -1;
    }
    bool any_active = false;
    for (uint32_t tid = 0; tid < kMaxThreads; ++tid) {
        if (!threads_[tid].active) {
            continue;
        }
        any_active = true;
        if (exit_modal_tid_ >= 0 && std::cmp_not_equal(tid, exit_modal_tid_)) {
            continue;
        }
        if (!RunThread(tid, dt_ms, max_insns_per_thread, fast_skip_pre)) {
            running_ = false;
            return false;
        }
        if (exit_requested_) {
            running_ = false;
            return false;
        }
        if (load_triggered_) {
            break;
        }
    }

    // 1b. Deferred SaveCreate(3, ...) / SaveWrite(slot) snapshot capture (captured right after
    //     ThreadNext yields at end of the frame, with caller thread's temp = Bool(true) so
    //     Load() resumes after ThreadNext and runs the scene-rebuild callback at 0x0413fe).
    if (pending_save_capture_ && !load_triggered_) {
        const int32_t target_slot = pending_save_write_slot_.value_or(0);
        SlotSaveData snap = CaptureSlotSnapshot(target_slot);
        snap.timestamp_unix = static_cast<uint64_t>(std::time(nullptr));
        snap.title_cp932 = pending_save_title_cp932_;
        snap.comment_cp932 = pending_save_comment_cp932_;
        snap.extra_cp932 = pending_save_extra_cp932_;
        if (pending_save_caller_tid_ < snap.threads.size()) {
            snap.threads[pending_save_caller_tid_].temp = MakeBool(true);
        }
        if (pending_save_write_slot_.has_value()) {
            if (backends_.save != nullptr) {
                std::vector<uint8_t> bytes;
                if (SaveFormat::SerializeSlotSave(snap, bytes) == StatusCode::kOk) {
                    (void)backends_.save->WriteSlotSave(target_slot, bytes);
                }
                (void)FlushGlobalSave();
            }
        } else {
            pending_save_ = std::move(snap);
        }
        pending_save_capture_ = false;
        pending_save_write_slot_.reset();
    }

    const bool fast_skip = fast_skip_pre || IsFastSkipping();

    // 2. Advance countdown/elapsed timers (matching WhiteEternity_FHD.exe 0x436ec0).
    if (!timers_suspended_ && dt_ms > 0) {
        for (auto& [id, ts] : timers_) {
            if (!ts.active) {
                continue;
            }
            if (fast_skip && ts.duration_ms > 0) {
                ts.elapsed_ms = ts.duration_ms;
                ts.active = false;
                continue;
            }
            ts.elapsed_ms += dt_ms;
            if (ts.duration_ms > 0 && ts.elapsed_ms >= ts.duration_ms) {
                ts.elapsed_ms = ts.duration_ms;
                ts.active = false;
            }
        }
    }

    // 2b. Per-line TextSkip click-to-complete (matching WhiteEternity_FHD.exe 0x431084..0x4310ac).
    if (backends_.render != nullptr && backends_.input != nullptr) {
        const uint32_t down = backends_.input->InputGetDown();
        if (down != 0u) {
            constexpr uint32_t kConfirmSkipBits =
                InputBitMask(InputBit::kMouseLeft) | InputBitMask(InputBit::kReturn);
            constexpr uint32_t kCancelSkipBits =
                InputBitMask(InputBit::kMouseRight) | InputBitMask(InputBit::kEscape);
            for (uint32_t slot = 0; slot < kMaxTextBuffers; ++slot) {
                const uint8_t mask = text_skip_masks_[slot];
                if (mask == 0u) {
                    continue;
                }
                const uint32_t trigger = ((mask & 1u) != 0u ? kConfirmSkipBits : 0u) |
                                         ((mask & 2u) != 0u ? kCancelSkipBits : 0u);
                if ((down & trigger) != 0u &&
                    backends_.render->TextTest(static_cast<int32_t>(slot))) {
                    backends_.render->TextSkip(static_cast<int32_t>(slot), true);
                }
            }
        }
    }

    // 3. Advance render animations. Active fast-skip (respecting Ctrl/SKIP read-only rules and
    //    ControlMask) or one-shot ControlPulse negates dt_ms to fast-complete animations.
    int32_t anim_dt = dt_ms;
    if (fast_skip || control_pulse_pending_) {
        anim_dt = (dt_ms > 0) ? -dt_ms : (dt_ms < 0 ? dt_ms : -16);
    }
    control_pulse_pending_ = false;
    if (backends_.render != nullptr) {
        backends_.render->TickAnimations(anim_dt);
    }

    ++stats_.frames_stepped;
    if (!any_active) {
        exit_requested_ = true;
        running_ = false;
    }
    return running_;
}

bool FvpVm::RunThread(uint32_t tid, int32_t dt_ms, uint32_t max_insns, bool fast_skip) {
    Thread& t = threads_[tid];
    if (!t.active) {
        return true;
    }
    if (t.wait_ms > 0) {
        if (fast_skip) {
            t.wait_ms = 0;
        } else {
            t.wait_ms -= dt_ms;
            if (t.wait_ms > 0) {
                return true;
            }
            t.wait_ms = 0;
        }
    }
    if (t.waiting_dissolve) {
        if (fast_skip && backends_.render != nullptr && backends_.render->IsDissolveActive()) {
            backends_.render->DissolveFinish();
        }
        if (backends_.render != nullptr && backends_.render->IsDissolveActive()) {
            return true;
        }
        t.waiting_dissolve = false;
    }

    t.yielded = false;
    uint32_t count = 0;
    while (t.active && !t.yielded && !exit_requested_ && !load_triggered_ && count < max_insns) {
        if (!StepInstruction(tid, t)) {
            return false;
        }
        ++count;
    }
    return true;
}

bool FvpVm::StepInstruction(uint32_t tid, Thread& t) {
    const auto& code = program_->bytecode;
    if (t.pc >= code.size()) {
        last_error_ = "PC out of bytecode bounds";
        return false;
    }

    const uint8_t op = code[t.pc++];
    ++stats_.instructions_executed;

    auto pop = [&]() -> RawFvpValue {
        if (t.stack.empty()) {
            return MakeNull();
        }
        const RawFvpValue v = t.stack.back();
        t.stack.pop_back();
        return v;
    };

    switch (op) {
        case 0x00:  // nop
            return true;

        case 0x01: {  // initstack (u8 args, u8 locals)
            if (t.pc + 2 > code.size()) return false;
            const uint8_t args = code[t.pc++];
            const uint8_t locals = code[t.pc++];
            CallFrame frame;
            if (!t.frames.empty() && t.frames.back().base_sp == UINT32_MAX) {
                // Initialized by preceding call opcode; finalize frame metadata.
                frame = t.frames.back();
                frame.base_sp = static_cast<uint32_t>(t.stack.size());
                frame.arg_count = args;
                frame.local_count = locals;
                t.frames.back() = frame;
            } else {
                // Top-level entry function / thread root function.
                frame.return_pc = UINT32_MAX;
                frame.base_sp = static_cast<uint32_t>(t.stack.size());
                frame.arg_count = args;
                frame.local_count = locals;
                t.frames.push_back(frame);
            }
            t.stack.resize(t.stack.size() + locals, MakeNull());
            return true;
        }

        case 0x02: {  // call (u32 addr)
            if (t.pc + 4 > code.size()) return false;
            const uint32_t target = ReadU32Le(code, t.pc);
            t.pc += 4;
            CallFrame pending;
            pending.return_pc = t.pc;
            pending.base_sp = UINT32_MAX;  // Sentinel finalized by callee's 0x01 initstack
            t.frames.push_back(pending);
            t.pc = target;
            return true;
        }

        case 0x03: {  // syscall (u16 id)
            if (t.pc + 2 > code.size()) return false;
            const uint16_t sid = ReadU16Le(code, t.pc);
            t.pc += 2;
            InvokeSyscall(tid, t, sid);
            return true;
        }

        case 0x04:    // ret
        case 0x05: {  // retv
            if (op == 0x05) {
                t.temp = pop();
            } else {
                t.temp = MakeNull();
            }
            if (t.frames.empty()) {
                t.active = false;
                t.yielded = true;
                return true;
            }
            const CallFrame fr = t.frames.back();
            t.frames.pop_back();
            const uint32_t unwind_sp = (fr.base_sp != UINT32_MAX && fr.base_sp >= fr.arg_count)
                                           ? (fr.base_sp - fr.arg_count)
                                           : 0u;
            if (unwind_sp <= t.stack.size()) {
                t.stack.resize(unwind_sp);
            }
            if (fr.return_pc == UINT32_MAX) {
                t.active = false;
                t.yielded = true;
            } else {
                t.pc = fr.return_pc;
            }
            return true;
        }

        case 0x06: {  // jmp (u32 addr)
            if (t.pc + 4 > code.size()) return false;
            t.pc = ReadU32Le(code, t.pc);
            return true;
        }

        case 0x07: {  // jz (u32 addr)
            if (t.pc + 4 > code.size()) return false;
            const uint32_t target = ReadU32Le(code, t.pc);
            t.pc += 4;
            if (!IsTruthy(pop())) {
                t.pc = target;
            }
            return true;
        }

        case 0x08:  // push0 (Null)
            t.stack.push_back(MakeNull());
            return true;

        case 0x09:  // push1 (Bool true)
            t.stack.push_back(MakeBool(true));
            return true;

        case 0x0a: {  // pushi32
            if (t.pc + 4 > code.size()) return false;
            t.stack.push_back(MakeInt(ReadI32Le(code, t.pc)));
            t.pc += 4;
            return true;
        }

        case 0x0b: {  // pushi16
            if (t.pc + 2 > code.size()) return false;
            t.stack.push_back(MakeInt(static_cast<int32_t>(ReadI16Le(code, t.pc))));
            t.pc += 2;
            return true;
        }

        case 0x0c: {  // pushi8
            if (t.pc + 1 > code.size()) return false;
            t.stack.push_back(MakeInt(static_cast<int32_t>(static_cast<int8_t>(code[t.pc++]))));
            return true;
        }

        case 0x0d: {  // pushf32
            if (t.pc + 4 > code.size()) return false;
            t.stack.push_back(MakeFloat(ReadF32Le(code, t.pc)));
            t.pc += 4;
            return true;
        }

        case 0x0e: {  // pushstr (u8 len, bytes[len])
            if (t.pc + 1 > code.size()) return false;
            const uint8_t slen = code[t.pc++];
            if (t.pc + slen > code.size()) return false;
            const uint32_t str_off = t.pc;
            t.pc += slen;
            t.stack.push_back(MakeConstStr(str_off));
            return true;
        }

        case 0x0f: {  // pushglobal (u16 idx)
            if (t.pc + 2 > code.size()) return false;
            const uint16_t idx = ReadU16Le(code, t.pc);
            t.pc += 2;
            t.stack.push_back(GetGlobal(idx));
            return true;
        }

        case 0x10: {  // pushlocal (i8 idx)
            if (t.pc + 1 > code.size()) return false;
            const auto idx = static_cast<int8_t>(code[t.pc++]);
            t.stack.push_back(AccessLocal(t, idx));
            return true;
        }

        case 0x11: {  // pushglobalarray (u16 idx)
            if (t.pc + 2 > code.size()) return false;
            const uint16_t idx = ReadU16Le(code, t.pc);
            t.pc += 2;
            const int32_t key = AsInt(pop());
            if (idx < globals_.size()) {
                t.stack.push_back(ArrayGet(globals_[idx], key));
            } else {
                t.stack.push_back(MakeNull());
            }
            return true;
        }

        case 0x12: {  // pushlocalarray (i8 idx)
            if (t.pc + 1 > code.size()) return false;
            const auto idx = static_cast<int8_t>(code[t.pc++]);
            const int32_t key = AsInt(pop());
            t.stack.push_back(ArrayGet(AccessLocal(t, idx), key));
            return true;
        }

        case 0x13: {  // pushtop (dup)
            t.stack.push_back(t.stack.empty() ? MakeNull() : t.stack.back());
            return true;
        }

        case 0x14:  // pushtemp
            t.stack.push_back(t.temp);
            return true;

        case 0x15: {  // popglobal (u16 idx)
            if (t.pc + 2 > code.size()) return false;
            const uint16_t idx = ReadU16Le(code, t.pc);
            t.pc += 2;
            SetGlobal(idx, pop());
            return true;
        }

        case 0x16: {  // poplocal (i8 idx)
            if (t.pc + 1 > code.size()) return false;
            const auto idx = static_cast<int8_t>(code[t.pc++]);
            AccessLocal(t, idx) = pop();
            return true;
        }

        case 0x17: {  // popglobalarray (u16 idx): push key, push val -> pop val, pop key
            if (t.pc + 2 > code.size()) return false;
            const uint16_t idx = ReadU16Le(code, t.pc);
            t.pc += 2;
            const RawFvpValue val = pop();
            const int32_t key = AsInt(pop());
            if (idx < globals_.size()) {
                ArraySet(globals_[idx], key, val);
            }
            return true;
        }

        case 0x18: {  // poplocalarray (i8 idx): push key, push val -> pop val, pop key
            if (t.pc + 1 > code.size()) return false;
            const auto idx = static_cast<int8_t>(code[t.pc++]);
            const RawFvpValue val = pop();
            const int32_t key = AsInt(pop());
            ArraySet(AccessLocal(t, idx), key, val);
            return true;
        }

        case 0x19: {  // neg
            const RawFvpValue v = pop();
            if (static_cast<ValueTag>(v.tag) == ValueTag::kFloat) {
                t.stack.push_back(MakeFloat(-AsFloat(v)));
            } else {
                t.stack.push_back(MakeInt(-AsInt(v)));
            }
            return true;
        }

        case 0x1a: {  // add (numeric or string concat)
            const RawFvpValue rhs = pop();
            const RawFvpValue lhs = pop();
            t.stack.push_back(EvalAdd(lhs, rhs));
            return true;
        }

        case 0x1b:    // sub
        case 0x1c:    // mul
        case 0x1d:    // div
        case 0x1e: {  // mod
            const RawFvpValue rhs = pop();
            const RawFvpValue lhs = pop();
            t.stack.push_back(EvalNumericBinOp(op, lhs, rhs));
            return true;
        }

        case 0x1f: {  // BITTEST(val, bit_idx): ((val >> bit_idx) & 1) != 0 — NOT bitwise AND!
            const int32_t bit_idx = AsInt(pop());
            const auto val = static_cast<uint32_t>(AsInt(pop()));
            const bool set = (bit_idx >= 0 && bit_idx < 32) &&
                             (((val >> static_cast<uint32_t>(bit_idx)) & 1u) != 0u);
            t.stack.push_back(MakeBool(set));
            return true;
        }

        case 0x20: {  // logand
            const RawFvpValue rhs = pop();
            const RawFvpValue lhs = pop();
            t.stack.push_back(MakeBool(IsTruthy(lhs) && IsTruthy(rhs)));
            return true;
        }

        case 0x21: {  // logor
            const RawFvpValue rhs = pop();
            const RawFvpValue lhs = pop();
            t.stack.push_back(MakeBool(IsTruthy(lhs) || IsTruthy(rhs)));
            return true;
        }

        case 0x22: {  // eq
            const RawFvpValue rhs = pop();
            const RawFvpValue lhs = pop();
            t.stack.push_back(MakeBool(EvalEqual(lhs, rhs)));
            return true;
        }

        case 0x23: {  // neq
            const RawFvpValue rhs = pop();
            const RawFvpValue lhs = pop();
            t.stack.push_back(MakeBool(!EvalEqual(lhs, rhs)));
            return true;
        }

        case 0x24: {  // gt
            const RawFvpValue rhs = pop();
            const RawFvpValue lhs = pop();
            t.stack.push_back(MakeBool(EvalCompare(lhs, rhs) > 0));
            return true;
        }

        case 0x25: {  // ge
            const RawFvpValue rhs = pop();
            const RawFvpValue lhs = pop();
            t.stack.push_back(MakeBool(EvalCompare(lhs, rhs) >= 0));
            return true;
        }

        case 0x26: {  // lt
            const RawFvpValue rhs = pop();
            const RawFvpValue lhs = pop();
            t.stack.push_back(MakeBool(EvalCompare(lhs, rhs) < 0));
            return true;
        }

        case 0x27: {  // le
            const RawFvpValue rhs = pop();
            const RawFvpValue lhs = pop();
            t.stack.push_back(MakeBool(EvalCompare(lhs, rhs) <= 0));
            return true;
        }

        default:
            ++stats_.unknown_opcodes;
            last_error_ = "Unknown HCB opcode";
            return false;
    }
}

SlotSaveData FvpVm::CaptureSlotSnapshot(int32_t slot_id) const {
    SlotSaveData snap;
    snap.slot_id = slot_id;
    const uint32_t vcnt = program_ != nullptr ? program_->volatile_global_count : 0u;
    snap.volatile_globals.resize(vcnt);
    for (uint32_t i = 0; i < vcnt && i < globals_.size(); ++i) {
        snap.volatile_globals[i] = globals_[i];
    }
    snap.dyn_strings = dyn_strings_;
    snap.arrays.resize(arrays_.size());
    for (size_t i = 0; i < arrays_.size(); ++i) {
        snap.arrays[i].entries.reserve(arrays_[i].items.size());
        for (const auto& [k, v] : arrays_[i].items) {
            snap.arrays[i].entries.push_back(SavedArrayEntry{.key = k, .value = v});
        }
    }
    if (backends_.render != nullptr) {
        const uint32_t thumb_w = global_save_.save_thumb_width > 0
                                     ? static_cast<uint32_t>(global_save_.save_thumb_width)
                                     : 160u;
        const uint32_t thumb_h = global_save_.save_thumb_height > 0
                                     ? static_cast<uint32_t>(global_save_.save_thumb_height)
                                     : 90u;
        snap.thumbnail = backends_.render->CaptureThumbnail(thumb_w, thumb_h);
        snap.scene_blob = backends_.render->SerializeSceneState();
    }
    if (backends_.audio != nullptr) {
        snap.audio_blob = backends_.audio->SerializeAudioState();
    }
    snap.threads.resize(kMaxThreads);
    for (uint32_t i = 0; i < kMaxThreads; ++i) {
        const Thread& src = threads_[i];
        SavedThreadState& dst = snap.threads[i];
        dst.active = src.active;
        dst.pc = src.pc;
        dst.wait_ms = src.wait_ms;
        dst.waiting_dissolve = src.waiting_dissolve;
        dst.temp = src.temp;
        dst.stack = src.stack;
        dst.frames.reserve(src.frames.size());
        for (const CallFrame& fr : src.frames) {
            dst.frames.push_back(SavedCallFrame{.return_pc = fr.return_pc,
                                                .base_sp = fr.base_sp,
                                                .arg_count = fr.arg_count,
                                                .local_count = fr.local_count});
        }
    }
    return snap;
}

StatusCode FvpVm::RestoreSlotSnapshot(const SlotSaveData& snap) {
    if (program_ == nullptr) {
        return StatusCode::kInvalidArgument;
    }
    const uint32_t vcnt = program_->volatile_global_count;
    for (uint32_t i = 0; i < vcnt && i < snap.volatile_globals.size() && i < globals_.size(); ++i) {
        globals_[i] = snap.volatile_globals[i];
    }
    dyn_strings_ = snap.dyn_strings;
    arrays_.clear();
    arrays_.resize(snap.arrays.size());
    for (size_t i = 0; i < snap.arrays.size(); ++i) {
        arrays_[i].items.reserve(snap.arrays[i].entries.size());
        for (const SavedArrayEntry& e : snap.arrays[i].entries) {
            arrays_[i].items[e.key] = e.value;
        }
    }
    for (uint32_t i = 0; i < kMaxThreads; ++i) {
        threads_[i] = Thread{};
        if (i < snap.threads.size()) {
            const SavedThreadState& src = snap.threads[i];
            Thread& dst = threads_[i];
            dst.active = src.active;
            dst.pc = src.pc;
            dst.wait_ms = src.wait_ms;
            dst.waiting_dissolve = src.waiting_dissolve;
            // Per WhiteEternity_FHD.exe 0x43f11c: restored active threads resume with
            // temp = Bool(true) so post-ThreadNext checks trigger scene rebuild.
            dst.temp = src.active ? MakeBool(true) : src.temp;
            dst.stack = src.stack;
            for (const SavedCallFrame& fr : src.frames) {
                dst.frames.push_back(CallFrame{.return_pc = fr.return_pc,
                                               .base_sp = fr.base_sp,
                                               .arg_count = fr.arg_count,
                                               .local_count = fr.local_count});
            }
        }
    }
    exit_modal_tid_ = -1;
    close_requested_ = false;
    if (backends_.render != nullptr && !snap.scene_blob.empty()) {
        (void)backends_.render->RestoreSceneState(snap.scene_blob);
    }
    if (backends_.audio != nullptr && !snap.audio_blob.empty()) {
        (void)backends_.audio->RestoreAudioState(snap.audio_blob);
    }
    return StatusCode::kOk;
}

}  // namespace we::vm
