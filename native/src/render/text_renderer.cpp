#include "we/render/text_renderer.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_STROKER_H

#include <algorithm>
#include <cmath>
#include <cstring>

namespace we {

namespace {

uint64_t MakeGlyphKey(uint32_t codepoint, uint16_t pixel_size, uint8_t outline_px) noexcept {
    return (static_cast<uint64_t>(codepoint) << 24U) | (static_cast<uint64_t>(pixel_size) << 8U) |
           static_cast<uint64_t>(outline_px);
}

std::vector<uint32_t> DecodeUtf8ToCodepoints(std::string_view utf8) {
    std::vector<uint32_t> out;
    size_t pos = 0;
    while (pos < utf8.size()) {
        out.push_back(NextUtf8Codepoint(utf8, pos));
    }
    return out;
}

}  // namespace

uint32_t NextUtf8Codepoint(std::string_view utf8, size_t& pos) noexcept {
    if (pos >= utf8.size()) {
        return 0;
    }
    const auto b0 = static_cast<uint8_t>(utf8[pos++]);
    if ((b0 & 0x80U) == 0U) {
        return b0;
    }
    if ((b0 & 0xE0U) == 0xC0U && pos < utf8.size()) {
        const auto b1 = static_cast<uint8_t>(utf8[pos++]);
        return ((static_cast<uint32_t>(b0 & 0x1FU)) << 6U) | static_cast<uint32_t>(b1 & 0x3FU);
    }
    if ((b0 & 0xF0U) == 0xE0U && pos + 1 < utf8.size()) {
        const auto b1 = static_cast<uint8_t>(utf8[pos++]);
        const auto b2 = static_cast<uint8_t>(utf8[pos++]);
        return ((static_cast<uint32_t>(b0 & 0x0FU)) << 12U) |
               ((static_cast<uint32_t>(b1 & 0x3FU)) << 6U) | static_cast<uint32_t>(b2 & 0x3FU);
    }
    if ((b0 & 0xF8U) == 0xF0U && pos + 2 < utf8.size()) {
        const auto b1 = static_cast<uint8_t>(utf8[pos++]);
        const auto b2 = static_cast<uint8_t>(utf8[pos++]);
        const auto b3 = static_cast<uint8_t>(utf8[pos++]);
        return ((static_cast<uint32_t>(b0 & 0x07U)) << 18U) |
               ((static_cast<uint32_t>(b1 & 0x3FU)) << 12U) |
               ((static_cast<uint32_t>(b2 & 0x3FU)) << 6U) | static_cast<uint32_t>(b3 & 0x3FU);
    }
    return 0xFFFD;
}

std::vector<RichTextToken> ParseRichText(std::string_view utf8) {
    std::vector<RichTextToken> tokens;
    size_t pos = 0;
    while (pos < utf8.size()) {
        const char ch = utf8[pos];
        if (ch == '~' || ch == '\n') {
            RichTextToken tok;
            tok.kind = RichTextToken::Kind::kNewline;
            tokens.push_back(std::move(tok));
            ++pos;
            continue;
        }
        if (ch == '\r') {
            ++pos;
            continue;
        }
        if (ch == '[') {
            const size_t bar = utf8.find('|', pos + 1);
            const size_t close =
                (bar != std::string_view::npos) ? utf8.find(']', bar + 1) : std::string_view::npos;
            if (bar != std::string_view::npos && close != std::string_view::npos && bar < close) {
                RichTextToken tok;
                tok.kind = RichTextToken::Kind::kRuby;
                tok.ruby_cps = DecodeUtf8ToCodepoints(utf8.substr(pos + 1, bar - pos - 1));
                tok.base_cps = DecodeUtf8ToCodepoints(utf8.substr(bar + 1, close - bar - 1));
                if (!tok.base_cps.empty()) {
                    tokens.push_back(std::move(tok));
                    pos = close + 1;
                    continue;
                }
            }
        }
        RichTextToken tok;
        tok.kind = RichTextToken::Kind::kChar;
        tok.codepoint = NextUtf8Codepoint(utf8, pos);
        tokens.push_back(std::move(tok));
    }
    return tokens;
}

// ---- GlyphAtlas ----

struct GlyphAtlas::Impl {
    FT_Library ft_lib = nullptr;
    FT_Face ft_face = nullptr;
    FT_Stroker stroker = nullptr;
    std::vector<uint8_t> font_storage;
    uint16_t active_px = 0;

    ~Impl() {
        if (stroker != nullptr) {
            FT_Stroker_Done(stroker);
        }
        if (ft_face != nullptr) {
            FT_Done_Face(ft_face);
        }
        if (ft_lib != nullptr) {
            FT_Done_FreeType(ft_lib);
        }
    }
};

GlyphAtlas::GlyphAtlas(uint32_t atlas_size)
    : impl_(std::make_unique<Impl>()),
      atlas_size_(atlas_size),
      pixels_(static_cast<size_t>(atlas_size) * static_cast<size_t>(atlas_size), 0) {
    if (FT_Init_FreeType(&impl_->ft_lib) == 0) {
        FT_Stroker_New(impl_->ft_lib, &impl_->stroker);
    }
}

GlyphAtlas::~GlyphAtlas() = default;

bool GlyphAtlas::LoadFontFromMemory(std::vector<uint8_t> ttf_bytes) {
    if (impl_->ft_lib == nullptr || ttf_bytes.empty()) {
        return false;
    }
    if (impl_->ft_face != nullptr) {
        FT_Done_Face(impl_->ft_face);
        impl_->ft_face = nullptr;
    }
    impl_->font_storage = std::move(ttf_bytes);
    impl_->active_px = 0;
    const FT_Error err =
        FT_New_Memory_Face(impl_->ft_lib, impl_->font_storage.data(),
                           static_cast<FT_Long>(impl_->font_storage.size()), 0, &impl_->ft_face);
    if (err != 0) {
        impl_->ft_face = nullptr;
        impl_->font_storage.clear();
        return false;
    }
    FT_Select_Charmap(impl_->ft_face, FT_ENCODING_UNICODE);
    ResetAtlas();
    return true;
}

bool GlyphAtlas::IsFontLoaded() const noexcept {
    return impl_ != nullptr && impl_->ft_face != nullptr;
}

void GlyphAtlas::ResetAtlas() {
    cache_.clear();
    std::ranges::fill(pixels_, uint8_t{0});
    cursor_x_ = 1;
    cursor_y_ = 1;
    row_height_ = 0;
    ++revision_;
}

bool GlyphAtlas::AllocateRect(uint16_t w, uint16_t h, uint16_t& out_x, uint16_t& out_y) {
    constexpr uint32_t kPad = 1;
    if (w == 0 || h == 0) {
        out_x = 0;
        out_y = 0;
        return true;
    }
    if (cursor_x_ + w + kPad >= atlas_size_) {
        cursor_x_ = 1;
        cursor_y_ += row_height_ + kPad;
        row_height_ = 0;
    }
    if (cursor_y_ + h + kPad >= atlas_size_) {
        return false;
    }
    out_x = static_cast<uint16_t>(cursor_x_);
    out_y = static_cast<uint16_t>(cursor_y_);
    cursor_x_ += w + kPad;
    row_height_ = std::max<uint32_t>(row_height_, h);
    return true;
}

const AtlasGlyph* GlyphAtlas::GetOrRasterize(uint32_t codepoint, uint16_t pixel_size,
                                             uint8_t outline_px) {
    if (!IsFontLoaded() || pixel_size == 0) {
        return nullptr;
    }
    const uint64_t key = MakeGlyphKey(codepoint, pixel_size, outline_px);
    if (auto it = cache_.find(key); it != cache_.end()) {
        return &it->second;
    }

    if (impl_->active_px != pixel_size) {
        if (FT_Set_Pixel_Sizes(impl_->ft_face, 0, pixel_size) != 0) {
            return nullptr;
        }
        impl_->active_px = pixel_size;
    }

    const FT_UInt glyph_index = FT_Get_Char_Index(impl_->ft_face, codepoint);
    if (FT_Load_Glyph(impl_->ft_face, glyph_index, FT_LOAD_DEFAULT) != 0) {
        return nullptr;
    }

    AtlasGlyph entry{};
    entry.codepoint = codepoint;
    entry.pixel_size = pixel_size;
    entry.outline_px = outline_px;
    entry.advance_x = static_cast<int16_t>(impl_->ft_face->glyph->advance.x / 64);

    const uint8_t* bmp_buf = nullptr;
    int bmp_pitch = 0;
    uint16_t bmp_w = 0;
    uint16_t bmp_h = 0;
    int16_t left = 0;
    int16_t top = 0;

    FT_Glyph ft_glyph = nullptr;
    FT_BitmapGlyph bmp_glyph = nullptr;

    if (outline_px > 0 && impl_->stroker != nullptr) {
        if (FT_Get_Glyph(impl_->ft_face->glyph, &ft_glyph) == 0) {
            // FVP TextOutSize specifies total border diameter in pixels; FreeType stroker takes
            // half-width radius in 26.6 fixed-point (outline_px * 32 = outline_px / 2.0 px).
            FT_Stroker_Set(impl_->stroker, static_cast<FT_Fixed>(outline_px) * 32,
                           FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0);
            FT_Glyph_StrokeBorder(&ft_glyph, impl_->stroker, 0, 1);
            if (FT_Glyph_To_Bitmap(&ft_glyph, FT_RENDER_MODE_NORMAL, nullptr, 1) == 0) {
                bmp_glyph = reinterpret_cast<FT_BitmapGlyph>(ft_glyph);
                bmp_buf = bmp_glyph->bitmap.buffer;
                bmp_pitch = bmp_glyph->bitmap.pitch;
                bmp_w = static_cast<uint16_t>(bmp_glyph->bitmap.width);
                bmp_h = static_cast<uint16_t>(bmp_glyph->bitmap.rows);
                left = static_cast<int16_t>(bmp_glyph->left);
                top = static_cast<int16_t>(bmp_glyph->top);
            }
        }
    } else {
        if (FT_Render_Glyph(impl_->ft_face->glyph, FT_RENDER_MODE_NORMAL) == 0) {
            const FT_Bitmap& bm = impl_->ft_face->glyph->bitmap;
            bmp_buf = bm.buffer;
            bmp_pitch = bm.pitch;
            bmp_w = static_cast<uint16_t>(bm.width);
            bmp_h = static_cast<uint16_t>(bm.rows);
            left = static_cast<int16_t>(impl_->ft_face->glyph->bitmap_left);
            top = static_cast<int16_t>(impl_->ft_face->glyph->bitmap_top);
        }
    }

    entry.width = bmp_w;
    entry.height = bmp_h;
    entry.bearing_x = left;
    entry.bearing_y = top;

    if (bmp_w > 0 && bmp_h > 0 && bmp_buf != nullptr) {
        uint16_t ax = 0;
        uint16_t ay = 0;
        if (!AllocateRect(bmp_w, bmp_h, ax, ay)) {
            ResetAtlas();
            if (!AllocateRect(bmp_w, bmp_h, ax, ay)) {
                if (ft_glyph != nullptr) {
                    FT_Done_Glyph(ft_glyph);
                }
                return nullptr;
            }
        }
        entry.atlas_x = ax;
        entry.atlas_y = ay;
        for (uint16_t row = 0; row < bmp_h; ++row) {
            const uint8_t* src_row = bmp_buf + static_cast<ptrdiff_t>(row) * bmp_pitch;
            uint8_t* dst_row = pixels_.data() +
                               static_cast<size_t>(ay + row) * static_cast<size_t>(atlas_size_) +
                               ax;
            std::memcpy(dst_row, src_row, bmp_w);
        }
        ++revision_;
    }

    if (ft_glyph != nullptr) {
        FT_Done_Glyph(ft_glyph);
    }

    auto [it, _] = cache_.emplace(key, entry);
    return &it->second;
}

// ---- TextRenderer ----

TextRenderer::TextRenderer() {
    palette_[0] = ColorRgba{.r = 255, .g = 255, .b = 255, .a = 255};
    palette_[1] = ColorRgba{.r = 0, .g = 0, .b = 0, .a = 255};
}

bool TextRenderer::LoadFontFromMemory(std::vector<uint8_t> ttf_bytes) {
    if (!atlas_.LoadFontFromMemory(std::move(ttf_bytes))) {
        return false;
    }
    TextRepaint();
    return true;
}

void TextRenderer::RegisterGaiji(uint32_t codepoint, int32_t font_size,
                                 const DecodedImage& mask_img) {
    if (mask_img.Empty()) {
        return;
    }
    GaijiEntry entry;
    entry.codepoint = codepoint;
    entry.font_size = font_size;
    entry.width = mask_img.width;
    entry.height = mask_img.height;
    const size_t px_count =
        static_cast<size_t>(mask_img.width) * static_cast<size_t>(mask_img.height);
    entry.mask_r8.resize(px_count);

    if (mask_img.format == PixelFormat::kR8) {
        for (size_t i = 0; i < px_count; ++i) {
            // type=4 masks are 0/1 binary; type=3 or normalized masks may already be 0..255.
            const uint8_t v = mask_img.pixels[i];
            entry.mask_r8[i] = (v <= 1U) ? static_cast<uint8_t>(v * 255U) : v;
        }
    } else {
        for (size_t i = 0; i < px_count; ++i) {
            entry.mask_r8[i] = mask_img.pixels[i * 4U + 3U];
        }
    }

    for (auto& existing : gaiji_) {
        if (existing.codepoint == codepoint && existing.font_size == font_size) {
            existing = std::move(entry);
            return;
        }
    }
    gaiji_.push_back(std::move(entry));
}

const GaijiEntry* TextRenderer::FindGaiji(uint32_t codepoint, int32_t font_size) const noexcept {
    const GaijiEntry* closest = nullptr;
    int32_t best_diff = 100000;
    for (const auto& g : gaiji_) {
        if (g.codepoint != codepoint) {
            continue;
        }
        if (g.font_size == font_size) {
            return &g;
        }
        const int32_t diff = std::abs(g.font_size - font_size);
        if (diff < best_diff) {
            best_diff = diff;
            closest = &g;
        }
    }
    return closest;
}

void TextRenderer::SetPaletteColor(int32_t color_id, ColorRgba color) {
    palette_[color_id] = color;
}

void TextRenderer::TextBuff(int32_t slot, int32_t w, int32_t h) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    buf.width = std::max(0, w);
    buf.height = std::max(0, h);
    buf.rgba_surface.assign(static_cast<size_t>(buf.width) * static_cast<size_t>(buf.height) * 4U,
                            0);
    buf.surface_dirty = true;
    ++buf.surface_revision;
}

void TextRenderer::TextClear(int32_t slot) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    buf.raw_utf8.clear();
    buf.layout.clear();
    buf.total_reveal_steps = 0;
    buf.revealed_progress = 0.0F;
    buf.last_rasterized_steps = 0;
    buf.instant_skip = false;
    buf.layout_dirty = false;
    buf.cursor_x = buf.margin_left;
    buf.cursor_y = buf.margin_top;
    if (defer_layout_) {
        buf.surface_dirty = true;
    } else {
        std::ranges::fill(buf.rgba_surface, uint8_t{0});
        buf.surface_dirty = false;
        ++buf.surface_revision;
    }
}

void TextRenderer::TextColor(int32_t slot, int32_t fg_id, int32_t outline_id, int32_t shadow_id) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    buf.fg_color_id = fg_id;
    buf.outline_color_id = outline_id;
    buf.shadow_color_id = shadow_id;
    if (auto it = palette_.find(fg_id); it != palette_.end()) {
        buf.fg_color = it->second;
    }
    if (auto it = palette_.find(outline_id); it != palette_.end()) {
        buf.outline_color = it->second;
    }
    if (auto it = palette_.find(shadow_id); it != palette_.end()) {
        buf.shadow_color = it->second;
    }
    buf.surface_dirty = true;
}

void TextRenderer::TextFont(int32_t slot, int32_t /*font_idx*/, int32_t /*bold*/) {
    if (!ValidSlot(slot)) {
        return;
    }
    buffers_[static_cast<size_t>(slot)].surface_dirty = true;
}

std::string_view TextRenderer::TextFontName(int32_t /*font_idx*/) const noexcept {
    return "LXGW WenKai";
}

void TextRenderer::TextFormat(int32_t slot, int32_t p1, int32_t /*p2*/, int32_t /*p3*/, int32_t p4,
                              int32_t /*p5*/, int32_t /*p6*/) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    // Verified WhiteEternity.hcb 0x057470 / AstralAirFinale.hcb 0x06decc:
    // TextFormat(slot, char_pad, line_pad, cell_w, line_pitch, ..., ...) — p3/p4 are cell width
    // and vertical line pitch (e.g. 56 px for 42 px dialogue font = 14 px gap), NOT top/right
    // margins! Guard p4 >= 24 so backlog slots passing small padding (e.g. p4=5) are unaffected.
    buf.align = p1;
    buf.margin_left = 0;
    buf.margin_right = 0;
    buf.margin_top = 0;
    buf.margin_bottom = 0;
    buf.format_line_pitch = (p4 >= 24) ? p4 : 0;
    buf.surface_dirty = true;
}

void TextRenderer::TextFunction(int32_t slot, int32_t /*mode*/, int32_t outline_en,
                                int32_t shadow_en) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    buf.outline_enabled = (outline_en != 0);
    buf.shadow_enabled = (shadow_en != 0);
    buf.surface_dirty = true;
}

void TextRenderer::TextOutSize(int32_t slot, int32_t main_px, int32_t ruby_px) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    buf.outline_main_px = std::clamp(main_px, 0, 8);
    buf.outline_ruby_px = std::clamp(ruby_px, 0, 6);
    buf.surface_dirty = true;
}

void TextRenderer::TextPause(int32_t slot, bool pause) {
    if (!ValidSlot(slot)) {
        return;
    }
    buffers_[static_cast<size_t>(slot)].paused = pause;
}

void TextRenderer::TextPos(int32_t slot, int32_t x, int32_t y) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    buf.cursor_x = x;
    buf.cursor_y = y;
}

void TextRenderer::TextShadowDist(int32_t slot, int32_t dist_px) {
    if (!ValidSlot(slot)) {
        return;
    }
    buffers_[static_cast<size_t>(slot)].shadow_dist_px = std::clamp(dist_px, 0, 12);
    buffers_[static_cast<size_t>(slot)].surface_dirty = true;
}

void TextRenderer::TextSize(int32_t slot, int32_t main_px, int32_t ruby_px) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    // Verified in WhiteEternity.hcb 0x057650 / 0x05c943..0x05ca3e & AstralAirFinale.hcb:
    // HCB calls TextSize(0, scaled_main_px, Null) on shout/whisper/reset dialogue lines during
    // gameplay and fast-forward; Null (0) MUST preserve the existing main_px / ruby_px (e.g. 19)
    // instead of wiping ruby_px to 0 (which previously collapsed top_band and caused dialogue
    // line 1 to overlap speaker name prim 552!).
    if (main_px > 0) {
        buf.main_px = std::clamp(main_px, 8, 128);
    }
    if (ruby_px > 0) {
        buf.ruby_px = std::clamp(ruby_px, 0, 64);
    }
    buf.surface_dirty = true;
}

void TextRenderer::TextSkip(int32_t slot, bool instant) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    if (instant) {
        if (buf.layout_dirty) {
            RebuildLayout(buf);
            buf.layout_dirty = false;
        }
        buf.revealed_progress = static_cast<float>(buf.total_reveal_steps);
        buf.surface_dirty = true;
    } else {
        buf.instant_skip = false;
    }
}

void TextRenderer::TextSpace(int32_t slot, int32_t char_px, int32_t line_px) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    buf.char_space_px = char_px;
    buf.line_space_px = line_px;
    buf.surface_dirty = true;
}

void TextRenderer::TextSpeed(int32_t slot, int32_t speed) {
    if (!ValidSlot(slot)) {
        return;
    }
    buffers_[static_cast<size_t>(slot)].speed = std::max(0, speed);
}

void TextRenderer::TextSuspendChr(int32_t slot, std::string_view kinsoku_utf8) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    buf.kinsoku.clear();
    for (uint32_t cp : DecodeUtf8ToCodepoints(kinsoku_utf8)) {
        buf.kinsoku.insert(cp);
    }
}

void TextRenderer::TextPrint(int32_t slot, std::string_view decoded_utf8) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    const uint32_t prev_steps = buf.total_reveal_steps;
    buf.raw_utf8.append(decoded_utf8);
    if (defer_layout_) {
        buf.layout_dirty = true;
        buf.surface_dirty = true;
        return;
    }
    RebuildLayout(buf);
    buf.layout_dirty = false;
    if (buf.speed == 0 || buf.instant_skip) {
        buf.revealed_progress = static_cast<float>(buf.total_reveal_steps);
    } else if (buf.total_reveal_steps > prev_steps) {
        // Reveal at least the first new glyph immediately on the frame TextPrint is called
        // so clicking to advance never flashes an empty text box!
        const float min_initial = std::min(static_cast<float>(buf.total_reveal_steps),
                                           static_cast<float>(prev_steps + 1U));
        if (buf.revealed_progress < min_initial) {
            buf.revealed_progress = min_initial;
        }
    }
    buf.surface_dirty = true;
}

void TextRenderer::TextRepaint() {
    for (auto& buf : buffers_) {
        if (!buf.raw_utf8.empty()) {
            RebuildLayout(buf);
            buf.layout_dirty = false;
            buf.surface_dirty = true;
        }
    }
}

bool TextRenderer::TextTest(int32_t slot) const noexcept {
    if (!ValidSlot(slot)) {
        return false;
    }
    if (defer_layout_) {
        return false;
    }
    const auto& buf = buffers_[static_cast<size_t>(slot)];
    return static_cast<uint32_t>(buf.revealed_progress) < buf.total_reveal_steps;
}

bool TextRenderer::Tick(int32_t dt_ms) {
    if (defer_layout_) {
        return false;
    }
    bool changed = false;
    for (auto& buf : buffers_) {
        if (buf.paused) {
            continue;
        }
        if (buf.layout_dirty) {
            RebuildLayout(buf);
            buf.layout_dirty = false;
        }
        const auto cur_steps = static_cast<uint32_t>(buf.revealed_progress);
        if (cur_steps >= buf.total_reveal_steps) {
            continue;
        }
        if (dt_ms < 0 || buf.speed == 0 || buf.instant_skip) {
            buf.revealed_progress = static_cast<float>(buf.total_reveal_steps);
        } else if (dt_ms > 0) {
            // Exe 0x431060: speed > 0 is delay in ms per character (snappy 1000/speed cps).
            const float step_chars = static_cast<float>(dt_ms) / static_cast<float>(buf.speed);
            buf.revealed_progress = std::min(static_cast<float>(buf.total_reveal_steps),
                                             buf.revealed_progress + step_chars);
        }
        const auto new_steps = static_cast<uint32_t>(buf.revealed_progress);
        if (new_steps != buf.last_rasterized_steps) {
            buf.surface_dirty = true;
            changed = true;
        }
    }
    return changed;
}

bool TextRenderer::HasActiveReveals() const noexcept {
    if (defer_layout_) {
        return false;
    }
    for (const auto& buf : buffers_) {
        if (!buf.paused && static_cast<uint32_t>(buf.revealed_progress) < buf.total_reveal_steps) {
            return true;
        }
    }
    return false;
}

const TextBuffer* TextRenderer::GetBuffer(int32_t slot) const noexcept {
    if (!ValidSlot(slot)) {
        return nullptr;
    }
    return &buffers_[static_cast<size_t>(slot)];
}

const TextBuffer* TextRenderer::PrepareSurface(int32_t slot) {
    if (!ValidSlot(slot)) {
        return nullptr;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    if (buf.layout_dirty) {
        RebuildLayout(buf);
        buf.layout_dirty = false;
        buf.revealed_progress = static_cast<float>(buf.total_reveal_steps);
        buf.surface_dirty = true;
    }
    const uint32_t reveal_limit =
        std::min(buf.total_reveal_steps, static_cast<uint32_t>(buf.revealed_progress));
    if (buf.surface_dirty || reveal_limit != buf.last_rasterized_steps) {
        RasterizeSurface(buf, reveal_limit);
    }
    return &buf;
}

void TextRenderer::SetDeferLayout(bool defer) {
    if (defer_layout_ == defer) {
        return;
    }
    defer_layout_ = defer;
    if (!defer_layout_) {
        for (auto& buf : buffers_) {
            if (buf.layout_dirty) {
                RebuildLayout(buf);
                buf.layout_dirty = false;
                buf.revealed_progress = static_cast<float>(buf.total_reveal_steps);
                buf.surface_dirty = true;
            }
        }
    }
}

void TextRenderer::RebuildLayout(TextBuffer& buf) {
    buf.layout.clear();
    const auto tokens = ParseRichText(buf.raw_utf8);

    const bool has_ruby = std::ranges::any_of(
        tokens, [](const RichTextToken& tok) { return tok.kind == RichTextToken::Kind::kRuby; });
    const int32_t max_x = (buf.width > 0) ? (buf.width - buf.margin_right) : 1800;
    const bool is_dialogue_slot = (buf.format_line_pitch >= 24);
    const int32_t eff_ruby_px = (buf.ruby_px > 0) ? buf.ruby_px : (is_dialogue_slot ? 19 : 0);
    const int32_t ruby_band = (has_ruby && eff_ruby_px > 0) ? std::max(eff_ruby_px - 3, 12) : 0;
    // Reserve a speaker-name-safe top band on dialogue slots (format_line_pitch >= 24, even if
    // restored from an older v1.0 save whose ruby_px was 0!):
    // - Plain dialogue: top_band = 24 px -> world line 1 fill starts at ~911 (outline ~908),
    //   strictly below speaker name prim 552 (y=852, fill bottom ~894, outline ~898, shadow ~903)
    //   and matching internal 56 px pitch gap (~16-17 px) while fitting 3 full lines in h=202!
    // - Dialogue with [ruby|base]: top_band = 38 px -> world line 1 ruby outline starts at ~904,
    //   still strictly below speaker name shadow (~903) with ZERO overlap!
    // - Non-dialogue compact slots (OPTION 390x80 preview, speaker name, backlog): untouched (0).
    int32_t top_band = 0;
    if (is_dialogue_slot) {
        top_band = (has_ruby && eff_ruby_px > 0) ? std::max(38, eff_ruby_px * 2)
                                                 : std::max(24, eff_ruby_px + 5);
    } else if (has_ruby && buf.ruby_px > 0) {
        top_band = buf.ruby_px + 3;
    }
    const int32_t line_advance =
        std::max(buf.format_line_pitch, buf.main_px + std::max(ruby_band, buf.line_space_px));

    int32_t pen_x = buf.margin_left;
    int32_t baseline_y = buf.margin_top + top_band + buf.main_px;
    uint32_t reveal_idx = 0;

    auto measure_advance = [&](uint32_t cp, int32_t px, bool& is_gaiji) -> int32_t {
        if (FindGaiji(cp, px) != nullptr) {
            is_gaiji = true;
            return px + buf.char_space_px;
        }
        is_gaiji = false;
        if (const AtlasGlyph* g = atlas_.GetOrRasterize(cp, static_cast<uint16_t>(px), 0)) {
            return static_cast<int32_t>(g->advance_x) + buf.char_space_px;
        }
        return (cp < 0x80U ? (px / 2) : px) + buf.char_space_px;
    };

    for (const auto& tok : tokens) {
        if (tok.kind == RichTextToken::Kind::kNewline) {
            pen_x = buf.margin_left;
            baseline_y += line_advance;
            continue;
        }

        if (tok.kind == RichTextToken::Kind::kChar) {
            bool is_gaiji = false;
            const int32_t adv = measure_advance(tok.codepoint, buf.main_px, is_gaiji);
            const bool is_kinsoku = buf.kinsoku.contains(tok.codepoint);

            // Wrap before overflowing max_x, unless this char is kinsoku (line-start forbidden).
            if (pen_x > buf.margin_left && pen_x + adv > max_x) {
                if (is_kinsoku && !buf.layout.empty() && !buf.layout.back().is_ruby &&
                    buf.layout.back().y == baseline_y) {
                    // Kinsoku wrap: pull previous character down to next line with this char.
                    auto& prev = buf.layout.back();
                    bool prev_gaiji = false;
                    const int32_t prev_adv =
                        measure_advance(prev.codepoint, prev.pixel_size, prev_gaiji);
                    baseline_y += line_advance;
                    prev.x = buf.margin_left;
                    prev.y = baseline_y;
                    pen_x = buf.margin_left + prev_adv;
                } else if (!is_kinsoku) {
                    pen_x = buf.margin_left;
                    baseline_y += line_advance;
                }
            }

            PositionedGlyph pg{};
            pg.x = pen_x;
            pg.y = baseline_y;
            pg.codepoint = tok.codepoint;
            pg.pixel_size = static_cast<uint16_t>(buf.main_px);
            pg.outline_px = static_cast<uint8_t>(buf.outline_enabled ? buf.outline_main_px : 0);
            pg.reveal_order = ++reveal_idx;
            pg.is_ruby = false;
            pg.is_gaiji = is_gaiji;
            pg.gaiji_size_key = buf.main_px;
            buf.layout.push_back(pg);
            pen_x += adv;
            continue;
        }

        if (tok.kind == RichTextToken::Kind::kRuby) {
            int32_t base_total_w = 0;
            std::vector<int32_t> base_advs;
            base_advs.reserve(tok.base_cps.size());
            for (uint32_t cp : tok.base_cps) {
                bool is_g = false;
                const int32_t a = measure_advance(cp, buf.main_px, is_g);
                base_advs.push_back(a);
                base_total_w += a;
            }
            if (pen_x > buf.margin_left && pen_x + base_total_w > max_x) {
                pen_x = buf.margin_left;
                baseline_y += line_advance;
            }

            const int32_t base_start_x = pen_x;
            const uint32_t first_base_reveal = reveal_idx + 1;
            for (size_t i = 0; i < tok.base_cps.size(); ++i) {
                PositionedGlyph pg{};
                pg.x = pen_x;
                pg.y = baseline_y;
                pg.codepoint = tok.base_cps[i];
                pg.pixel_size = static_cast<uint16_t>(buf.main_px);
                pg.outline_px = static_cast<uint8_t>(buf.outline_enabled ? buf.outline_main_px : 0);
                pg.reveal_order = ++reveal_idx;
                pg.is_ruby = false;
                pg.is_gaiji = (FindGaiji(tok.base_cps[i], buf.main_px) != nullptr);
                pg.gaiji_size_key = buf.main_px;
                buf.layout.push_back(pg);
                pen_x += base_advs[i];
            }

            if (eff_ruby_px > 0 && !tok.ruby_cps.empty()) {
                int32_t ruby_total_w = 0;
                std::vector<int32_t> ruby_advs;
                ruby_advs.reserve(tok.ruby_cps.size());
                for (uint32_t rcp : tok.ruby_cps) {
                    bool is_g = false;
                    const int32_t a = measure_advance(rcp, eff_ruby_px, is_g);
                    ruby_advs.push_back(a);
                    ruby_total_w += a;
                }
                int32_t rx = base_start_x + (base_total_w - ruby_total_w) / 2;
                const int32_t ry = baseline_y - std::max(buf.main_px - 4, (buf.main_px * 9) / 10);
                for (size_t i = 0; i < tok.ruby_cps.size(); ++i) {
                    PositionedGlyph rpg{};
                    rpg.x = rx;
                    rpg.y = ry;
                    rpg.codepoint = tok.ruby_cps[i];
                    rpg.pixel_size = static_cast<uint16_t>(eff_ruby_px);
                    rpg.outline_px =
                        static_cast<uint8_t>(buf.outline_enabled ? buf.outline_ruby_px : 0);
                    rpg.reveal_order = first_base_reveal;
                    rpg.is_ruby = true;
                    buf.layout.push_back(rpg);
                    rx += ruby_advs[i];
                }
            }
        }
    }

    buf.total_reveal_steps = reveal_idx;
    buf.cursor_x = pen_x;
    buf.cursor_y = baseline_y;
}

void TextRenderer::BlitR8ToRgba(std::vector<uint8_t>& dst, int32_t dst_w, int32_t dst_h,
                                const uint8_t* src_atlas, int32_t src_stride, int32_t src_x,
                                int32_t src_y, int32_t src_w, int32_t src_h, int32_t dst_x,
                                int32_t dst_y, ColorRgba color) {
    if (src_atlas == nullptr || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) {
        return;
    }
    const int32_t x0 = std::max(0, dst_x);
    const int32_t y0 = std::max(0, dst_y);
    const int32_t x1 = std::min(dst_w, dst_x + src_w);
    const int32_t y1 = std::min(dst_h, dst_y + src_h);

    for (int32_t y = y0; y < y1; ++y) {
        const int32_t sy = src_y + (y - dst_y);
        const uint8_t* srow = src_atlas + static_cast<ptrdiff_t>(sy) * src_stride + src_x;
        uint8_t* drow = dst.data() + static_cast<size_t>(y) * static_cast<size_t>(dst_w) * 4U;
        for (int32_t x = x0; x < x1; ++x) {
            const uint32_t cov = srow[x - dst_x];
            if (cov == 0U) {
                continue;
            }
            const uint32_t sa = (cov * static_cast<uint32_t>(color.a) + 127U) / 255U;
            if (sa == 0U) {
                continue;
            }
            uint8_t* px = drow + static_cast<size_t>(x) * 4U;
            const uint32_t da = px[3];
            const uint32_t inv_sa = 255U - sa;
            const uint32_t out_a = sa + (da * inv_sa + 127U) / 255U;
            if (out_a == 0U) {
                continue;
            }
            const auto blend_ch = [&](uint32_t sc, uint32_t dc) -> uint8_t {
                const uint32_t num = sc * sa + dc * ((da * inv_sa + 127U) / 255U);
                return static_cast<uint8_t>(std::min<uint32_t>(255U, (num + out_a / 2U) / out_a));
            };
            px[0] = blend_ch(color.r, px[0]);
            px[1] = blend_ch(color.g, px[1]);
            px[2] = blend_ch(color.b, px[2]);
            px[3] = static_cast<uint8_t>(std::min<uint32_t>(255U, out_a));
        }
    }
}

void TextRenderer::RasterizeSurface(TextBuffer& buf, uint32_t reveal_limit) {
    if (buf.width <= 0 || buf.height <= 0) {
        buf.surface_dirty = false;
        buf.last_rasterized_steps = reveal_limit;
        return;
    }
    const size_t needed = static_cast<size_t>(buf.width) * static_cast<size_t>(buf.height) * 4U;
    if (buf.rgba_surface.size() != needed) {
        buf.rgba_surface.resize(needed);
    }
    std::ranges::fill(buf.rgba_surface, uint8_t{0});

    const auto atlas_stride = static_cast<int32_t>(atlas_.AtlasSize());

    // Pass 1: Drop shadow (if enabled)
    if (buf.shadow_enabled && buf.shadow_dist_px > 0) {
        for (const auto& pg : buf.layout) {
            if (pg.reveal_order > reveal_limit) {
                continue;
            }
            if (pg.is_gaiji) {
                continue;
            }
            const AtlasGlyph* g = atlas_.GetOrRasterize(pg.codepoint, pg.pixel_size, pg.outline_px);
            if (g != nullptr && g->width > 0 && g->height > 0) {
                BlitR8ToRgba(buf.rgba_surface, buf.width, buf.height, atlas_.Pixels().data(),
                             atlas_stride, g->atlas_x, g->atlas_y, g->width, g->height,
                             pg.x + g->bearing_x + buf.shadow_dist_px,
                             pg.y - g->bearing_y + buf.shadow_dist_px, buf.shadow_color);
            }
        }
    }

    // Pass 2: Outline stroke (if enabled)
    if (buf.outline_enabled) {
        for (const auto& pg : buf.layout) {
            if (pg.reveal_order > reveal_limit || pg.outline_px == 0 || pg.is_gaiji) {
                continue;
            }
            const AtlasGlyph* g = atlas_.GetOrRasterize(pg.codepoint, pg.pixel_size, pg.outline_px);
            if (g != nullptr && g->width > 0 && g->height > 0) {
                BlitR8ToRgba(buf.rgba_surface, buf.width, buf.height, atlas_.Pixels().data(),
                             atlas_stride, g->atlas_x, g->atlas_y, g->width, g->height,
                             pg.x + g->bearing_x, pg.y - g->bearing_y, buf.outline_color);
            }
        }
    }

    // Pass 3: Foreground fill (and scaled type=4 gaiji masks)
    for (const auto& pg : buf.layout) {
        if (pg.reveal_order > reveal_limit) {
            continue;
        }
        if (pg.is_gaiji) {
            if (const GaijiEntry* ge = FindGaiji(pg.codepoint, pg.gaiji_size_key)) {
                const int32_t target = std::max<int32_t>(8, pg.pixel_size);
                const int32_t dst_top = pg.y - target;
                for (int32_t dy = 0; dy < target; ++dy) {
                    const uint32_t sy =
                        (static_cast<uint32_t>(dy) * ge->height) / static_cast<uint32_t>(target);
                    for (int32_t dx = 0; dx < target; ++dx) {
                        const uint32_t sx =
                            (static_cast<uint32_t>(dx) * ge->width) / static_cast<uint32_t>(target);
                        const uint8_t m = ge->mask_r8[static_cast<size_t>(sy) * ge->width + sx];
                        if (m == 0) {
                            continue;
                        }
                        const int32_t tx = pg.x + dx;
                        const int32_t ty = dst_top + dy;
                        if (tx >= 0 && tx < buf.width && ty >= 0 && ty < buf.height) {
                            uint8_t* px =
                                buf.rgba_surface.data() +
                                (static_cast<size_t>(ty) * static_cast<size_t>(buf.width) +
                                 static_cast<size_t>(tx)) *
                                    4U;
                            px[0] = buf.fg_color.r;
                            px[1] = buf.fg_color.g;
                            px[2] = buf.fg_color.b;
                            px[3] = buf.fg_color.a;
                        }
                    }
                }
            }
            continue;
        }

        const AtlasGlyph* g = atlas_.GetOrRasterize(pg.codepoint, pg.pixel_size, 0);
        if (g != nullptr && g->width > 0 && g->height > 0) {
            BlitR8ToRgba(buf.rgba_surface, buf.width, buf.height, atlas_.Pixels().data(),
                         atlas_stride, g->atlas_x, g->atlas_y, g->width, g->height,
                         pg.x + g->bearing_x, pg.y - g->bearing_y, buf.fg_color);
        }
    }

    buf.last_rasterized_steps = reveal_limit;
    buf.surface_dirty = false;
    ++buf.surface_revision;
}

void TextRenderer::ResetForRestore() {
    for (auto& buf : buffers_) {
        const uint64_t next_rev = buf.surface_revision + 1U;
        buf = TextBuffer{};
        buf.surface_revision = next_rev;
        buf.surface_dirty = true;
    }
    palette_.clear();
}

void TextRenderer::RestoreBufferState(int32_t slot, const TextBuffer& saved) {
    if (!ValidSlot(slot)) {
        return;
    }
    auto& buf = buffers_[static_cast<size_t>(slot)];
    const uint64_t next_rev = buf.surface_revision + 1U;
    buf = saved;
    buf.layout.clear();
    buf.rgba_surface.clear();
    if (buf.width > 0 && buf.height > 0) {
        buf.rgba_surface.assign(
            static_cast<size_t>(buf.width) * static_cast<size_t>(buf.height) * 4U, 0);
    }
    if (!buf.raw_utf8.empty()) {
        RebuildLayout(buf);
    } else {
        buf.total_reveal_steps = 0;
    }
    buf.revealed_progress =
        std::clamp(saved.revealed_progress, 0.0F, static_cast<float>(buf.total_reveal_steps));
    buf.last_rasterized_steps = UINT32_MAX;
    buf.surface_dirty = true;
    buf.surface_revision = next_rev;
}

}  // namespace we
