#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "we/subsystems.h"

namespace we {

// Crash-safe POSIX filesystem implementation of ISaveBackend.
// Stores global save at <saves_dir>/save.bin and per-slot saves at <saves_dir>/s%03d.bin
// using atomic tmp + fsync + rename writes so MIUI/HyperOS background kills never corrupt saves.
class AndroidSaveBackend final : public ISaveBackend {
   public:
    explicit AndroidSaveBackend(std::string saves_dir);
    ~AndroidSaveBackend() override = default;

    [[nodiscard]] const std::string& SavesDir() const noexcept { return saves_dir_; }

    [[nodiscard]] StatusCode ReadGlobalSave(std::vector<uint8_t>& out_bytes) const override;
    [[nodiscard]] StatusCode WriteGlobalSave(std::span<const uint8_t> bytes) override;

    [[nodiscard]] StatusCode ReadSlotSave(int32_t slot_id,
                                          std::vector<uint8_t>& out_bytes) const override;
    [[nodiscard]] StatusCode WriteSlotSave(int32_t slot_id,
                                           std::span<const uint8_t> bytes) override;
    [[nodiscard]] bool SlotExists(int32_t slot_id) const override;
    [[nodiscard]] StatusCode DeleteSlotSave(int32_t slot_id) override;

   private:
    [[nodiscard]] std::string GlobalPath() const;
    [[nodiscard]] std::string SlotPath(int32_t slot_id) const;
    [[nodiscard]] static StatusCode ReadFile(const std::string& path,
                                             std::vector<uint8_t>& out_bytes) noexcept;
    [[nodiscard]] static StatusCode WriteFileAtomic(const std::string& path,
                                                    std::span<const uint8_t> bytes) noexcept;

    std::string saves_dir_;
};

}  // namespace we
