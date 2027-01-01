#include "we/vm/hcb_loader.h"

#include <cstring>
#include <fstream>

namespace we::vm {
namespace {

uint16_t ReadU16Le(std::span<const uint8_t> buf, size_t off) noexcept {
    return static_cast<uint16_t>(static_cast<uint32_t>(buf[off]) |
                                 (static_cast<uint32_t>(buf[off + 1]) << 8u));
}

uint32_t ReadU32Le(std::span<const uint8_t> buf, size_t off) noexcept {
    return static_cast<uint32_t>(buf[off]) | (static_cast<uint32_t>(buf[off + 1]) << 8u) |
           (static_cast<uint32_t>(buf[off + 2]) << 16u) |
           (static_cast<uint32_t>(buf[off + 3]) << 24u);
}

}  // namespace

std::string_view HcbProgram::ReadConstString(uint32_t byte_offset) const noexcept {
    if (byte_offset >= bytecode.size()) {
        return {};
    }
    const auto* start = reinterpret_cast<const char*>(bytecode.data() + byte_offset);
    const size_t max_len = bytecode.size() - byte_offset;
    const void* nul = std::memchr(start, '\0', max_len);
    const size_t len =
        nul != nullptr ? static_cast<size_t>(static_cast<const char*>(nul) - start) : max_len;
    return {start, len};
}

void HcbLoader::ResolveGameMode(uint16_t game_mode, uint32_t& out_w, uint32_t& out_h) noexcept {
    switch (game_mode) {
        case 0:
            out_w = 640;
            out_h = 480;
            break;
        case 1:
            out_w = 800;
            out_h = 600;
            break;
        case 2:
            out_w = 1024;
            out_h = 768;
            break;
        case 3:
            out_w = 1280;
            out_h = 960;
            break;
        case 4:
            out_w = 1600;
            out_h = 1200;
            break;
        case 5:
            out_w = 640;
            out_h = 400;
            break;
        case 6:
            out_w = 800;
            out_h = 500;
            break;
        case 7:
            out_w = 1024;
            out_h = 640;
            break;
        case 8:
            out_w = 1280;
            out_h = 800;
            break;
        case 10:
            out_w = 1280;
            out_h = 720;
            break;
        case 14:
        default:
            out_w = kVirtualWidth;
            out_h = kVirtualHeight;
            break;
    }
}

StatusCode HcbLoader::Parse(std::span<const uint8_t> bytes, HcbProgram& out) {
    if (bytes.size() < 16) {
        return StatusCode::kCorruptFormat;
    }
    const uint32_t sys_off = ReadU32Le(bytes, 0);
    if (sys_off < 4 || sys_off + 13 > bytes.size()) {
        return StatusCode::kCorruptFormat;
    }

    HcbProgram prog;
    prog.sys_offset = sys_off;
    size_t pos = sys_off;

    prog.entry_point = ReadU32Le(bytes, pos);
    pos += 4;
    // Verified against WhiteEternity_FHD.exe (0x43939b..0x4393c9) & save.bin (1,065,347 B):
    // sys_off+4 = volatile globals (1867), sys_off+6 = non-volatile globals (2060).
    prog.volatile_global_count = ReadU16Le(bytes, pos);
    pos += 2;
    prog.non_volatile_global_count = ReadU16Le(bytes, pos);
    pos += 2;
    prog.game_mode = ReadU16Le(bytes, pos);
    pos += 2;
    ResolveGameMode(prog.game_mode, prog.width, prog.height);

    if (pos >= bytes.size()) {
        return StatusCode::kCorruptFormat;
    }
    const uint8_t title_len = bytes[pos++];
    if (title_len == 0 || pos + title_len > bytes.size()) {
        return StatusCode::kCorruptFormat;
    }
    const size_t title_chars = bytes[pos + title_len - 1] == 0 ? title_len - 1 : title_len;
    prog.title_cp932.assign(reinterpret_cast<const char*>(bytes.data() + pos), title_chars);
    pos += title_len;

    if (pos + 2 > bytes.size()) {
        return StatusCode::kCorruptFormat;
    }
    const uint16_t sc_count = ReadU16Le(bytes, pos);
    pos += 2;

    prog.syscalls.reserve(sc_count);
    for (uint16_t i = 0; i < sc_count; ++i) {
        if (pos + 2 > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        const uint8_t argc = bytes[pos++];
        const uint8_t slen = bytes[pos++];
        if (slen == 0 || pos + slen > bytes.size()) {
            return StatusCode::kCorruptFormat;
        }
        const size_t nchars = bytes[pos + slen - 1] == 0 ? slen - 1 : slen;
        HcbSyscallDef def;
        def.id = i;
        def.arg_count = argc;
        def.name.assign(reinterpret_cast<const char*>(bytes.data() + pos), nchars);
        prog.syscalls.push_back(std::move(def));
        pos += slen;
    }

    if (prog.entry_point < 4 || prog.entry_point >= sys_off) {
        return StatusCode::kCorruptFormat;
    }

    prog.bytecode.assign(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(sys_off));
    out = std::move(prog);
    return StatusCode::kOk;
}

StatusCode HcbLoader::LoadFromFile(const std::string& path, HcbProgram& out) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return StatusCode::kNotFound;
    }
    const std::streamsize sz = file.tellg();
    if (sz <= 0) {
        return StatusCode::kCorruptFormat;
    }
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!file.read(reinterpret_cast<char*>(buf.data()), sz)) {
        return StatusCode::kIoError;
    }
    return Parse(buf, out);
}

}  // namespace we::vm
