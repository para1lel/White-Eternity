#include "we/wepk.h"

#include <sys/mman.h>
#include <unistd.h>
#include <xxhash.h>

#include <algorithm>
#include <cstring>

#include "we/vfs.h"

namespace we {

namespace {

bool IsCp932LeadByte(uint8_t b) noexcept {
    return (b >= 0x81U && b <= 0x9FU) || (b >= 0xE0U && b <= 0xFCU);
}

bool IsCp932TrailByte(uint8_t b) noexcept {
    return (b >= 0x40U && b <= 0x7EU) || (b >= 0x80U && b <= 0xFCU);
}

}  // namespace

bool ValidateWepkHeader(const WepkHeader& header, size_t total_size) noexcept {
    if (total_size < sizeof(WepkHeader)) {
        return false;
    }
    if (std::memcmp(header.magic, kWepkMagic, sizeof(kWepkMagic)) != 0) {
        return false;
    }
    if (header.version != kWepkVersion) {
        return false;
    }
    if (header.index_offset != sizeof(WepkHeader)) {
        return false;
    }

    const uint64_t index_bytes = static_cast<uint64_t>(header.entry_count) * sizeof(WepkEntry);
    const uint64_t index_end = header.index_offset + index_bytes;
    if (index_end < header.index_offset || index_end > total_size) {
        return false;
    }
    if (header.names_offset < index_end || header.names_offset > total_size) {
        return false;
    }
    const uint64_t names_end = header.names_offset + header.names_size;
    if (names_end < header.names_offset || names_end > total_size) {
        return false;
    }
    if (header.data_offset < names_end || header.data_offset > total_size) {
        return false;
    }
    return true;
}

uint64_t WepkHash64(const void* data, size_t len) noexcept {
    return XXH3_64bits(data, len);
}

std::string Cp932CaseFold(std::string_view raw_cp932) {
    std::string out;
    out.reserve(raw_cp932.size());
    size_t i = 0;
    while (i < raw_cp932.size()) {
        const auto ch = static_cast<uint8_t>(raw_cp932[i]);
        if (IsCp932LeadByte(ch) && (i + 1) < raw_cp932.size() &&
            IsCp932TrailByte(static_cast<uint8_t>(raw_cp932[i + 1]))) {
            out.push_back(raw_cp932[i]);
            out.push_back(raw_cp932[i + 1]);
            i += 2;
            continue;
        }
        if (ch >= 'A' && ch <= 'Z') {
            out.push_back(static_cast<char>(ch + ('a' - 'A')));
        } else if (ch == '\\') {
            out.push_back('/');
        } else {
            out.push_back(static_cast<char>(ch));
        }
        ++i;
    }
    return out;
}

WepkArchive::~WepkArchive() {
    Unmount();
}

WepkArchive::WepkArchive(WepkArchive&& other) noexcept
    : mmap_raw_(other.mmap_raw_),
      mmap_len_(other.mmap_len_),
      base_(other.base_),
      size_(other.size_),
      header_(other.header_),
      entries_(other.entries_),
      names_(other.names_) {
    other.mmap_raw_ = nullptr;
    other.mmap_len_ = 0;
    other.base_ = nullptr;
    other.size_ = 0;
    other.header_ = {};
    other.entries_ = nullptr;
    other.names_ = nullptr;
}

WepkArchive& WepkArchive::operator=(WepkArchive&& other) noexcept {
    if (this != &other) {
        Unmount();
        mmap_raw_ = other.mmap_raw_;
        mmap_len_ = other.mmap_len_;
        base_ = other.base_;
        size_ = other.size_;
        header_ = other.header_;
        entries_ = other.entries_;
        names_ = other.names_;
        other.mmap_raw_ = nullptr;
        other.mmap_len_ = 0;
        other.base_ = nullptr;
        other.size_ = 0;
        other.header_ = {};
        other.entries_ = nullptr;
        other.names_ = nullptr;
    }
    return *this;
}

void WepkArchive::Unmount() noexcept {
    if (mmap_raw_ != nullptr && mmap_len_ > 0) {
        munmap(mmap_raw_, mmap_len_);
    }
    mmap_raw_ = nullptr;
    mmap_len_ = 0;
    base_ = nullptr;
    size_ = 0;
    header_ = {};
    entries_ = nullptr;
    names_ = nullptr;
}

StatusCode WepkArchive::MountMemory(std::span<const uint8_t> data) noexcept {
    Unmount();
    if (data.size() < sizeof(WepkHeader)) {
        return StatusCode::kCorruptFormat;
    }

    WepkHeader hdr{};
    std::memcpy(&hdr, data.data(), sizeof(WepkHeader));
    if (!ValidateWepkHeader(hdr, data.size())) {
        return StatusCode::kCorruptFormat;
    }

    base_ = data.data();
    size_ = data.size();
    header_ = hdr;
    entries_ = reinterpret_cast<const WepkEntry*>(base_ + header_.index_offset);
    names_ = reinterpret_cast<const char*>(base_ + header_.names_offset);
    return StatusCode::kOk;
}

StatusCode WepkArchive::MountFromFd(int fd, uint64_t start_offset, uint64_t length,
                                    bool take_ownership) noexcept {
    Unmount();
    if (fd < 0 || length < sizeof(WepkHeader)) {
        if (take_ownership && fd >= 0) {
            close(fd);
        }
        return StatusCode::kInvalidArgument;
    }

    const long page_size_raw = sysconf(_SC_PAGESIZE);
    const auto page_size = static_cast<uint64_t>(page_size_raw > 0 ? page_size_raw : 4096L);
    const uint64_t aligned_offset = start_offset & ~(page_size - 1U);
    const uint64_t delta = start_offset - aligned_offset;
    const uint64_t map_len = length + delta;

    void* mapped = mmap(nullptr, static_cast<size_t>(map_len), PROT_READ, MAP_PRIVATE, fd,
                        static_cast<off_t>(aligned_offset));

    if (take_ownership) {
        close(fd);
    }

    if (mapped == MAP_FAILED) {
        return StatusCode::kIoError;
    }

    const auto* pak_base = static_cast<const uint8_t*>(mapped) + delta;
    const StatusCode status = MountMemory({pak_base, static_cast<size_t>(length)});
    if (status != StatusCode::kOk) {
        munmap(mapped, static_cast<size_t>(map_len));
        return status;
    }

    mmap_raw_ = mapped;
    mmap_len_ = static_cast<size_t>(map_len);
    return StatusCode::kOk;
}

std::optional<AssetView> WepkArchive::FindByHashAndKey(
    uint64_t name_hash64, std::string_view canonical_key) const noexcept {
    if (base_ == nullptr || header_.entry_count == 0) {
        return std::nullopt;
    }

    const WepkEntry* begin = entries_;
    const WepkEntry* end = entries_ + header_.entry_count;
    const WepkEntry* it = std::lower_bound(
        begin, end, name_hash64,
        [](const WepkEntry& entry, uint64_t hash) noexcept { return entry.name_hash64 < hash; });

    for (; it != end && it->name_hash64 == name_hash64; ++it) {
        const uint64_t name_end =
            static_cast<uint64_t>(it->name_offset) + static_cast<uint64_t>(it->name_len);
        if (name_end > header_.names_size) {
            continue;
        }
        const std::string_view entry_name(names_ + it->name_offset, it->name_len);
        if (entry_name != canonical_key) {
            continue;
        }

        const uint64_t payload_end = it->data_offset + static_cast<uint64_t>(it->data_size);
        if (it->data_offset < header_.data_offset || payload_end < it->data_offset ||
            payload_end > size_) {
            return std::nullopt;
        }

        return AssetView{
            .entry = *it,
            .payload = std::span<const uint8_t>(base_ + it->data_offset, it->data_size),
        };
    }

    return std::nullopt;
}

std::optional<std::span<const uint8_t>> WepkArchive::ExtractMultiFrameSlice(
    const AssetView& asset, uint16_t frame_index) noexcept {
    if (asset.entry.codec != WepkCodec::kWebPMultiFrame) {
        return std::nullopt;
    }
    if (frame_index >= asset.entry.frame_count) {
        return std::nullopt;
    }

    const size_t table_bytes =
        static_cast<size_t>(asset.entry.frame_count) * sizeof(WepkFrameSlice);
    if (asset.payload.size() < table_bytes) {
        return std::nullopt;
    }

    WepkFrameSlice slice{};
    std::memcpy(&slice,
                asset.payload.data() + static_cast<size_t>(frame_index) * sizeof(WepkFrameSlice),
                sizeof(WepkFrameSlice));

    const uint64_t end =
        static_cast<uint64_t>(slice.rel_offset) + static_cast<uint64_t>(slice.byte_size);
    if (slice.rel_offset < table_bytes || end > asset.payload.size()) {
        return std::nullopt;
    }

    return asset.payload.subspan(slice.rel_offset, slice.byte_size);
}

}  // namespace we
