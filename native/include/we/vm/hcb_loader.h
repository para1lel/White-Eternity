#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "we/types.h"

namespace we::vm {

struct HcbSyscallDef {
    uint16_t id = 0;
    uint8_t arg_count = 0;
    std::string name;
};

struct HcbProgram {
    uint32_t sys_offset = 0;
    uint32_t entry_point = 0;
    uint16_t volatile_global_count = 0;      // 1867 for WhiteEternity.hcb (G[0..1866])
    uint16_t non_volatile_global_count = 0;  // 2060 for WhiteEternity.hcb (G[1867..3926])
    uint16_t game_mode = 0;                  // 14 = 1920x1080 FHD
    uint32_t width = kVirtualWidth;
    uint32_t height = kVirtualHeight;
    std::string title_cp932;
    std::vector<HcbSyscallDef> syscalls;
    std::vector<uint8_t>
        bytecode;  // Full file bytes [0 .. sys_offset) for exact PC/ConstStr offsets

    [[nodiscard]] uint32_t TotalGlobalCount() const noexcept {
        return static_cast<uint32_t>(volatile_global_count) +
               static_cast<uint32_t>(non_volatile_global_count);
    }

    // Returns NUL-terminated CP932 string slice stored inside a 0x0e pushstr literal at byte
    // offset.
    [[nodiscard]] std::string_view ReadConstString(uint32_t byte_offset) const noexcept;
};

class HcbLoader {
   public:
    [[nodiscard]] static StatusCode Parse(std::span<const uint8_t> bytes, HcbProgram& out);
    [[nodiscard]] static StatusCode LoadFromFile(const std::string& path, HcbProgram& out);

    // Maps FVP game_mode ID to virtual resolution (mode 14 -> 1920x1080).
    static void ResolveGameMode(uint16_t game_mode, uint32_t& out_w, uint32_t& out_h) noexcept;
};

}  // namespace we::vm
