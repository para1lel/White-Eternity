#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "we/types.h"

namespace we::vm {

enum class TextTokenKind : uint8_t {
    kText = 0,     // Normal display text (UTF-8)
    kNewline = 1,  // '~' line break
    kRuby = 2,     // "[ruby|base]" furigana span (ruby above base)
    kGaiji = 3,    // Matched registered (utf8_char, font_size) gaiji glyph
    kControl = 4,  // "{digits}" inline numeric control tag
};

struct TextToken {
    TextTokenKind kind = TextTokenKind::kText;
    std::string text;             // Base text for kText / kRuby / kGaiji
    std::string ruby;             // Ruby text for kRuby
    std::string gaiji_key_cp932;  // Asset path key for kGaiji
    int32_t control_value = 0;    // Parsed integer for kControl
};

class TextDecoder {
   public:
    // Loads the 1,136-entry CP932-Unicode -> Simplified Chinese Unicode map from
    // snow_sjis_to_chs.json.
    [[nodiscard]] StatusCode LoadSnowRemapJson(std::string_view json_text);
    [[nodiscard]] StatusCode LoadSnowRemapFile(const std::string& path);

    // Loads exact CP932-hex -> Simplified Chinese UTF-8 overrides from l10n_strings.json.
    // Applied BEFORE snow_sjis_to_chs.json so Japanese carrier collisions (e.g. 駅 -> 你) never
    // occur!
    [[nodiscard]] StatusCode LoadL10nOverridesJson(std::string_view json_text);
    [[nodiscard]] StatusCode LoadL10nOverridesFile(const std::string& path);

    // Registers a gaiji character (e.g. "怒", "汗", "汁", "ハ") at a specific scaled font size.
    void RegisterGaiji(std::string_view utf8_char, int32_t font_size,
                       std::string_view raw_cp932_asset_path);

    // Low-level CP932 -> UTF-8 (without snow.ttf carrier remapping).
    [[nodiscard]] static std::string DecodeCp932ToUtf8(std::string_view raw_cp932);
    [[nodiscard]] static std::vector<char32_t> Utf8ToUtf32(std::string_view utf8);
    [[nodiscard]] static std::string Utf32ToUtf8(char32_t cp);

    // Full display decoding pipeline:
    //   1. Exact raw CP932 hex match in l10n_strings.json -> return localized UTF-8 directly.
    //   2. Otherwise CP932 -> Unicode -> snow_sjis_to_chs.json (1,136 entries) -> UTF-8.
    [[nodiscard]] std::string DecodeDisplayText(std::string_view raw_cp932) const;

    // Tokenizes already-decoded UTF-8 display text into text, '~' newlines, '[ruby|base]' ruby
    // spans,
    // '{digits}' control tags, and registered (char, font_size) gaiji glyphs.
    [[nodiscard]] std::vector<TextToken> TokenizeDisplayText(std::string_view decoded_utf8,
                                                             int32_t font_size = 0) const;

    [[nodiscard]] size_t SnowMapSize() const noexcept { return snow_map_.size(); }
    [[nodiscard]] size_t L10nOverrideCount() const noexcept { return l10n_overrides_.size(); }

   private:
    struct GaijiKey {
        char32_t codepoint = 0;
        int32_t font_size = 0;
        bool operator==(const GaijiKey& o) const noexcept {
            return codepoint == o.codepoint && font_size == o.font_size;
        }
    };
    struct GaijiKeyHash {
        size_t operator()(const GaijiKey& k) const noexcept {
            return (static_cast<size_t>(k.codepoint) << 16u) ^ static_cast<size_t>(k.font_size);
        }
    };

    std::unordered_map<char32_t, char32_t> snow_map_;
    std::unordered_map<std::string, std::string> l10n_overrides_;  // raw CP932 bytes -> UTF-8
    std::unordered_map<GaijiKey, std::string, GaijiKeyHash> gaiji_map_;
};

// Built-in Windows-932 (CP932) 2-byte lead/trail -> Unicode BMP lookup (0 if unmapped).
[[nodiscard]] char32_t LookupCp932DoubleByte(uint8_t lead, uint8_t trail) noexcept;

}  // namespace we::vm
