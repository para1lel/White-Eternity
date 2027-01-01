#include "we/vm/text_decoder.h"

#include <cctype>
#include <fstream>
#include <sstream>

namespace we::vm {
namespace {

void AppendUtf8(std::string& out, char32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

int HexNibble(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool DecodeHexBytes(std::string_view hex, std::string& out) {
    if ((hex.size() & 1u) != 0) {
        return false;
    }
    out.clear();
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        const int hi = HexNibble(hex[i]);
        const int lo = HexNibble(hex[i + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out.push_back(
            static_cast<char>((static_cast<uint32_t>(hi) << 4u) | static_cast<uint32_t>(lo)));
    }
    return true;
}

// Lightweight, zero-dependency JSON string parser for flat {"k": "v", ...} sub-objects.
bool ParseJsonString(std::string_view s, size_t& pos, std::string& out) {
    if (pos >= s.size() || s[pos] != '"') {
        return false;
    }
    ++pos;
    out.clear();
    while (pos < s.size()) {
        const char ch = s[pos++];
        if (ch == '"') {
            return true;
        }
        if (ch != '\\') {
            out.push_back(ch);
            continue;
        }
        if (pos >= s.size()) {
            return false;
        }
        const char esc = s[pos++];
        switch (esc) {
            case '"':
            case '\\':
            case '/':
                out.push_back(esc);
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                if (pos + 4 > s.size()) {
                    return false;
                }
                uint32_t cp = 0;
                for (int i = 0; i < 4; ++i) {
                    const int nib = HexNibble(s[pos++]);
                    if (nib < 0) {
                        return false;
                    }
                    cp = (cp << 4u) | static_cast<uint32_t>(nib);
                }
                if (cp >= 0xD800u && cp <= 0xDBFFu && pos + 6 <= s.size() && s[pos] == '\\' &&
                    s[pos + 1] == 'u') {
                    pos += 2;
                    uint32_t low = 0;
                    for (int i = 0; i < 4; ++i) {
                        const int nib = HexNibble(s[pos++]);
                        if (nib < 0) {
                            return false;
                        }
                        low = (low << 4u) | static_cast<uint32_t>(nib);
                    }
                    cp = 0x10000u + (((cp - 0xD800u) << 10u) | (low - 0xDC00u));
                }
                AppendUtf8(out, static_cast<char32_t>(cp));
                break;
            }
            default:
                return false;
        }
    }
    return false;
}

void SkipWs(std::string_view s, size_t& pos) noexcept {
    while (pos < s.size() &&
           (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) {
        ++pos;
    }
}

bool ExtractFlatStringObject(std::string_view json, std::string_view object_key,
                             std::vector<std::pair<std::string, std::string>>& out_pairs) {
    const std::string needle = "\"" + std::string(object_key) + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string_view::npos) {
        return false;
    }
    pos += needle.size();
    SkipWs(json, pos);
    if (pos >= json.size() || json[pos] != ':') {
        return false;
    }
    ++pos;
    SkipWs(json, pos);
    if (pos >= json.size() || json[pos] != '{') {
        return false;
    }
    ++pos;

    out_pairs.clear();
    while (pos < json.size()) {
        SkipWs(json, pos);
        if (pos < json.size() && json[pos] == '}') {
            return true;
        }
        std::string key;
        if (!ParseJsonString(json, pos, key)) {
            return false;
        }
        SkipWs(json, pos);
        if (pos >= json.size() || json[pos] != ':') {
            return false;
        }
        ++pos;
        SkipWs(json, pos);
        std::string val;
        if (!ParseJsonString(json, pos, val)) {
            return false;
        }
        out_pairs.emplace_back(std::move(key), std::move(val));
        SkipWs(json, pos);
        if (pos < json.size() && json[pos] == ',') {
            ++pos;
        } else if (pos < json.size() && json[pos] == '}') {
            return true;
        } else {
            return false;
        }
    }
    return false;
}

bool ReadTextFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) {
        return false;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

}  // namespace

std::vector<char32_t> TextDecoder::Utf8ToUtf32(std::string_view utf8) {
    std::vector<char32_t> out;
    out.reserve(utf8.size());
    size_t i = 0;
    while (i < utf8.size()) {
        const auto b0 = static_cast<uint8_t>(utf8[i]);
        if (b0 < 0x80u) {
            out.push_back(b0);
            ++i;
        } else if ((b0 & 0xE0u) == 0xC0u && i + 1 < utf8.size()) {
            const auto b1 = static_cast<uint8_t>(utf8[i + 1]);
            out.push_back(((b0 & 0x1Fu) << 6u) | (b1 & 0x3Fu));
            i += 2;
        } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < utf8.size()) {
            const auto b1 = static_cast<uint8_t>(utf8[i + 1]);
            const auto b2 = static_cast<uint8_t>(utf8[i + 2]);
            out.push_back(((b0 & 0x0Fu) << 12u) | ((b1 & 0x3Fu) << 6u) | (b2 & 0x3Fu));
            i += 3;
        } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < utf8.size()) {
            const auto b1 = static_cast<uint8_t>(utf8[i + 1]);
            const auto b2 = static_cast<uint8_t>(utf8[i + 2]);
            const auto b3 = static_cast<uint8_t>(utf8[i + 3]);
            out.push_back(((b0 & 0x07u) << 18u) | ((b1 & 0x3Fu) << 12u) | ((b2 & 0x3Fu) << 6u) |
                          (b3 & 0x3Fu));
            i += 4;
        } else {
            out.push_back(0xFFFDu);
            ++i;
        }
    }
    return out;
}

std::string TextDecoder::Utf32ToUtf8(char32_t cp) {
    std::string s;
    AppendUtf8(s, cp);
    return s;
}

std::string TextDecoder::DecodeCp932ToUtf8(std::string_view raw_cp932) {
    std::string out;
    out.reserve(raw_cp932.size() * 2);
    size_t i = 0;
    while (i < raw_cp932.size()) {
        const auto b = static_cast<uint8_t>(raw_cp932[i]);
        if (b < 0x80u) {
            out.push_back(static_cast<char>(b));
            ++i;
        } else if (b >= 0xA1u && b <= 0xDFu) {
            AppendUtf8(out, 0xFF61u + static_cast<char32_t>(b - 0xA1u));
            ++i;
        } else if (((b >= 0x81u && b <= 0x9Fu) || (b >= 0xE0u && b <= 0xFCu)) &&
                   i + 1 < raw_cp932.size()) {
            const auto trail = static_cast<uint8_t>(raw_cp932[i + 1]);
            const char32_t cp = LookupCp932DoubleByte(b, trail);
            AppendUtf8(out, cp != 0 ? cp : 0xFFFDu);
            i += 2;
        } else {
            AppendUtf8(out, 0xFFFDu);
            ++i;
        }
    }
    return out;
}

StatusCode TextDecoder::LoadSnowRemapJson(std::string_view json_text) {
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!ExtractFlatStringObject(json_text, "sjis_unicode_to_chs_unicode", pairs)) {
        return StatusCode::kCorruptFormat;
    }
    snow_map_.clear();
    snow_map_.reserve(pairs.size());
    for (const auto& [src_utf8, dst_utf8] : pairs) {
        const auto src_cps = Utf8ToUtf32(src_utf8);
        const auto dst_cps = Utf8ToUtf32(dst_utf8);
        if (src_cps.size() == 1 && dst_cps.size() == 1) {
            snow_map_[src_cps[0]] = dst_cps[0];
        }
    }
    return StatusCode::kOk;
}

StatusCode TextDecoder::LoadSnowRemapFile(const std::string& path) {
    std::string text;
    if (!ReadTextFile(path, text)) {
        return StatusCode::kNotFound;
    }
    return LoadSnowRemapJson(text);
}

StatusCode TextDecoder::LoadL10nOverridesJson(std::string_view json_text) {
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!ExtractFlatStringObject(json_text, "by_cp932_hex", pairs)) {
        return StatusCode::kCorruptFormat;
    }
    l10n_overrides_.clear();
    l10n_overrides_.reserve(pairs.size());
    for (const auto& [hex_key, chs_utf8] : pairs) {
        std::string raw_bytes;
        if (DecodeHexBytes(hex_key, raw_bytes)) {
            l10n_overrides_.emplace(std::move(raw_bytes), chs_utf8);
        }
    }
    return StatusCode::kOk;
}

StatusCode TextDecoder::LoadL10nOverridesFile(const std::string& path) {
    std::string text;
    if (!ReadTextFile(path, text)) {
        return StatusCode::kNotFound;
    }
    return LoadL10nOverridesJson(text);
}

void TextDecoder::RegisterGaiji(std::string_view utf8_char, int32_t font_size,
                                std::string_view raw_cp932_asset_path) {
    const auto cps = Utf8ToUtf32(utf8_char);
    if (cps.empty()) {
        return;
    }
    gaiji_map_[GaijiKey{.codepoint = cps[0], .font_size = font_size}] =
        std::string(raw_cp932_asset_path);
}

std::string TextDecoder::DecodeDisplayText(std::string_view raw_cp932) const {
    if (!l10n_overrides_.empty()) {
        const auto it = l10n_overrides_.find(std::string(raw_cp932));
        if (it != l10n_overrides_.end()) {
            return it->second;
        }
    }
    std::string cp932_utf8 = DecodeCp932ToUtf8(raw_cp932);
    if (snow_map_.empty()) {
        return cp932_utf8;
    }
    const auto cps = Utf8ToUtf32(cp932_utf8);
    std::string out;
    out.reserve(cp932_utf8.size());
    for (const char32_t cp : cps) {
        const auto it = snow_map_.find(cp);
        AppendUtf8(out, it != snow_map_.end() ? it->second : cp);
    }
    return out;
}

std::vector<TextToken> TextDecoder::TokenizeDisplayText(std::string_view decoded_utf8,
                                                        int32_t font_size) const {
    std::vector<TextToken> tokens;
    const auto cps = Utf8ToUtf32(decoded_utf8);
    std::string accum;

    auto flush_accum = [&]() {
        if (!accum.empty()) {
            TextToken tok;
            tok.kind = TextTokenKind::kText;
            tok.text = std::move(accum);
            tokens.push_back(std::move(tok));
            accum.clear();
        }
    };

    size_t i = 0;
    while (i < cps.size()) {
        const char32_t c = cps[i];

        if (c == U'~') {
            flush_accum();
            TextToken nl;
            nl.kind = TextTokenKind::kNewline;
            tokens.push_back(std::move(nl));
            ++i;
            continue;
        }

        // Ruby span: [ruby|base]
        if (c == U'[') {
            size_t bar = i + 1;
            while (bar < cps.size() && cps[bar] != U'|' && cps[bar] != U']') {
                ++bar;
            }
            if (bar < cps.size() && cps[bar] == U'|') {
                size_t close = bar + 1;
                while (close < cps.size() && cps[close] != U']') {
                    ++close;
                }
                if (close < cps.size() && cps[close] == U']') {
                    flush_accum();
                    TextToken rb;
                    rb.kind = TextTokenKind::kRuby;
                    for (size_t k = i + 1; k < bar; ++k) {
                        AppendUtf8(rb.ruby, cps[k]);
                    }
                    for (size_t k = bar + 1; k < close; ++k) {
                        AppendUtf8(rb.text, cps[k]);
                    }
                    tokens.push_back(std::move(rb));
                    i = close + 1;
                    continue;
                }
            }
        }

        // Numeric control tag: {digits} (verified at WhiteEternity_FHD.exe 0x4331c4)
        if (c == U'{') {
            size_t close = i + 1;
            int32_t val = 0;
            bool has_digit = false;
            while (close < cps.size() && cps[close] >= U'0' && cps[close] <= U'9') {
                has_digit = true;
                val = val * 10 + static_cast<int32_t>(cps[close] - U'0');
                ++close;
            }
            if (has_digit && close < cps.size() && cps[close] == U'}') {
                flush_accum();
                TextToken ctrl;
                ctrl.kind = TextTokenKind::kControl;
                ctrl.control_value = val;
                tokens.push_back(std::move(ctrl));
                i = close + 1;
                continue;
            }
        }

        // Gaiji lookup by (codepoint, font_size)
        if (font_size > 0 && !gaiji_map_.empty()) {
            const auto it = gaiji_map_.find(GaijiKey{.codepoint = c, .font_size = font_size});
            if (it != gaiji_map_.end()) {
                flush_accum();
                TextToken gj;
                gj.kind = TextTokenKind::kGaiji;
                gj.text = Utf32ToUtf8(c);
                gj.gaiji_key_cp932 = it->second;
                tokens.push_back(std::move(gj));
                ++i;
                continue;
            }
        }

        AppendUtf8(accum, c);
        ++i;
    }

    flush_accum();
    return tokens;
}

}  // namespace we::vm
