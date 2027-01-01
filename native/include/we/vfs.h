#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "we/types.h"
#include "we/wepk.h"

namespace we {

using Hash64Fn = uint64_t (*)(const void* data, size_t len);

// Folds only ASCII A-Z -> a-z while preserving CP932 (Shift-JIS) 2-byte lead/trail pairs.
[[nodiscard]] std::string Cp932CaseFold(std::string_view raw_cp932);

struct AssetView {
    WepkEntry entry{};
    std::span<const uint8_t> payload;
};

class WepkArchive {
   public:
    WepkArchive() = default;
    ~WepkArchive();

    WepkArchive(const WepkArchive&) = delete;
    WepkArchive& operator=(const WepkArchive&) = delete;
    WepkArchive(WepkArchive&& other) noexcept;
    WepkArchive& operator=(WepkArchive&& other) noexcept;

    // Mounts a read-only memory buffer (caller keeps buffer alive for lifetime of archive).
    [[nodiscard]] StatusCode MountMemory(std::span<const uint8_t> data) noexcept;

    // Mounts a subrange of an open file descriptor via page-aligned mmap (4 KiB / 16 KiB safe).
    // Takes ownership of fd if take_ownership is true.
    [[nodiscard]] StatusCode MountFromFd(int fd, uint64_t start_offset, uint64_t length,
                                         bool take_ownership = true) noexcept;

    void Unmount() noexcept;

    [[nodiscard]] bool IsMounted() const noexcept { return base_ != nullptr; }
    [[nodiscard]] const WepkHeader& Header() const noexcept { return header_; }
    [[nodiscard]] uint32_t EntryCount() const noexcept { return header_.entry_count; }

    // O(log N) binary search using caller-supplied precomputed name_hash64 + canonical key check.
    [[nodiscard]] std::optional<AssetView> FindByHashAndKey(
        uint64_t name_hash64, std::string_view canonical_key) const noexcept;

    // Extracts frame slice from a kWebPMultiFrame entry.
    [[nodiscard]] static std::optional<std::span<const uint8_t>> ExtractMultiFrameSlice(
        const AssetView& asset, uint16_t frame_index) noexcept;

   private:
    void* mmap_raw_ = nullptr;
    size_t mmap_len_ = 0;
    const uint8_t* base_ = nullptr;
    size_t size_ = 0;
    WepkHeader header_{};
    const WepkEntry* entries_ = nullptr;
    const char* names_ = nullptr;
};

class LayeredVfs {
   public:
    LayeredVfs() noexcept : hash_fn_(&WepkHash64) {}
    explicit LayeredVfs(Hash64Fn hash_fn) noexcept : hash_fn_(hash_fn) {}

    // Lower priority number wins (0 = external override, 1 = patch.pak, 2 = companion base paks).
    void AddArchive(uint8_t priority, std::shared_ptr<WepkArchive> archive);

    [[nodiscard]] std::optional<AssetView> Open(std::string_view raw_cp932_key) const;

   private:
    struct MountPoint {
        uint8_t priority = 2;
        std::shared_ptr<WepkArchive> archive;
    };

    Hash64Fn hash_fn_ = nullptr;
    std::vector<MountPoint> mounts_;
};

}  // namespace we
