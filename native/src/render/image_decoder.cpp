#include "we/render/image_decoder.h"

#include <webp/decode.h>
#include <zstd.h>

#include <algorithm>
#include <cstring>
#include <functional>

namespace we {

namespace {

bool DecodeWebpToRgba(std::span<const uint8_t> webp_bytes, DecodedImage& out) {
    if (webp_bytes.empty()) {
        return false;
    }
    int w = 0;
    int h = 0;
    if (WebPGetInfo(webp_bytes.data(), webp_bytes.size(), &w, &h) == 0 || w <= 0 || h <= 0) {
        return false;
    }
    const size_t expected_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4U;
    out.pixels.resize(expected_bytes);
    uint8_t* decoded = WebPDecodeRGBAInto(webp_bytes.data(), webp_bytes.size(), out.pixels.data(),
                                          out.pixels.size(), w * 4);
    if (decoded == nullptr) {
        out.pixels.clear();
        return false;
    }
    out.width = static_cast<uint32_t>(w);
    out.height = static_cast<uint32_t>(h);
    out.format = PixelFormat::kRgba8;
    return true;
}

}  // namespace

std::optional<DecodedImage> DecodeAssetImage(const AssetView& asset, uint16_t frame_index) {
    const WepkEntry& e = asset.entry;
    if (e.width == 0 || e.height == 0 || asset.payload.empty()) {
        return std::nullopt;
    }

    DecodedImage img;
    img.width = e.width;
    img.height = e.height;
    img.offset_x = e.offset_x;
    img.offset_y = e.offset_y;
    img.nvsg_type = e.nvsg_type;
    img.frame_count = e.frame_count > 0 ? e.frame_count : 1;
    img.frame_index = frame_index;

    switch (e.codec) {
        case WepkCodec::kWebP: {
            if (!DecodeWebpToRgba(asset.payload, img)) {
                return std::nullopt;
            }
            return img;
        }
        case WepkCodec::kWebPMultiFrame: {
            const uint16_t clamped = frame_index < img.frame_count
                                         ? frame_index
                                         : static_cast<uint16_t>(img.frame_count - 1);
            img.frame_index = clamped;
            auto slice = WepkArchive::ExtractMultiFrameSlice(asset, clamped);
            if (!slice.has_value()) {
                return std::nullopt;
            }
            if (!DecodeWebpToRgba(*slice, img)) {
                return std::nullopt;
            }
            return img;
        }
        case WepkCodec::kZstdR8: {
            const size_t raw_bytes = static_cast<size_t>(e.width) * static_cast<size_t>(e.height);
            img.pixels.resize(raw_bytes);
            const size_t res = ZSTD_decompress(img.pixels.data(), img.pixels.size(),
                                               asset.payload.data(), asset.payload.size());
            if (ZSTD_isError(res) != 0 || res != raw_bytes) {
                return std::nullopt;
            }
            img.format = PixelFormat::kR8;
            return img;
        }
        case WepkCodec::kRaw: {
            const size_t px_count = static_cast<size_t>(e.width) * static_cast<size_t>(e.height);
            if (e.nvsg_type == static_cast<uint8_t>(NvsgType::kGrayscaleMask8) ||
                e.nvsg_type == static_cast<uint8_t>(NvsgType::kBinaryGaijiMask)) {
                if (asset.payload.size() < px_count) {
                    return std::nullopt;
                }
                img.format = PixelFormat::kR8;
                img.pixels.assign(asset.payload.begin(),
                                  asset.payload.begin() + static_cast<ptrdiff_t>(px_count));
                return img;
            }
            if (e.nvsg_type == static_cast<uint8_t>(NvsgType::kBgr24)) {
                if (asset.payload.size() < px_count * 3U) {
                    return std::nullopt;
                }
                img.format = PixelFormat::kRgba8;
                img.pixels.resize(px_count * 4U);
                for (size_t i = 0; i < px_count; ++i) {
                    img.pixels[i * 4U + 0U] = asset.payload[i * 3U + 2U];
                    img.pixels[i * 4U + 1U] = asset.payload[i * 3U + 1U];
                    img.pixels[i * 4U + 2U] = asset.payload[i * 3U + 0U];
                    img.pixels[i * 4U + 3U] = 255;
                }
                return img;
            }
            if (asset.payload.size() < px_count * 4U) {
                return std::nullopt;
            }
            img.format = PixelFormat::kRgba8;
            img.pixels.resize(px_count * 4U);
            for (size_t i = 0; i < px_count; ++i) {
                img.pixels[i * 4U + 0U] = asset.payload[i * 4U + 2U];
                img.pixels[i * 4U + 1U] = asset.payload[i * 4U + 1U];
                img.pixels[i * 4U + 2U] = asset.payload[i * 4U + 0U];
                img.pixels[i * 4U + 3U] = asset.payload[i * 4U + 3U];
            }
            return img;
        }
        default:
            return std::nullopt;
    }
}

size_t ImageLruCache::CacheKeyHash::operator()(const CacheKey& k) const noexcept {
    const size_t h1 = std::hash<std::string>{}(k.canonical_key);
    const size_t h2 = std::hash<uint16_t>{}(k.frame_index);
    return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6U) + (h1 >> 2U));
}

std::shared_ptr<const DecodedImage> ImageLruCache::Find(std::string_view canonical_key,
                                                        uint16_t frame_index) {
    const CacheKey key{.canonical_key = std::string(canonical_key), .frame_index = frame_index};
    auto it = map_.find(key);
    if (it == map_.end()) {
        return nullptr;
    }
    ++hits_;
    lru_.splice(lru_.begin(), lru_, it->second);
    return it->second->image;
}

void ImageLruCache::Put(std::string canonical_key, uint16_t frame_index,
                        std::shared_ptr<const DecodedImage> image) {
    if (!image) {
        return;
    }
    const size_t bytes = image->ByteSize();
    CacheKey key{.canonical_key = std::move(canonical_key), .frame_index = frame_index};

    auto existing = map_.find(key);
    if (existing != map_.end()) {
        current_bytes_ -= existing->second->bytes;
        lru_.erase(existing->second);
        map_.erase(existing);
    }

    if (max_bytes_ > 0 && bytes > max_bytes_) {
        // Image larger than entire budget: do not evict everything permanently.
        return;
    }

    if (max_bytes_ > 0 && current_bytes_ + bytes > max_bytes_) {
        TrimToBytes(max_bytes_ - bytes);
    }

    lru_.push_front(CacheNode{.key = std::move(key), .image = std::move(image), .bytes = bytes});
    map_.emplace(lru_.front().key, lru_.begin());
    current_bytes_ += bytes;
}

std::shared_ptr<const DecodedImage> ImageLruCache::GetOrDecode(const LayeredVfs& vfs,
                                                               std::string_view raw_cp932_key,
                                                               uint16_t frame_index) {
    std::string canonical = Cp932CaseFold(raw_cp932_key);
    if (auto cached = Find(canonical, frame_index)) {
        return cached;
    }
    ++misses_;
    auto asset = vfs.Open(raw_cp932_key);
    if (!asset.has_value()) {
        return nullptr;
    }
    auto decoded = DecodeAssetImage(*asset, frame_index);
    if (!decoded.has_value()) {
        return nullptr;
    }
    auto ptr = std::make_shared<DecodedImage>(std::move(*decoded));
    Put(std::move(canonical), frame_index, ptr);
    return ptr;
}

void ImageLruCache::TrimToBytes(size_t target_bytes) noexcept {
    while (current_bytes_ > target_bytes && !lru_.empty()) {
        const auto& back = lru_.back();
        current_bytes_ -= back.bytes;
        map_.erase(back.key);
        lru_.pop_back();
    }
}

void ImageLruCache::Clear() noexcept {
    map_.clear();
    lru_.clear();
    current_bytes_ = 0;
}

}  // namespace we
