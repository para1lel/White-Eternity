#include "we/vm/save_format.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <filesystem>

namespace we::vm {
namespace {

constexpr uint8_t kSlotMagic[4] = {'W', 'E', 'S', '1'};
constexpr uint32_t kSlotVersion = 1;

uint16_t ReadU16(std::span<const uint8_t> b, size_t off) noexcept {
    return static_cast<uint16_t>(static_cast<uint32_t>(b[off]) |
                                 (static_cast<uint32_t>(b[off + 1]) << 8u));
}

uint32_t ReadU32(std::span<const uint8_t> b, size_t off) noexcept {
    return static_cast<uint32_t>(b[off]) | (static_cast<uint32_t>(b[off + 1]) << 8u) |
           (static_cast<uint32_t>(b[off + 2]) << 16u) | (static_cast<uint32_t>(b[off + 3]) << 24u);
}

uint64_t ReadU64(std::span<const uint8_t> b, size_t off) noexcept {
    return static_cast<uint64_t>(ReadU32(b, off)) |
           (static_cast<uint64_t>(ReadU32(b, off + 4)) << 32u);
}

void AppendU16(std::vector<uint8_t>& out, uint16_t v) {
    const uint32_t u = v;
    out.push_back(static_cast<uint8_t>(u & 0xFFu));
    out.push_back(static_cast<uint8_t>((u >> 8u) & 0xFFu));
}

void AppendU32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24u) & 0xFFu));
}

void AppendU64(std::vector<uint8_t>& out, uint64_t v) {
    AppendU32(out, static_cast<uint32_t>(v & 0xFFFFFFFFu));
    AppendU32(out, static_cast<uint32_t>((v >> 32u) & 0xFFFFFFFFu));
}

void AppendRawValue(std::vector<uint8_t>& out, const RawFvpValue& v) {
    out.push_back(v.tag);
    out.push_back(v.aux0);
    AppendU16(out, v.aux1);
    AppendU32(out, v.payload);
}

RawFvpValue ReadRawValue(std::span<const uint8_t> b, size_t off) noexcept {
    RawFvpValue v;
    v.tag = b[off];
    v.aux0 = b[off + 1];
    v.aux1 = ReadU16(b, off + 2);
    v.payload = ReadU32(b, off + 4);
    return v;
}

void AppendString(std::vector<uint8_t>& out, const std::string& s) {
    AppendU32(out, static_cast<uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

bool ReadString(std::span<const uint8_t> b, size_t& pos, std::string& out) {
    if (pos + 4 > b.size()) {
        return false;
    }
    const uint32_t len = ReadU32(b, pos);
    pos += 4;
    if (pos + len > b.size()) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(b.data() + pos), len);
    pos += len;
    return true;
}

}  // namespace

GlobalSaveData::GlobalSaveData(uint16_t nv_global_count)
    : non_volatile_globals(nv_global_count),
      read_bitset(kReadBitsetBytes, 0),
      font_name_cp932("\x83\x81\x83\x43\x83\x8a\x83\x49") {}  // "メイリオ"

bool GlobalSaveData::IsTextRead(uint32_t hcb_offset) const noexcept {
    if (hcb_offset >= kReadBitsetMaxOffset || read_bitset.size() < kReadBitsetBytes) {
        return false;
    }
    const uint32_t byte_val = read_bitset[hcb_offset >> 3u];
    return ((byte_val >> (hcb_offset & 7u)) & 1u) != 0;
}

bool GlobalSaveData::MarkTextRead(uint32_t hcb_offset) noexcept {
    if (hcb_offset >= kReadBitsetMaxOffset) {
        return false;
    }
    if (read_bitset.size() < kReadBitsetBytes) {
        read_bitset.resize(kReadBitsetBytes, 0);
    }
    const auto mask = static_cast<uint8_t>(1u << (hcb_offset & 7u));
    uint8_t& byte = read_bitset[hcb_offset >> 3u];
    const bool was_unread = (byte & mask) == 0;
    byte |= mask;
    return was_unread;
}

StatusCode SaveFormat::ParseGlobalSave(std::span<const uint8_t> bytes, uint16_t expected_nv_globals,
                                       GlobalSaveData& out) {
    // Verified layout against WhiteEternity_FHD.exe (0x439370..0x4395b4) & save.bin (1,065,347 B):
    //   N*8 bytes: non-volatile globals
    //   1+1+4+4+1+1+4+4 = 20 bytes: window & thumbnail header
    //   0x100000 bytes: read-text bitset
    //   256 bytes: 64 * uint32 system flags
    //   4 bytes: font_param
    //   2 bytes: font_name_len (incl NUL) + font_name_len bytes
    const size_t fixed_min = static_cast<size_t>(expected_nv_globals) * 8u + 20u +
                             kReadBitsetBytes + (kSystemFlagsCount * 4u) + 4u + 2u;
    if (bytes.size() < fixed_min) {
        return StatusCode::kCorruptFormat;
    }

    GlobalSaveData gs;
    size_t pos = 0;

    gs.non_volatile_globals.resize(expected_nv_globals);
    for (uint16_t i = 0; i < expected_nv_globals; ++i) {
        gs.non_volatile_globals[i] = ReadRawValue(bytes, pos);
        pos += 8;
    }

    gs.fullscreen_flag = bytes[pos++];
    gs.window_pos_valid = bytes[pos++];
    gs.window_x = static_cast<int32_t>(ReadU32(bytes, pos));
    pos += 4;
    gs.window_y = static_cast<int32_t>(ReadU32(bytes, pos));
    pos += 4;
    gs.window_mode = bytes[pos++];
    gs.window_flag_81 = bytes[pos++];
    gs.save_thumb_width = static_cast<int32_t>(ReadU32(bytes, pos));
    pos += 4;
    gs.save_thumb_height = static_cast<int32_t>(ReadU32(bytes, pos));
    pos += 4;

    gs.read_bitset.assign(bytes.begin() + static_cast<std::ptrdiff_t>(pos),
                          bytes.begin() + static_cast<std::ptrdiff_t>(pos + kReadBitsetBytes));
    pos += kReadBitsetBytes;

    for (uint32_t i = 0; i < kSystemFlagsCount; ++i) {
        gs.system_flags[i] = ReadU32(bytes, pos);
        pos += 4;
    }

    gs.font_param = static_cast<int32_t>(ReadU32(bytes, pos));
    pos += 4;

    const uint16_t font_len = ReadU16(bytes, pos);
    pos += 2;
    if (pos + font_len > bytes.size()) {
        return StatusCode::kCorruptFormat;
    }
    if (font_len > 0) {
        const size_t chars = bytes[pos + font_len - 1] == 0 ? font_len - 1 : font_len;
        gs.font_name_cp932.assign(reinterpret_cast<const char*>(bytes.data() + pos), chars);
    } else {
        gs.font_name_cp932.clear();
    }

    out = std::move(gs);
    return StatusCode::kOk;
}

StatusCode SaveFormat::SerializeGlobalSave(const GlobalSaveData& data, std::vector<uint8_t>& out) {
    const size_t font_wire_len = data.font_name_cp932.size() + 1u;
    if (font_wire_len > 0xFFFFu) {
        return StatusCode::kInvalidArgument;
    }

    const size_t total = data.non_volatile_globals.size() * 8u + 20u + kReadBitsetBytes +
                         (kSystemFlagsCount * 4u) + 4u + 2u + font_wire_len;
    out.clear();
    out.reserve(total);

    for (const RawFvpValue& v : data.non_volatile_globals) {
        AppendRawValue(out, v);
    }

    out.push_back(data.fullscreen_flag);
    out.push_back(data.window_pos_valid);
    AppendU32(out, static_cast<uint32_t>(data.window_x));
    AppendU32(out, static_cast<uint32_t>(data.window_y));
    out.push_back(data.window_mode);
    out.push_back(data.window_flag_81);
    AppendU32(out, static_cast<uint32_t>(data.save_thumb_width));
    AppendU32(out, static_cast<uint32_t>(data.save_thumb_height));

    if (data.read_bitset.size() >= kReadBitsetBytes) {
        out.insert(out.end(), data.read_bitset.begin(),
                   data.read_bitset.begin() + static_cast<std::ptrdiff_t>(kReadBitsetBytes));
    } else {
        out.insert(out.end(), data.read_bitset.begin(), data.read_bitset.end());
        out.insert(out.end(), kReadBitsetBytes - data.read_bitset.size(), 0);
    }

    for (uint32_t flag : data.system_flags) {
        AppendU32(out, flag);
    }
    AppendU32(out, static_cast<uint32_t>(data.font_param));

    AppendU16(out, static_cast<uint16_t>(font_wire_len));
    out.insert(out.end(), data.font_name_cp932.begin(), data.font_name_cp932.end());
    out.push_back(0);
    return StatusCode::kOk;
}

StatusCode SaveFormat::SerializeSlotSave(const SlotSaveData& data, std::vector<uint8_t>& out) {
    out.clear();
    out.insert(out.end(), std::begin(kSlotMagic), std::end(kSlotMagic));
    AppendU32(out, kSlotVersion);
    AppendU32(out, static_cast<uint32_t>(data.slot_id));
    AppendU64(out, data.timestamp_unix);
    AppendString(out, data.caption_utf8);
    AppendString(out, data.location_utf8);
    AppendString(out, data.title_cp932);
    AppendString(out, data.comment_cp932);
    AppendString(out, data.extra_cp932);

    AppendU32(out, data.thumbnail.width);
    AppendU32(out, data.thumbnail.height);
    AppendU32(out, static_cast<uint32_t>(data.thumbnail.rgba.size()));
    out.insert(out.end(), data.thumbnail.rgba.begin(), data.thumbnail.rgba.end());

    AppendU32(out, static_cast<uint32_t>(data.volatile_globals.size()));
    for (const RawFvpValue& v : data.volatile_globals) {
        AppendRawValue(out, v);
    }

    AppendU32(out, static_cast<uint32_t>(data.dyn_strings.size()));
    for (const std::string& s : data.dyn_strings) {
        AppendString(out, s);
    }

    AppendU32(out, static_cast<uint32_t>(data.threads.size()));
    for (const SavedThreadState& th : data.threads) {
        out.push_back(th.active ? 1 : 0);
        out.push_back(th.waiting_dissolve ? 1 : 0);
        AppendU16(out, 0);
        AppendU32(out, th.pc);
        AppendU32(out, static_cast<uint32_t>(th.wait_ms));
        AppendRawValue(out, th.temp);

        AppendU32(out, static_cast<uint32_t>(th.stack.size()));
        for (const RawFvpValue& v : th.stack) {
            AppendRawValue(out, v);
        }
        AppendU32(out, static_cast<uint32_t>(th.frames.size()));
        for (const SavedCallFrame& fr : th.frames) {
            AppendU32(out, fr.return_pc);
            AppendU32(out, fr.base_sp);
            out.push_back(fr.arg_count);
            out.push_back(fr.local_count);
            AppendU16(out, 0);
        }
    }

    AppendU32(out, static_cast<uint32_t>(data.arrays.size()));
    for (const SavedArray& arr : data.arrays) {
        AppendU32(out, static_cast<uint32_t>(arr.entries.size()));
        for (const SavedArrayEntry& e : arr.entries) {
            AppendU32(out, static_cast<uint32_t>(e.key));
            AppendRawValue(out, e.value);
        }
    }

    AppendU32(out, static_cast<uint32_t>(data.scene_blob.size()));
    out.insert(out.end(), data.scene_blob.begin(), data.scene_blob.end());

    if (!data.audio_blob.empty()) {
        AppendU32(out, static_cast<uint32_t>(data.audio_blob.size()));
        out.insert(out.end(), data.audio_blob.begin(), data.audio_blob.end());
    }
    return StatusCode::kOk;
}

StatusCode SaveFormat::ParseSlotSave(std::span<const uint8_t> bytes, SlotSaveData& out) {
    if (bytes.size() < 20 || std::memcmp(bytes.data(), kSlotMagic, 4) != 0) {
        return StatusCode::kCorruptFormat;
    }
    size_t pos = 4;
    if (ReadU32(bytes, pos) != kSlotVersion) {
        return StatusCode::kUnsupported;
    }
    pos += 4;

    SlotSaveData s;
    s.slot_id = static_cast<int32_t>(ReadU32(bytes, pos));
    pos += 4;
    s.timestamp_unix = ReadU64(bytes, pos);
    pos += 8;
    if (!ReadString(bytes, pos, s.caption_utf8) || !ReadString(bytes, pos, s.location_utf8) ||
        !ReadString(bytes, pos, s.title_cp932) || !ReadString(bytes, pos, s.comment_cp932) ||
        !ReadString(bytes, pos, s.extra_cp932)) {
        return StatusCode::kCorruptFormat;
    }

    if (pos + 12 > bytes.size()) {
        return StatusCode::kCorruptFormat;
    }
    s.thumbnail.width = ReadU32(bytes, pos);
    pos += 4;
    s.thumbnail.height = ReadU32(bytes, pos);
    pos += 4;
    const uint32_t rgba_len = ReadU32(bytes, pos);
    pos += 4;
    if (pos + rgba_len > bytes.size()) {
        return StatusCode::kCorruptFormat;
    }
    s.thumbnail.rgba.assign(bytes.begin() + static_cast<std::ptrdiff_t>(pos),
                            bytes.begin() + static_cast<std::ptrdiff_t>(pos + rgba_len));
    pos += rgba_len;

    if (pos + 4 > bytes.size()) {
        return StatusCode::kCorruptFormat;
    }
    const uint32_t gcnt = ReadU32(bytes, pos);
    pos += 4;
    if (pos + static_cast<size_t>(gcnt) * 8u > bytes.size()) {
        return StatusCode::kCorruptFormat;
    }
    s.volatile_globals.resize(gcnt);
    for (uint32_t i = 0; i < gcnt; ++i) {
        s.volatile_globals[i] = ReadRawValue(bytes, pos);
        pos += 8;
    }

    if (pos + 4 > bytes.size()) {
        return StatusCode::kCorruptFormat;
    }
    const uint32_t scnt = ReadU32(bytes, pos);
    pos += 4;
    s.dyn_strings.resize(scnt);
    for (uint32_t i = 0; i < scnt; ++i) {
        if (!ReadString(bytes, pos, s.dyn_strings[i])) {
            return StatusCode::kCorruptFormat;
        }
    }

    if (pos + 4 > bytes.size()) {
        return StatusCode::kCorruptFormat;
    }
    const uint32_t tcnt = ReadU32(bytes, pos);
    pos += 4;
    if (tcnt > kMaxThreads) {
        return StatusCode::kCorruptFormat;
    }
    s.threads.resize(tcnt);
    for (uint32_t i = 0; i < tcnt; ++i) {
        if (pos + 24 > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        SavedThreadState& th = s.threads[i];
        th.active = bytes[pos] != 0;
        th.waiting_dissolve = bytes[pos + 1] != 0;
        pos += 4;
        th.pc = ReadU32(bytes, pos);
        pos += 4;
        th.wait_ms = static_cast<int32_t>(ReadU32(bytes, pos));
        pos += 4;
        th.temp = ReadRawValue(bytes, pos);
        pos += 8;

        const uint32_t st_len = ReadU32(bytes, pos);
        pos += 4;
        if (pos + static_cast<size_t>(st_len) * 8u > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        th.stack.resize(st_len);
        for (uint32_t k = 0; k < st_len; ++k) {
            th.stack[k] = ReadRawValue(bytes, pos);
            pos += 8;
        }

        if (pos + 4 > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        const uint32_t fr_len = ReadU32(bytes, pos);
        pos += 4;
        if (pos + static_cast<size_t>(fr_len) * 12u > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        th.frames.resize(fr_len);
        for (uint32_t k = 0; k < fr_len; ++k) {
            th.frames[k].return_pc = ReadU32(bytes, pos);
            th.frames[k].base_sp = ReadU32(bytes, pos + 4);
            th.frames[k].arg_count = bytes[pos + 8];
            th.frames[k].local_count = bytes[pos + 9];
            pos += 12;
        }
    }

    if (pos + 4 > bytes.size()) {
        return StatusCode::kCorruptFormat;
    }
    const uint32_t acnt = ReadU32(bytes, pos);
    pos += 4;
    s.arrays.resize(acnt);
    for (uint32_t i = 0; i < acnt; ++i) {
        if (pos + 4 > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        const uint32_t ecnt = ReadU32(bytes, pos);
        pos += 4;
        if (pos + static_cast<size_t>(ecnt) * 12u > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        s.arrays[i].entries.resize(ecnt);
        for (uint32_t k = 0; k < ecnt; ++k) {
            s.arrays[i].entries[k].key = static_cast<int32_t>(ReadU32(bytes, pos));
            pos += 4;
            s.arrays[i].entries[k].value = ReadRawValue(bytes, pos);
            pos += 8;
        }
    }

    if (pos < bytes.size()) {
        if (pos + 4 > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        const uint32_t scene_len = ReadU32(bytes, pos);
        pos += 4;
        if (pos + scene_len > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        s.scene_blob.assign(bytes.begin() + static_cast<std::ptrdiff_t>(pos),
                            bytes.begin() + static_cast<std::ptrdiff_t>(pos + scene_len));
        pos += scene_len;
    }

    if (pos < bytes.size()) {
        if (pos + 4 > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        const uint32_t audio_len = ReadU32(bytes, pos);
        pos += 4;
        if (pos + audio_len > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        s.audio_blob.assign(bytes.begin() + static_cast<std::ptrdiff_t>(pos),
                            bytes.begin() + static_cast<std::ptrdiff_t>(pos + audio_len));
        pos += audio_len;
    }

    out = std::move(s);
    return StatusCode::kOk;
}

StatusCode SaveFormat::WriteFileAtomic(const std::string& path, std::span<const uint8_t> bytes) {
    std::error_code ec;
    const std::filesystem::path target(path);
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
        if (ec) {
            return StatusCode::kIoError;
        }
    }

    const std::string tmp_path = path + ".tmp";
    const int fd = ::open(tmp_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        return StatusCode::kIoError;
    }

    size_t written = 0;
    while (written < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.data() + written, bytes.size() - written);
        if (n <= 0) {
            ::close(fd);
            ::unlink(tmp_path.c_str());
            return StatusCode::kIoError;
        }
        written += static_cast<size_t>(n);
    }

    if (::fsync(fd) != 0) {
        ::close(fd);
        ::unlink(tmp_path.c_str());
        return StatusCode::kIoError;
    }
    ::close(fd);

    if (::rename(tmp_path.c_str(), path.c_str()) != 0) {
        ::unlink(tmp_path.c_str());
        return StatusCode::kIoError;
    }
    return StatusCode::kOk;
}

StatusCode SaveFormat::ReadFileAll(const std::string& path, std::vector<uint8_t>& out) {
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        return StatusCode::kNotFound;
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0 || st.st_size < 0) {
        ::close(fd);
        return StatusCode::kIoError;
    }
    out.resize(static_cast<size_t>(st.st_size));
    size_t got = 0;
    while (got < out.size()) {
        const ssize_t n = ::read(fd, out.data() + got, out.size() - got);
        if (n <= 0) {
            ::close(fd);
            return StatusCode::kIoError;
        }
        got += static_cast<size_t>(n);
    }
    ::close(fd);
    return StatusCode::kOk;
}

FileSaveBackend::FileSaveBackend(std::string saves_dir) : saves_dir_(std::move(saves_dir)) {}

std::string FileSaveBackend::GlobalSavePath() const {
    return saves_dir_ + "/save.bin";
}

std::string FileSaveBackend::SlotSavePath(int32_t slot_id) const {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "/s%03d.bin", slot_id);
    return saves_dir_ + buf;
}

StatusCode FileSaveBackend::ReadGlobalSave(std::vector<uint8_t>& out_bytes) const {
    return SaveFormat::ReadFileAll(GlobalSavePath(), out_bytes);
}

StatusCode FileSaveBackend::WriteGlobalSave(std::span<const uint8_t> bytes) {
    return SaveFormat::WriteFileAtomic(GlobalSavePath(), bytes);
}

StatusCode FileSaveBackend::ReadSlotSave(int32_t slot_id, std::vector<uint8_t>& out_bytes) const {
    return SaveFormat::ReadFileAll(SlotSavePath(slot_id), out_bytes);
}

StatusCode FileSaveBackend::WriteSlotSave(int32_t slot_id, std::span<const uint8_t> bytes) {
    return SaveFormat::WriteFileAtomic(SlotSavePath(slot_id), bytes);
}

bool FileSaveBackend::SlotExists(int32_t slot_id) const {
    std::error_code ec;
    return std::filesystem::exists(SlotSavePath(slot_id), ec);
}

StatusCode FileSaveBackend::DeleteSlotSave(int32_t slot_id) {
    std::error_code ec;
    std::filesystem::remove(SlotSavePath(slot_id), ec);
    return ec ? StatusCode::kIoError : StatusCode::kOk;
}

}  // namespace we::vm
