#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "we/render/image_decoder.h"
#include "we/subsystems.h"
#include "we/types.h"

namespace we {

// Decodes a single UTF-8 codepoint starting at pos and advances pos.
[[nodiscard]] uint32_t NextUtf8Codepoint(std::string_view utf8, size_t& pos) noexcept;

// Parsed token from FVP decoded UTF-8 display text ('~' newline, [ruby|base] furigana).
struct RichTextToken {
    enum class Kind : uint8_t {
        kChar = 0,
        kNewline = 1,
        kRuby = 2,
    };
    Kind kind = Kind::kChar;
    uint32_t codepoint = 0;
    std::vector<uint32_t> base_cps;
    std::vector<uint32_t> ruby_cps;
};

[[nodiscard]] std::vector<RichTextToken> ParseRichText(std::string_view utf8);

struct AtlasGlyph {
    uint32_t codepoint = 0;
    uint16_t pixel_size = 0;
    uint8_t outline_px = 0;
    uint16_t atlas_x = 0;
    uint16_t atlas_y = 0;
    uint16_t width = 0;
    uint16_t height = 0;
    int16_t bearing_x = 0;
    int16_t bearing_y = 0;
    int16_t advance_x = 0;
};

// Dynamic R8 glyph atlas backed by FreeType (loads LXGWWenKai-Regular.ttf from memory).
class GlyphAtlas {
   public:
    explicit GlyphAtlas(uint32_t atlas_size = 2048);
    ~GlyphAtlas();

    GlyphAtlas(const GlyphAtlas&) = delete;
    GlyphAtlas& operator=(const GlyphAtlas&) = delete;

    [[nodiscard]] bool LoadFontFromMemory(std::vector<uint8_t> ttf_bytes);
    [[nodiscard]] bool IsFontLoaded() const noexcept;

    [[nodiscard]] const AtlasGlyph* GetOrRasterize(uint32_t codepoint, uint16_t pixel_size,
                                                   uint8_t outline_px = 0);

    void ResetAtlas();

    [[nodiscard]] uint32_t AtlasSize() const noexcept { return atlas_size_; }
    [[nodiscard]] const std::vector<uint8_t>& Pixels() const noexcept { return pixels_; }
    [[nodiscard]] uint64_t Revision() const noexcept { return revision_; }
    [[nodiscard]] size_t CachedGlyphCount() const noexcept { return cache_.size(); }

   private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    uint32_t atlas_size_ = 2048;
    std::vector<uint8_t> pixels_;
    uint32_t cursor_x_ = 1;
    uint32_t cursor_y_ = 1;
    uint32_t row_height_ = 0;
    uint64_t revision_ = 0;
    std::unordered_map<uint64_t, AtlasGlyph> cache_;

    bool AllocateRect(uint16_t w, uint16_t h, uint16_t& out_x, uint16_t& out_y);
};

struct GaijiEntry {
    uint32_t codepoint = 0;
    int32_t font_size = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> mask_r8;  // Normalized 0 or 255 alpha mask
};

struct PositionedGlyph {
    int32_t x = 0;
    int32_t y = 0;
    uint32_t codepoint = 0;
    uint16_t pixel_size = 0;
    uint8_t outline_px = 0;
    uint32_t reveal_order = 0;
    bool is_ruby = false;
    bool is_gaiji = false;
    int32_t gaiji_size_key = 0;
};

struct TextBuffer {
    int32_t width = 0;
    int32_t height = 0;
    int32_t cursor_x = 0;
    int32_t cursor_y = 0;
    int32_t margin_left = 0;
    int32_t margin_right = 0;
    int32_t margin_top = 0;
    int32_t margin_bottom = 0;
    int32_t align = 0;

    int32_t fg_color_id = 0;
    int32_t outline_color_id = 1;
    int32_t shadow_color_id = 1;
    ColorRgba fg_color{.r = 255, .g = 255, .b = 255, .a = 255};
    ColorRgba outline_color{.r = 0, .g = 0, .b = 0, .a = 255};
    ColorRgba shadow_color{.r = 0, .g = 0, .b = 0, .a = 160};

    int32_t main_px = 36;
    int32_t ruby_px = 18;
    int32_t outline_main_px = 2;
    int32_t outline_ruby_px = 1;
    int32_t shadow_dist_px = 2;
    int32_t char_space_px = 0;
    int32_t line_space_px = 6;
    int32_t format_line_pitch = 0;  // FVP TextFormat p4 (line pitch in px, e.g. 56 for dialogue)
    bool outline_enabled = true;
    bool shadow_enabled = true;

    int32_t speed = 16;  // Delay in ms/char (0 = instant, per WhiteEternity_FHD.exe 0x431060)
    bool paused = false;
    bool instant_skip = false;
    bool layout_dirty = false;

    std::unordered_set<uint32_t> kinsoku;
    std::string raw_utf8;
    std::vector<PositionedGlyph> layout;
    uint32_t total_reveal_steps = 0;
    float revealed_progress = 0.0F;
    uint32_t last_rasterized_steps = 0;

    bool surface_dirty = true;
    uint64_t surface_revision = 0;
    std::vector<uint8_t> rgba_surface;  // width * height * 4
};

// Manages all 32 FVP text buffers, LXGW WenKai FreeType atlas, gaiji masks, and typewriter reveal.
class TextRenderer {
   public:
    TextRenderer();

    [[nodiscard]] bool LoadFontFromMemory(std::vector<uint8_t> ttf_bytes);
    [[nodiscard]] bool IsFontLoaded() const noexcept { return atlas_.IsFontLoaded(); }

    void RegisterGaiji(uint32_t codepoint, int32_t font_size, const DecodedImage& mask_img);
    [[nodiscard]] const GaijiEntry* FindGaiji(uint32_t codepoint, int32_t font_size) const noexcept;

    void SetPaletteColor(int32_t color_id, ColorRgba color);

    void TextBuff(int32_t slot, int32_t w, int32_t h);
    void TextClear(int32_t slot);
    void TextColor(int32_t slot, int32_t fg_id, int32_t outline_id, int32_t shadow_id);
    void TextFont(int32_t slot, int32_t font_idx, int32_t bold);
    [[nodiscard]] int32_t TextFontCount() const noexcept { return 1; }
    [[nodiscard]] int32_t TextFontGet() const noexcept { return active_font_idx_; }
    [[nodiscard]] std::string_view TextFontName(int32_t font_idx) const noexcept;
    void TextFontSet(int32_t /*font_idx*/) noexcept { active_font_idx_ = 0; }
    void TextFormat(int32_t slot, int32_t p1, int32_t p2, int32_t p3, int32_t p4, int32_t p5,
                    int32_t p6);
    void TextFunction(int32_t slot, int32_t mode, int32_t outline_en, int32_t shadow_en);
    void TextOutSize(int32_t slot, int32_t main_px, int32_t ruby_px);
    void TextPause(int32_t slot, bool pause);
    void TextPos(int32_t slot, int32_t x, int32_t y);
    void TextPrint(int32_t slot, std::string_view decoded_utf8);
    void TextRepaint();
    void TextShadowDist(int32_t slot, int32_t dist_px);
    void TextSize(int32_t slot, int32_t main_px, int32_t ruby_px);
    void TextSkip(int32_t slot, bool instant);
    void TextSpace(int32_t slot, int32_t char_px, int32_t line_px);
    void TextSpeed(int32_t slot, int32_t speed);
    void TextSuspendChr(int32_t slot, std::string_view kinsoku_utf8);
    [[nodiscard]] bool TextTest(int32_t slot) const noexcept;

    // Advances typewriter reveals; returns true if any text buffer visually changed.
    bool Tick(int32_t dt_ms);
    [[nodiscard]] bool HasActiveReveals() const noexcept;

    // Ensures buffer's RGBA8 surface is up-to-date with current revealed progress.
    [[nodiscard]] const TextBuffer* PrepareSurface(int32_t slot);
    [[nodiscard]] const TextBuffer* GetBuffer(int32_t slot) const noexcept;
    [[nodiscard]] const GlyphAtlas& Atlas() const noexcept { return atlas_; }

    // Snapshot restore helpers (keep loaded FreeType font and gaiji registry intact).
    void ResetForRestore();
    void RestoreBufferState(int32_t slot, const TextBuffer& saved);

    // Fast-forward turbo optimization: defer FreeType layout while skipping throwaway lines.
    void SetDeferLayout(bool defer);
    [[nodiscard]] bool IsLayoutDeferred() const noexcept { return defer_layout_; }

   private:
    GlyphAtlas atlas_;
    std::array<TextBuffer, kMaxTextBuffers> buffers_;
    std::unordered_map<int32_t, ColorRgba> palette_;
    std::vector<GaijiEntry> gaiji_;
    int32_t active_font_idx_ = 0;
    bool defer_layout_ = false;

    [[nodiscard]] static bool ValidSlot(int32_t slot) noexcept {
        return slot >= 0 && std::cmp_less(slot, kMaxTextBuffers);
    }

    void RebuildLayout(TextBuffer& buf);
    void RasterizeSurface(TextBuffer& buf, uint32_t reveal_limit);
    void BlitR8ToRgba(std::vector<uint8_t>& dst, int32_t dst_w, int32_t dst_h,
                      const uint8_t* src_atlas, int32_t src_stride, int32_t src_x, int32_t src_y,
                      int32_t src_w, int32_t src_h, int32_t dst_x, int32_t dst_y, ColorRgba color);
};

}  // namespace we
