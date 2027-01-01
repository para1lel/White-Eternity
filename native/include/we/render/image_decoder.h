#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "we/vfs.h"

namespace we {

enum class PixelFormat : uint8_t {
    kRgba8 = 0,  // 4 bytes per pixel (R, G, B, A), straight alpha
    kR8 = 1,     // 1 byte per pixel (L8 dissolve mask or 0/1 gaiji mask)
};

struct DecodedImage {
    uint32_t width = 0;
    uint32_t height = 0;
    uint16_t offset_x = 0;
    uint16_t offset_y = 0;
    uint8_t nvsg_type = 0;
    uint16_t frame_count = 1;
    uint16_t frame_index = 0;
    PixelFormat format = PixelFormat::kRgba8;
    std::vector<uint8_t> pixels;

    [[nodiscard]] size_t ByteSize() const noexcept { return pixels.size(); }
    [[nodiscard]] bool Empty() const noexcept {
        return width == 0 || height == 0 || pixels.empty();
    }
};

// Decodes a single image (or a single frame of a kWebPMultiFrame asset) from a WEPK AssetView.
// Supports kWebP, kWebPMultiFrame (decoding only frame_index), kZstdR8 (types 3 & 4), and kRaw.
[[nodiscard]] std::optional<DecodedImage> DecodeAssetImage(const AssetView& asset,
                                                           uint16_t frame_index = 0);

// Bounded LRU cache for decoded CPU images keyed by (canonical_cp932_key, frame_index).
class ImageLruCache {
   public:
    explicit ImageLruCache(size_t max_bytes = 256ULL * 1024 * 1024) noexcept
        : max_bytes_(max_bytes) {}

    [[nodiscard]] std::shared_ptr<const DecodedImage> GetOrDecode(const LayeredVfs& vfs,
                                                                  std::string_view raw_cp932_key,
                                                                  uint16_t frame_index = 0);

    [[nodiscard]] std::shared_ptr<const DecodedImage> Find(std::string_view canonical_key,
                                                           uint16_t frame_index = 0);

    void Put(std::string canonical_key, uint16_t frame_index,
             std::shared_ptr<const DecodedImage> image);

    void TrimToBytes(size_t target_bytes) noexcept;
    void Clear() noexcept;

    [[nodiscard]] size_t CurrentBytes() const noexcept { return current_bytes_; }
    [[nodiscard]] size_t MaxBytes() const noexcept { return max_bytes_; }
    [[nodiscard]] size_t EntryCount() const noexcept { return map_.size(); }
    [[nodiscard]] uint64_t HitCount() const noexcept { return hits_; }
    [[nodiscard]] uint64_t MissCount() const noexcept { return misses_; }

   private:
    struct CacheKey {
        std::string canonical_key;
        uint16_t frame_index = 0;

        bool operator==(const CacheKey& other) const noexcept {
            return frame_index == other.frame_index && canonical_key == other.canonical_key;
        }
    };

    struct CacheKeyHash {
        size_t operator()(const CacheKey& k) const noexcept;
    };

    struct CacheNode {
        CacheKey key;
        std::shared_ptr<const DecodedImage> image;
        size_t bytes = 0;
    };

    size_t max_bytes_ = 0;
    size_t current_bytes_ = 0;
    uint64_t hits_ = 0;
    uint64_t misses_ = 0;
    std::list<CacheNode> lru_;
    std::unordered_map<CacheKey, std::list<CacheNode>::iterator, CacheKeyHash> map_;
};

}  // namespace we
