#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "we/subsystems.h"
#include "we/types.h"

namespace we::vm {

// Tagged 8-byte VM value layout matching WhiteEternity_FHD.exe & save.bin exactly.
enum class ValueTag : uint8_t {
    kNull = 0,
    kBool = 1,
    kInt = 2,
    kFloat = 3,
    kConstStr = 4,  // u32 = byte offset inside HCB bytecode
    kDynStr = 5,    // u32 = index into dynamic string pool
    kArray = 6,     // u32 = index into array pool
};

struct RawFvpValue {
    uint8_t tag = 0;
    uint8_t aux0 = 0;
    uint16_t aux1 = 0;
    uint32_t payload = 0;
};
static_assert(sizeof(RawFvpValue) == 8, "RawFvpValue must be exactly 8 bytes");

inline constexpr uint32_t kReadBitsetBytes =
    0x100000;  // 1,048,576 bytes (8,388,608 HCB offset bits)
inline constexpr uint32_t kReadBitsetMaxOffset = kReadBitsetBytes * 8;
inline constexpr uint32_t kSystemFlagsCount = 64;

// Exact trailing size after the non-volatile globals prefix (N * 8 bytes):
//   20 (window+thumb) + 1,048,576 (read bitset) + 256 (64 flags) + 4 (font_param) + 2 (len) + 9
//   ("メイリオ\0") = 1,048,867 bytes.
// Base WhiteEternity.hcb (nv=2060) -> 1,065,347 B; FD AstralAirFinale.hcb (nv=2813) -> 1,071,371 B.
[[nodiscard]] constexpr size_t ExpectedGlobalSaveBytes(uint16_t nv_global_count,
                                                       size_t font_name_bytes = 8) noexcept {
    return static_cast<size_t>(nv_global_count) * 8u + 20u + kReadBitsetBytes +
           (kSystemFlagsCount * 4u) + 4u + 2u + (font_name_bytes + 1u);
}

// Byte-exact representation of FVP global save.bin (dynamic nv_globals count from active .hcb).
struct GlobalSaveData {
    std::vector<RawFvpValue> non_volatile_globals;  // N entries (Base: 2060, FD: 2813)
    uint8_t fullscreen_flag = 0;
    uint8_t window_pos_valid = 0;
    int32_t window_x = 0;
    int32_t window_y = 0;
    uint8_t window_mode = 0;
    uint8_t window_flag_81 = 0;
    int32_t save_thumb_width = 160;
    int32_t save_thumb_height = 90;
    std::vector<uint8_t> read_bitset;  // Always kReadBitsetBytes (1 MiB)
    std::array<uint32_t, kSystemFlagsCount> system_flags{};
    int32_t font_param = 40;
    std::string font_name_cp932;  // e.g. "\x83\x81\x83\x43\x83\x8a\x83\x49" ("メイリオ")

    explicit GlobalSaveData(uint16_t nv_global_count = kNonVolatileGlobalCount);

    [[nodiscard]] bool IsTextRead(uint32_t hcb_offset) const noexcept;
    // Returns true if previously unread (matching TextPrint return semantics).
    bool MarkTextRead(uint32_t hcb_offset) noexcept;
};

struct SavedCallFrame {
    uint32_t return_pc = 0;
    uint32_t base_sp = 0;
    uint8_t arg_count = 0;
    uint8_t local_count = 0;
};

struct SavedThreadState {
    bool active = false;
    uint32_t pc = 0;
    int32_t wait_ms = 0;
    bool waiting_dissolve = false;
    RawFvpValue temp{};
    std::vector<RawFvpValue> stack;
    std::vector<SavedCallFrame> frames;
};

struct SavedArrayEntry {
    int32_t key = 0;
    RawFvpValue value{};
};

struct SavedArray {
    std::vector<SavedArrayEntry> entries;
};

struct SlotSaveData {
    int32_t slot_id = 0;
    uint64_t timestamp_unix = 0;
    std::string caption_utf8;
    std::string location_utf8;
    std::string title_cp932;    // SaveCreate(0, str) -> SaveData(4, slot)
    std::string comment_cp932;  // SaveCreate(1, str) -> SaveData(5, slot)
    std::string extra_cp932;    // SaveCreate(2, str) -> SaveData(6, slot)
    SaveThumbnail thumbnail;
    std::vector<RawFvpValue> volatile_globals;  // G[0..1866]
    std::vector<std::string> dyn_strings;       // Raw CP932 dynamic strings
    std::vector<SavedThreadState> threads;
    std::vector<SavedArray> arrays;   // Dynamic FVP associative arrays (ValueTag::kArray)
    std::vector<uint8_t> scene_blob;  // Serialized IRenderBackend scene snapshot (exe 0x43f2a7)
    std::vector<uint8_t> audio_blob;  // Optional serialized IAudioBackend snapshot (v1.0.3+, b/c)
};

class SaveFormat {
   public:
    [[nodiscard]] static StatusCode ParseGlobalSave(std::span<const uint8_t> bytes,
                                                    uint16_t expected_nv_globals,
                                                    GlobalSaveData& out);
    [[nodiscard]] static StatusCode SerializeGlobalSave(const GlobalSaveData& data,
                                                        std::vector<uint8_t>& out);

    [[nodiscard]] static StatusCode ParseSlotSave(std::span<const uint8_t> bytes,
                                                  SlotSaveData& out);
    [[nodiscard]] static StatusCode SerializeSlotSave(const SlotSaveData& data,
                                                      std::vector<uint8_t>& out);

    // Atomic POSIX file write: write <path>.tmp -> fsync -> rename to <path>.
    [[nodiscard]] static StatusCode WriteFileAtomic(const std::string& path,
                                                    std::span<const uint8_t> bytes);
    [[nodiscard]] static StatusCode ReadFileAll(const std::string& path, std::vector<uint8_t>& out);
};

// Concrete POSIX filesystem implementation of ISaveBackend (used on Android internal filesDir &
// host).
class FileSaveBackend final : public ISaveBackend {
   public:
    explicit FileSaveBackend(std::string saves_dir);

    [[nodiscard]] StatusCode ReadGlobalSave(std::vector<uint8_t>& out_bytes) const override;
    [[nodiscard]] StatusCode WriteGlobalSave(std::span<const uint8_t> bytes) override;
    [[nodiscard]] StatusCode ReadSlotSave(int32_t slot_id,
                                          std::vector<uint8_t>& out_bytes) const override;
    [[nodiscard]] StatusCode WriteSlotSave(int32_t slot_id,
                                           std::span<const uint8_t> bytes) override;
    [[nodiscard]] bool SlotExists(int32_t slot_id) const override;
    [[nodiscard]] StatusCode DeleteSlotSave(int32_t slot_id) override;

    [[nodiscard]] std::string GlobalSavePath() const;
    [[nodiscard]] std::string SlotSavePath(int32_t slot_id) const;

   private:
    std::string saves_dir_;
};

}  // namespace we::vm
