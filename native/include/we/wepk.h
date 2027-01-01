#pragma once

#include <cstddef>
#include <cstdint>

namespace we {

inline constexpr char kWepkMagic[4] = {'W', 'E', 'P', 'K'};
inline constexpr uint16_t kWepkVersion = 1;
inline constexpr uint64_t kWepkHeaderSize = 64;

enum class WepkCodec : uint8_t {
    kRaw = 0,
    kWebP = 1,
    kWebPMultiFrame = 2,
    kZstdR8 = 3,
    kOggOpus = 4,
    kMp4 = 5,
};

// All fields Little-Endian, naturally aligned (zero implicit padding).
struct alignas(16) WepkHeader {
    char magic[4];             // [0x00] "WEPK"
    uint16_t version;          // [0x04] 1
    uint16_t domain_id;        // [0x06] 1=GRAPH, 2=BGM, 3=VOICE, 4=SE, 5=PATCH
    uint32_t entry_count;      // [0x08] Number of entries in sorted index
    uint32_t flags;            // [0x0C] Reserved header flags (0)
    uint64_t index_offset;     // [0x10] Always 64
    uint64_t names_offset;     // [0x18] Byte offset of canonical raw-CP932 name pool
    uint64_t names_size;       // [0x20] Byte length of name pool
    uint64_t data_offset;      // [0x28] Start of payload region (64-byte aligned)
    uint8_t content_hash[16];  // [0x30] Truncated SHA-256 of build inputs
};

static_assert(sizeof(WepkHeader) == 64, "WepkHeader must be exactly 64 bytes");
static_assert(offsetof(WepkHeader, version) == 4);
static_assert(offsetof(WepkHeader, domain_id) == 6);
static_assert(offsetof(WepkHeader, entry_count) == 8);
static_assert(offsetof(WepkHeader, flags) == 12);
static_assert(offsetof(WepkHeader, index_offset) == 16);
static_assert(offsetof(WepkHeader, names_offset) == 24);
static_assert(offsetof(WepkHeader, names_size) == 32);
static_assert(offsetof(WepkHeader, data_offset) == 40);
static_assert(offsetof(WepkHeader, content_hash) == 48);

// Sorted ascending by (name_hash64, canonical_name) for O(log N) binary search.
// Canonical key: lowercase ASCII prefix + "/" + raw CP932 entry name (ASCII folded).
struct WepkEntry {
    uint64_t name_hash64;  // XXH3_64bits(canonical_key)
    uint64_t data_offset;  // Offset from start of .pak (16-byte aligned)
    uint32_t data_size;    // Payload byte length
    uint32_t name_offset;  // Offset into names pool
    uint16_t name_len;     // Byte length of canonical key
    WepkCodec codec;       // Payload codec
    uint8_t nvsg_type;     // 0..4 for images; 0 for audio/other
    uint16_t width;        // Frame width (images)
    uint16_t height;       // Frame height (images)
    uint16_t offset_x;     // NVSG draw X offset (unsigned 0..2207)
    uint16_t offset_y;     // NVSG draw Y offset (unsigned 0..1690)
    uint16_t frame_count;  // 1 for single frame; 2..50 for NVSG type=2
    uint16_t flags;        // Bit 0: has_alpha, Bit 1: lossless, Bit 2: loop_default
};

static_assert(sizeof(WepkEntry) == 40, "WepkEntry must be exactly 40 bytes");
static_assert(offsetof(WepkEntry, name_hash64) == 0);
static_assert(offsetof(WepkEntry, data_offset) == 8);
static_assert(offsetof(WepkEntry, data_size) == 16);
static_assert(offsetof(WepkEntry, name_offset) == 20);
static_assert(offsetof(WepkEntry, name_len) == 24);
static_assert(offsetof(WepkEntry, codec) == 26);
static_assert(offsetof(WepkEntry, nvsg_type) == 27);
static_assert(offsetof(WepkEntry, width) == 28);
static_assert(offsetof(WepkEntry, height) == 30);
static_assert(offsetof(WepkEntry, offset_x) == 32);
static_assert(offsetof(WepkEntry, offset_y) == 34);
static_assert(offsetof(WepkEntry, frame_count) == 36);
static_assert(offsetof(WepkEntry, flags) == 38);

// Payload header when codec == WepkCodec::kWebPMultiFrame.
struct WepkFrameSlice {
    uint32_t rel_offset;  // Byte offset relative to entry data_offset
    uint32_t byte_size;   // Size of this frame's WebP bitstream
};

static_assert(sizeof(WepkFrameSlice) == 8, "WepkFrameSlice must be exactly 8 bytes");

[[nodiscard]] bool ValidateWepkHeader(const WepkHeader& header, size_t total_size) noexcept;

// Computes canonical WEPK entry hash using XXH3_64bits (matches tools/packer).
[[nodiscard]] uint64_t WepkHash64(const void* data, size_t len) noexcept;

}  // namespace we
