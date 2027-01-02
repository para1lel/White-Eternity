#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "we/render/gles_renderer.h"
#include "we/render/image_decoder.h"
#include "we/render/scene_state.h"
#include "we/render/text_renderer.h"
#include "we/vfs.h"

namespace we {
namespace {

namespace fs = std::filesystem;

fs::path RepoRoot() {
    fs::path p = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        if (fs::exists(p / "AGENTS.md")) {
            return p;
        }
        if (!p.has_parent_path() || p.parent_path() == p) {
            break;
        }
        p = p.parent_path();
    }
    return fs::path("/home/dwchen/文档/White-Eternity");
}

std::shared_ptr<WepkArchive> MountPakFile(const fs::path& path) {
    if (!fs::exists(path)) {
        return nullptr;
    }
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        return nullptr;
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        return nullptr;
    }
    auto arch = std::make_shared<WepkArchive>();
    if (arch->MountFromFd(fd, 0, static_cast<uint64_t>(st.st_size), true) != StatusCode::kOk) {
        return nullptr;
    }
    return arch;
}

std::vector<uint8_t> ReadFileBytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        return {};
    }
    const auto sz = in.tellg();
    if (sz <= 0) {
        return {};
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    in.read(reinterpret_cast<char*>(buf.data()), sz);
    return buf;
}

fs::path FindLxgwFont() {
    if (const char* env = std::getenv("LXGW_WENKAI_FONT_DIR")) {
        fs::path p = fs::path(env) / "LXGWWenKai-Regular.ttf";
        if (fs::exists(p)) {
            return p;
        }
    }
    return {};
}

TEST(RenderViewportTest, AspectFitHandlesXiaomi20By9And4By3) {
    // Xiaomi 2400x1080 (20:9) -> 1920x1080 centered with 240px pillarboxes
    const ViewportFit xiaomi = ComputeAspectFitViewport(2400, 1080);
    EXPECT_EQ(xiaomi.width, 1920);
    EXPECT_EQ(xiaomi.height, 1080);
    EXPECT_EQ(xiaomi.x, 240);
    EXPECT_EQ(xiaomi.y, 0);

    // Native 16:9
    const ViewportFit fhd = ComputeAspectFitViewport(1920, 1080);
    EXPECT_EQ(fhd.width, 1920);
    EXPECT_EQ(fhd.height, 1080);
    EXPECT_EQ(fhd.x, 0);
    EXPECT_EQ(fhd.y, 0);

    // 4:3 tablet 2048x1536 -> letterbox top/bottom
    const ViewportFit tablet = ComputeAspectFitViewport(2048, 1536);
    EXPECT_EQ(tablet.width, 2048);
    EXPECT_EQ(tablet.height, 1152);
    EXPECT_EQ(tablet.x, 0);
    EXPECT_EQ(tablet.y, 192);
}

TEST(ImageLruCacheTest, EvictsLeastRecentlyUsedWithinBudget) {
    ImageLruCache cache(100);  // 100-byte budget
    auto make_img = [](uint8_t fill) {
        auto img = std::make_shared<DecodedImage>();
        img->width = 5;
        img->height = 2;
        img->format = PixelFormat::kRgba8;
        img->pixels.assign(40, fill);  // 40 bytes each
        return img;
    };

    cache.Put("a", 0, make_img(1));
    cache.Put("b", 0, make_img(2));
    EXPECT_EQ(cache.EntryCount(), 2U);
    EXPECT_EQ(cache.CurrentBytes(), 80U);

    // Touch "a" so "b" becomes LRU
    ASSERT_NE(cache.Find("a", 0), nullptr);
    EXPECT_EQ(cache.HitCount(), 1U);

    // Inserting "c" (40 B) must evict "b", keeping "a" and "c"
    cache.Put("c", 0, make_img(3));
    EXPECT_EQ(cache.EntryCount(), 2U);
    EXPECT_NE(cache.Find("a", 0), nullptr);
    EXPECT_EQ(cache.Find("b", 0), nullptr);
    EXPECT_NE(cache.Find("c", 0), nullptr);

    cache.TrimToBytes(40);
    EXPECT_LE(cache.CurrentBytes(), 40U);
    cache.Clear();
    EXPECT_EQ(cache.EntryCount(), 0U);
    EXPECT_EQ(cache.CurrentBytes(), 0U);
}

TEST(ImageDecoderRealPaksTest, DecodeRealGraphicsAndPatchOverride) {
    const fs::path assets = RepoRoot() / "build_assets";
    auto ui_pak = MountPakFile(assets / "graphics" / "graphics_ui.pak");
    auto bs_pak = MountPakFile(assets / "graphics" / "graphics_bs.pak");
    auto cg_pak = MountPakFile(assets / "graphics" / "graphics_cg.pak");
    auto patch_pak = MountPakFile(assets / "patch" / "patch.pak");
    if (!ui_pak || !bs_pak || !cg_pak || !patch_pak) {
        GTEST_SKIP() << "build_assets packs not present; skipping real-asset decode test";
    }

    // 1. Verify patch.pak (priority 1) overrides graphics_ui.pak (priority 2) for graph/opt_sheet1
    LayeredVfs base_only;
    base_only.AddArchive(2, ui_pak);
    auto base_asset = base_only.Open("graph/opt_sheet1");
    ASSERT_TRUE(base_asset.has_value());
    auto base_img = DecodeAssetImage(*base_asset);
    ASSERT_TRUE(base_img.has_value());
    EXPECT_EQ(base_img->width, 1920U);
    EXPECT_EQ(base_img->height, 1080U);

    LayeredVfs layered;
    layered.AddArchive(1, patch_pak);
    layered.AddArchive(2, ui_pak);
    layered.AddArchive(2, bs_pak);
    layered.AddArchive(2, cg_pak);

    auto patched_asset = layered.Open("graph/opt_sheet1");
    ASSERT_TRUE(patched_asset.has_value());
    auto patched_img = DecodeAssetImage(*patched_asset);
    ASSERT_TRUE(patched_img.has_value());
    EXPECT_EQ(patched_img->width, 1920U);
    EXPECT_EQ(patched_img->height, 1080U);
    EXPECT_NE(base_img->pixels, patched_img->pixels);  // Localized Chinese sheet differs from JP!

    // 2. Verify kZstdR8 type=3 dissolve mask (1920x1080) & type=4 gaiji mask (binary 0/1)
    auto diss_asset = layered.Open("graph/diss00");
    ASSERT_TRUE(diss_asset.has_value());
    auto diss_img = DecodeAssetImage(*diss_asset);
    ASSERT_TRUE(diss_img.has_value());
    EXPECT_EQ(diss_img->format, PixelFormat::kR8);
    EXPECT_EQ(diss_img->width, 1920U);
    EXPECT_EQ(diss_img->height, 1080U);
    EXPECT_EQ(diss_img->pixels.size(), 1920U * 1080U);

    auto gaiji_asset = layered.Open("graph/gaiji_ase");
    ASSERT_TRUE(gaiji_asset.has_value());
    auto gaiji_img = DecodeAssetImage(*gaiji_asset);
    ASSERT_TRUE(gaiji_img.has_value());
    EXPECT_EQ(gaiji_img->format, PixelFormat::kR8);
    EXPECT_EQ(gaiji_img->nvsg_type, static_cast<uint8_t>(NvsgType::kBinaryGaijiMask));
    EXPECT_EQ(gaiji_img->width, 156U);
    EXPECT_EQ(gaiji_img->height, 156U);

    // 3. Verify kWebPMultiFrame on-demand slice decode (frame 0 & last frame)
    // Raw CP932 key: "graph_bs/CHR_アルビレオ_基_乗り_表情" (contains CP932 trail bytes 0x41..0x5A)
    const std::string mf_key(
        "graph_bs/CHR_"
        "\x83\x41\x83\x8b\x83\x72\x83\x8c\x83\x49_\x8a\xee_\x8f\xe6\x82\xe8_\x95\x5c\x8f\xee");
    auto mf_asset = layered.Open(mf_key);
    ASSERT_TRUE(mf_asset.has_value());
    EXPECT_EQ(mf_asset->entry.codec, WepkCodec::kWebPMultiFrame);
    ASSERT_GE(mf_asset->entry.frame_count, 2U);

    auto f0 = DecodeAssetImage(*mf_asset, 0);
    auto flast =
        DecodeAssetImage(*mf_asset, static_cast<uint16_t>(mf_asset->entry.frame_count - 1));
    ASSERT_TRUE(f0.has_value());
    ASSERT_TRUE(flast.has_value());
    EXPECT_EQ(f0->width, mf_asset->entry.width);
    EXPECT_EQ(f0->height, mf_asset->entry.height);
    EXPECT_EQ(flast->width, mf_asset->entry.width);
    EXPECT_EQ(flast->height, mf_asset->entry.height);
    EXPECT_NE(f0->pixels, flast->pixels);

    // 4. Verify full 4K (3840x2160) CG decode from graphics_cg.pak
    auto cg_asset = layered.Open("graph_vis/ICHIKA_e01a1");
    ASSERT_TRUE(cg_asset.has_value());
    auto cg_img = DecodeAssetImage(*cg_asset);
    ASSERT_TRUE(cg_img.has_value());
    EXPECT_EQ(cg_img->width, 3840U);
    EXPECT_EQ(cg_img->height, 2160U);
    EXPECT_EQ(cg_img->pixels.size(), 3840U * 2160U * 4U);
}

TEST(TextRendererTest, LxgwWenKaiRichTextRubyKinsokuGaijiAndTypewriter) {
    const fs::path font_path = FindLxgwFont();
    if (font_path.empty()) {
        GTEST_SKIP() << "LXGW_WENKAI_FONT_DIR not set; skipping FreeType font test";
    }
    auto ttf = ReadFileBytes(font_path);
    ASSERT_FALSE(ttf.empty());

    TextRenderer tr;
    ASSERT_TRUE(tr.LoadFontFromMemory(std::move(ttf)));
    EXPECT_EQ(tr.TextFontName(0), "LXGW WenKai");

    // Register a synthetic 16x16 binary gaiji mask for '汗' (U+6C57)
    DecodedImage gaiji_mask;
    gaiji_mask.width = 16;
    gaiji_mask.height = 16;
    gaiji_mask.format = PixelFormat::kR8;
    gaiji_mask.nvsg_type = static_cast<uint8_t>(NvsgType::kBinaryGaijiMask);
    gaiji_mask.pixels.assign(16U * 16U, 1);
    size_t gpos = 0;
    const uint32_t gaiji_cp = NextUtf8Codepoint("汗", gpos);
    tr.RegisterGaiji(gaiji_cp, 36, gaiji_mask);

    tr.SetPaletteColor(0, ColorRgba{255, 255, 255, 255});
    tr.SetPaletteColor(1, ColorRgba{16, 24, 48, 255});
    tr.TextBuff(0, 600, 240);
    tr.TextSize(0, 36, 16);
    tr.TextOutSize(0, 2, 1);
    tr.TextShadowDist(0, 2);
    tr.TextColor(0, 0, 1, 1);
    tr.TextSpeed(0, 50);  // 50 ms/char (20 chars/sec)
    tr.TextSuspendChr(0, "。、」");

    tr.TextPrint(0, "星辰[ｒｕｎｅ|能力]汗~第二行。");
    EXPECT_TRUE(tr.TextTest(0));
    EXPECT_TRUE(tr.HasActiveReveals());

    const TextBuffer* tb = tr.GetBuffer(0);
    ASSERT_NE(tb, nullptr);
    ASSERT_FALSE(tb->layout.empty());
    // Immediately reveals >= 1 glyph on the frame TextPrint is called (zero blank-box flash!)
    EXPECT_GE(tb->revealed_progress, 1.0F);

    // Check ruby positioned above base & newline advances Y & gaiji flagged
    bool found_ruby = false;
    bool found_gaiji = false;
    int32_t min_y = 100000;
    int32_t max_y = -100000;
    int32_t ruby_y = 100000;
    int32_t base_y = 0;
    for (const auto& pg : tb->layout) {
        if (pg.is_ruby) {
            found_ruby = true;
            ruby_y = std::min(ruby_y, pg.y);
        } else {
            min_y = std::min(min_y, pg.y);
            max_y = std::max(max_y, pg.y);
            if (pg.codepoint == 0x80FDU) {  // '能'
                base_y = pg.y;
            }
        }
        if (pg.is_gaiji) {
            found_gaiji = true;
        }
    }
    EXPECT_TRUE(found_ruby);
    EXPECT_TRUE(found_gaiji);
    EXPECT_LT(ruby_y, base_y);
    EXPECT_GT(max_y, min_y);  // '~' forced second line!

    // Advance typewriter halfway, then finish
    EXPECT_TRUE(tr.Tick(200));  // ~4 chars revealed
    EXPECT_TRUE(tr.TextTest(0));
    EXPECT_TRUE(tr.Tick(2000));
    EXPECT_FALSE(tr.TextTest(0));
    EXPECT_FALSE(tr.HasActiveReveals());

    // Prepare RGBA surface and verify non-transparent pixels were rasterized
    const TextBuffer* rendered = tr.PrepareSurface(0);
    ASSERT_NE(rendered, nullptr);
    size_t non_empty_px = 0;
    for (size_t i = 3; i < rendered->rgba_surface.size(); i += 4U) {
        if (rendered->rgba_surface[i] > 0) {
            ++non_empty_px;
        }
    }
    EXPECT_GT(non_empty_px, 500U);

    // Kinsoku check: narrow width forces wrap right before '。'; '。' must not start at margin_left
    tr.TextBuff(1, 120, 200);
    tr.TextSize(1, 36, 0);
    tr.TextSpeed(1, 0);
    tr.TextSuspendChr(1, "。");
    tr.TextPrint(1, "一二三。");
    const TextBuffer* kb = tr.GetBuffer(1);
    ASSERT_NE(kb, nullptr);
    for (const auto& pg : kb->layout) {
        if (pg.codepoint == 0x3002U) {  // '。'
            EXPECT_GT(pg.x, kb->margin_left);
        }
    }

    // Option preview box check (390x80, no ruby): 2 wrapped lines must fit cleanly inside 80px
    tr.TextBuff(2, 390, 80);
    tr.TextSize(2, 24, 12);
    tr.TextSpace(2, 0, 5);
    tr.TextSpeed(2, 0);
    tr.TextPrint(2, "能在柔软的雪上，随兴走到哪儿都好。");
    const TextBuffer* opt_tb = tr.GetBuffer(2);
    ASSERT_NE(opt_tb, nullptr);
    int32_t opt_min_y = 1000;
    int32_t opt_max_y = 0;
    for (const auto& pg : opt_tb->layout) {
        opt_min_y = std::min(opt_min_y, pg.y);
        opt_max_y = std::max(opt_max_y, pg.y);
    }
    EXPECT_GT(opt_max_y, opt_min_y);  // Wrapped to 2 lines
    EXPECT_LT(opt_max_y, 75);         // Both lines fit well inside 80px height!

    // #156 & #173 dialogue name-to-body pixel bounding-box check (exact Base & FD HCB parameters):
    // Name: prim 552 y=852, slot 8, 450x162, main_px=37, ruby_px=0, outline=7, shadow=5
    // Body: prim 551 y=880, slot 3, 1380x202, main_px=42, ruby_px=19, outline=5/4, shadow=5,
    //       TextFormat(slot, -4, -5, 56, 56, -4, -2)
    auto find_alpha_y_bounds = [](const TextBuffer& buf, int32_t y_min_row,
                                  int32_t y_max_row) -> std::pair<int32_t, int32_t> {
        int32_t top = buf.height;
        int32_t bot = -1;
        const int32_t y0 = std::max(0, y_min_row);
        const int32_t y1 = std::min(buf.height, y_max_row);
        for (int32_t y = y0; y < y1; ++y) {
            const uint8_t* row = buf.rgba_surface.data() +
                                 static_cast<size_t>(y) * static_cast<size_t>(buf.width) * 4U;
            for (int32_t x = 0; x < buf.width; ++x) {
                if (row[static_cast<size_t>(x) * 4U + 3U] > 0U) {
                    top = std::min(top, y);
                    bot = std::max(bot, y);
                    break;
                }
            }
        }
        return {top, bot};
    };

    tr.TextBuff(8, 450, 162);
    tr.TextSize(8, 37, 0);
    tr.TextOutSize(8, 7, 4);
    tr.TextShadowDist(8, 5);
    tr.TextColor(8, 0, 1, 1);
    tr.TextFormat(8, -4, 0, 0, 0, 0, 0);
    tr.TextSpeed(8, 0);
    tr.TextClear(8);
    tr.TextPrint(8, "叶月");
    const TextBuffer* name_tb = tr.PrepareSurface(8);
    ASSERT_NE(name_tb, nullptr);
    const auto [name_local_top, name_local_bot] = find_alpha_y_bounds(*name_tb, 0, name_tb->height);
    ASSERT_GE(name_local_bot, name_local_top);
    const int32_t name_world_px_bot = 852 + name_local_bot;

    tr.TextBuff(3, 1380, 202);
    tr.TextSize(3, 42, 19);
    tr.TextOutSize(3, 5, 4);
    tr.TextShadowDist(3, 5);
    tr.TextColor(3, 0, 1, 1);
    tr.TextFormat(3, -4, -5, 56, 56, -4, -2);
    tr.TextSpeed(3, 0);

    // Simulate HCB 0x05c943 fast-forward shout/whisper/reset sequence passing ruby_px=0 (Null):
    // MUST preserve ruby_px=19 and NEVER collapse top_band onto speaker name!
    tr.TextSize(3, 64, 0);
    EXPECT_EQ(tr.GetBuffer(3)->ruby_px, 19);
    tr.TextClear(3);
    tr.TextPrint(3, "「大喊！」");
    const TextBuffer* shout_tb = tr.PrepareSurface(3);
    ASSERT_NE(shout_tb, nullptr);
    const auto [shout_top, shout_bot] = find_alpha_y_bounds(*shout_tb, 0, shout_tb->height);
    ASSERT_GE(shout_bot, shout_top);
    EXPECT_GT(880 + shout_top, name_world_px_bot);  // Zero overlap even when shouting (64px)!

    tr.TextSize(3, 21, 0);
    tr.TextClear(3);
    tr.TextPrint(3, "「小声……」");
    const TextBuffer* whisper_tb = tr.PrepareSurface(3);
    ASSERT_NE(whisper_tb, nullptr);
    const auto [whisper_top, whisper_bot] = find_alpha_y_bounds(*whisper_tb, 0, whisper_tb->height);
    ASSERT_GE(whisper_bot, whisper_top);
    EXPECT_GT(880 + whisper_top, name_world_px_bot);  // Zero overlap even when whispering (21px)!

    // Reset back to normal 42px with ruby_px=0 (Null) — exact HCB 0x05ca2f sequence!
    tr.TextSize(3, 42, 0);
    EXPECT_EQ(tr.GetBuffer(3)->ruby_px, 19);
    tr.TextClear(3);
    tr.TextPrint(3, "「第一行对话内容」~「第二行对话内容」~「第三行对话内容」");
    const TextBuffer* body_tb = tr.PrepareSurface(3);
    ASSERT_NE(body_tb, nullptr);
    ASSERT_FALSE(body_tb->layout.empty());

    const auto [body_local_top, body_local_bot] = find_alpha_y_bounds(*body_tb, 0, body_tb->height);
    ASSERT_GE(body_local_bot, body_local_top);
    EXPECT_GT(880 + body_local_top,
              name_world_px_bot);    // ZERO pixel overlap (incl. outline+shadow)!
    EXPECT_LT(body_local_bot, 201);  // 3 full lines + shadow fit inside 202px!

    // Verify plain line pitch == 56 px & name-to-body gap matches internal spacing cleanly
    int32_t line1_y = body_tb->layout.front().y;
    int32_t line2_y = 0;
    int32_t line3_y = 0;
    for (const auto& pg : body_tb->layout) {
        if (pg.y > line1_y && line2_y == 0) {
            line2_y = pg.y;
        } else if (line2_y > 0 && pg.y > line2_y && line3_y == 0) {
            line3_y = pg.y;
        }
    }
    ASSERT_GT(line2_y, line1_y);
    ASSERT_GT(line3_y, line2_y);
    EXPECT_EQ(line2_y - line1_y, 56);
    EXPECT_EQ(line3_y - line2_y, 56);

    // Line 1 with [ruby|base] directly under speaker name: ZERO pixel overlap incl. ruby outline!
    tr.TextClear(3);
    tr.TextPrint(3, "[ｅｌｆｉｎ|能力者]和[ｒｕｎｅ|能力]~第二行内容");
    const TextBuffer* ruby_tb = tr.PrepareSurface(3);
    ASSERT_NE(ruby_tb, nullptr);
    const auto [ruby_local_top, ruby_local_bot] = find_alpha_y_bounds(*ruby_tb, 0, ruby_tb->height);
    ASSERT_GE(ruby_local_bot, ruby_local_top);
    EXPECT_GT(880 + ruby_local_top, name_world_px_bot);  // ZERO overlap even on Line 1 ruby!
    EXPECT_LT(ruby_local_bot, 201);

    // Backlog TextFormat(..., p4=5, ...) must NOT trigger dialogue format_line_pitch!
    tr.TextBuff(4, 1000, 120);
    tr.TextSize(4, 34, 0);
    tr.TextFormat(4, -4, 6, 5, 5, -2, -2);
    EXPECT_EQ(tr.GetBuffer(4)->format_line_pitch, 0);
}

TEST(SceneStateTest, HierarchyMotionsDissolveSnowAndIdleSleepTracking) {
    SceneState scene;
    EXPECT_FALSE(scene.HasActiveAnimations());

    // Palette + parent group attached to root 0 + child tile + movie slot #292 + detached prim
    scene.ColorSet(10, ColorRgba{64, 128, 255, 255});
    scene.PrimSetXY(10, 100, 50);
    scene.PrimSetAlpha(10, 200);
    scene.PrimGroupIn(10, 0);
    scene.PrimSetTile(11, 10, 20, 30, 400, 200);
    scene.PrimGroupIn(11, 10);
    scene.PrimSetBlend(11, BlendMode::kAdditive);

    // Prim #292 movie slot attached to root 0 with Z=3600 & RS=4000 (1.11x overscan)
    scene.PrimSetSprt(292, kMovieSpriteSlot, 0, 0);
    scene.PrimSetWH(292, 1920, 1080);
    scene.PrimSetZ(292, 3600);
    scene.PrimSetRS(292, 0, 4000);
    scene.PrimGroupIn(292, 0);

    // Prim #252 attached to root 0 with Z=1000 -> must render at exact 1.0x neutral plane
    scene.PrimSetTile(252, 10, 0, 0, 100, 100);
    scene.PrimSetZ(252, 1000);
    scene.PrimGroupIn(252, 0);

    // Prim #500 is NOT attached to root 0 (detached) -> MUST NOT appear in BuildDrawList()!
    scene.PrimSetTile(500, 10, 0, 0, 1920, 1080);

    auto list = scene.BuildDrawList();
    ASSERT_EQ(list.size(), 3U);
    EXPECT_EQ(list[0].prim_id, 11);
    EXPECT_FLOAT_EQ(list[0].x, 120.0F);
    EXPECT_FLOAT_EQ(list[0].y, 80.0F);
    EXPECT_NEAR(list[0].alpha, 200.0F / 255.0F, 0.01F);
    EXPECT_EQ(list[0].blend, BlendMode::kAdditive);
    EXPECT_EQ(list[1].prim_id, 292);
    EXPECT_TRUE(list[1].is_movie_slot);
    EXPECT_NEAR(list[1].scale_x, 4000.0F / 3600.0F, 0.001F);
    EXPECT_EQ(list[2].prim_id, 252);
    EXPECT_FLOAT_EQ(list[2].scale_x, 1.0F);
    EXPECT_FLOAT_EQ(list[2].scale_y, 1.0F);

    // Detaching prim 252 via PrimGroupOut removes it from root 0 draw list
    scene.PrimGroupOut(252);
    EXPECT_EQ(scene.BuildDrawList().size(), 2U);

    // #160 PrimExitGroup(796) attaches exit/confirm dialog group onto root 0 preserving children!
    scene.PrimSetTile(798, 10, 710, 440, 500, 200);
    scene.PrimGroupIn(798, 796);
    scene.PrimExitGroup(796);
    const auto exit_list = scene.BuildDrawList();
    ASSERT_EQ(exit_list.size(), 3U);
    EXPECT_EQ(exit_list.back().prim_id, 798);
    EXPECT_TRUE(scene.PrimHit(796, false, 800, 500));
    scene.PrimGroupOut(796);
    scene.PrimSetNull(796);
    EXPECT_EQ(scene.BuildDrawList().size(), 2U);

    // #213 OP movie_01.mp4 regression: PrimSetNull(0) (called by HCB z-order helper 0x040d47
    // immediately after PrimGroupIn(292, 0)) MUST preserve root 0's children so prim 292 stays
    // attached and visible in BuildDrawList()!
    scene.PrimSetNull(0);
    scene.PrimGroupIn(774, 0);
    const auto post_null0 = scene.BuildDrawList();
    ASSERT_EQ(post_null0.size(), 2U);
    EXPECT_EQ(post_null0[1].prim_id, 292);
    EXPECT_TRUE(post_null0[1].is_movie_slot);
    scene.PrimGroupOut(774);
    scene.PrimSetNull(774);

    // Capture software thumbnail (160x90) and verify blue tile pixels appear
    auto thumb = scene.CaptureThumbnail(160, 90);
    EXPECT_EQ(thumb.width, 160U);
    EXPECT_EQ(thumb.height, 90U);
    ASSERT_EQ(thumb.rgba.size(), 160U * 90U * 4U);
    size_t blue_pixels = 0;
    for (size_t i = 0; i < thumb.rgba.size(); i += 4U) {
        if (thumb.rgba[i + 2] > 100) {
            ++blue_pixels;
        }
    }
    EXPECT_GT(blue_pixels, 20U);

    // GraphLoadRgba uploads SaveData(13) thumbnail RGBA into a graph slot with unique monotonic
    // cache keys so overwriting a save slot invalidates any cached GPU texture!
    scene.GraphLoadRgba(1700, static_cast<int32_t>(thumb.width), static_cast<int32_t>(thumb.height),
                        thumb.rgba);
    ASSERT_NE(scene.GetGraphSlot(1700), nullptr);
    ASSERT_NE(scene.GetGraphSlot(1700)->image, nullptr);
    EXPECT_EQ(scene.GetGraphSlot(1700)->image->width, 160U);
    EXPECT_EQ(scene.GetGraphSlot(1700)->image->height, 90U);
    EXPECT_EQ(scene.GetGraphSlot(1700)->image->pixels, thumb.rgba);
    const std::string key_v1 = scene.GetGraphSlot(1700)->canonical_key;
    scene.GraphLoadRgba(1700, static_cast<int32_t>(thumb.width), static_cast<int32_t>(thumb.height),
                        thumb.rgba);
    EXPECT_NE(scene.GetGraphSlot(1700)->canonical_key, key_v1);
    scene.GraphLoadRgba(1700, 0, 0, {});
    EXPECT_EQ(scene.GetGraphSlot(1700), nullptr);

    // Start MotionMove + MotionAlpha -> HasActiveAnimations() == true
    scene.MotionMove(11, 0, 0, 200, 100, 500, 0, 0);
    scene.MotionAlpha(11, 0, 255, 500, 0, 0);
    EXPECT_TRUE(scene.HasActiveAnimations());
    EXPECT_TRUE(scene.MotionMoveTest(11));

    scene.TickAnimations(250);
    EXPECT_EQ(scene.GetPrimitive(11)->x, 100);
    EXPECT_EQ(scene.GetPrimitive(11)->y, 50);
    EXPECT_TRUE(scene.HasActiveAnimations());

    // Negative dt_ms = Ctrl fast-forward skip completes motions immediately!
    scene.TickAnimations(-1);
    EXPECT_EQ(scene.GetPrimitive(11)->x, 200);
    EXPECT_EQ(scene.GetPrimitive(11)->y, 100);
    EXPECT_EQ(scene.GetPrimitive(11)->alpha, 255);
    EXPECT_FALSE(scene.MotionMoveTest(11));
    EXPECT_FALSE(scene.HasActiveAnimations());

    // Dissolve lifecycle: mode 6 crossfade + mode 3 -> mode 1 held curtain -> mode 2 fade-out!
    DissolveParams dp;
    dp.duration_ms = 400;
    scene.DissolveStart(dp);
    EXPECT_TRUE(scene.IsDissolveActive());
    EXPECT_TRUE(scene.HasActiveAnimations());
    scene.TickAnimations(200);
    EXPECT_NEAR(scene.Dissolve().progress, 0.5F, 0.01F);
    scene.TickAnimations(250);
    EXPECT_FALSE(scene.IsDissolveActive());
    EXPECT_EQ(scene.Dissolve().mode, 0);
    EXPECT_FALSE(scene.HasActiveAnimations());

    // Mode 3 (fade to color curtain) -> holds at mode 1 (solid curtain, non-blocking!) -> mode 2!
    scene.ColorSet(1, ColorRgba{0, 0, 0, 255});
    DissolveParams dp_curtain;
    dp_curtain.type = 3;
    dp_curtain.duration_ms = 300;
    dp_curtain.p3 = 1;
    scene.DissolveStart(dp_curtain);
    EXPECT_EQ(scene.Dissolve().mode, 3);
    EXPECT_TRUE(scene.IsDissolveActive());
    scene.TickAnimations(300);
    EXPECT_EQ(scene.Dissolve().mode, 1);     // Held solid curtain at alpha 1.0!
    EXPECT_FALSE(scene.IsDissolveActive());  // mode 1 does NOT block DissolveWait!
    EXPECT_FALSE(scene.HasActiveAnimations());
    DissolveParams dp_open;
    dp_open.type = 2;
    dp_open.duration_ms = 300;
    scene.DissolveStart(dp_open);
    EXPECT_EQ(scene.Dissolve().mode, 2);
    EXPECT_TRUE(scene.IsDissolveActive());
    scene.TickAnimations(300);
    EXPECT_EQ(scene.Dissolve().mode, 0);
    EXPECT_FALSE(scene.IsDissolveActive());

    // Snow particle lifecycle (matching HCB Snow(18): p3=graph_slot=1572, p4=flake_w=22, p10=75)
    SnowParams sp;
    sp.snow_id = 0;
    sp.count = 40;
    sp.p3 = 1572;
    sp.p4 = 22;
    sp.p10 = 75;
    scene.SnowConfigure(sp);
    scene.SnowStart(0, 100);
    EXPECT_TRUE(scene.HasActiveAnimations());
    EXPECT_LE(scene.SnowLayer(0).particles[0].size, 64.0F);
    const float y0 = scene.SnowLayer(0).particles[0].y;
    scene.TickAnimations(100);
    EXPECT_NE(scene.SnowLayer(0).particles[0].y, y0);
    scene.SnowStop(0, 0);
    EXPECT_FALSE(scene.HasActiveAnimations());

    // V3D Camera motion
    scene.V3DMotion(50, -30, 100, 200, 0, 0);
    EXPECT_TRUE(scene.V3DMotionTest());
    EXPECT_TRUE(scene.HasActiveAnimations());
    scene.TickAnimations(250);
    EXPECT_FALSE(scene.V3DMotionTest());
    EXPECT_FLOAT_EQ(scene.Camera().x, 50.0F);

    // Clear redraw flag -> scene is completely static, ready for 0 FPS ALooper LTPO sleep!
    scene.ClearRedrawFlag();
    EXPECT_FALSE(scene.HasActiveAnimations());
    EXPECT_FALSE(scene.NeedsRedraw());

    // PrimHit test: tile #11 is at (100+200, 50+100) = (300, 150) with size (400, 200) inside
    // group #10
    EXPECT_TRUE(scene.PrimHit(11, false, 350, 200));
    EXPECT_FALSE(scene.PrimHit(11, false, 10, 10));
    EXPECT_FALSE(scene.PrimHit(500, false, 500, 500));  // Detached prim never hits
    EXPECT_FALSE(scene.PrimHit(11, false, -1, -1));     // Cursor outside screen

    // PrimKind::kGroup (#10) recursively hit-tests children (#11)
    EXPECT_TRUE(scene.PrimHit(10, false, 350, 200));
    EXPECT_FALSE(scene.PrimHit(10, false, 10, 10));

    // ignore_self_draw=true hits hidden prim #11 when ancestor group #10 is visible
    scene.PrimSetDraw(11, false);
    EXPECT_FALSE(scene.PrimHit(11, false, 350, 200));
    EXPECT_TRUE(scene.PrimHit(11, true, 350, 200));
    // Hidden ancestor group #10 still blocks hit even when ignore_self_draw=true
    scene.PrimSetDraw(10, false);
    EXPECT_FALSE(scene.PrimHit(11, true, 350, 200));
    scene.PrimSetDraw(10, true);
    scene.PrimSetDraw(11, true);

    // Motion* kMotionKeepCurrent preserves current prim value & MotionMoveS2 uses (from_sx, to_sx,
    // from_sy, to_sy)
    scene.PrimSetAlpha(11, 200);
    scene.MotionAlpha(11, kMotionKeepCurrent, 0, 200, 0, 0);
    scene.TickAnimations(100);
    EXPECT_EQ(scene.GetPrimitive(11)->alpha, 100);  // Faded 200 -> 100, NOT 0 -> 0!
    scene.TickAnimations(-1);
    EXPECT_EQ(scene.GetPrimitive(11)->alpha, 0);

    scene.PrimSetRS2(11, 0, 1000, 1000);
    scene.MotionMoveS2(11, kMotionKeepCurrent, 2000, kMotionKeepCurrent, 1500, 200, 1, 0);
    scene.TickAnimations(100);
    EXPECT_EQ(scene.GetPrimitive(11)->scale_x_1000, 1500);
    EXPECT_EQ(scene.GetPrimitive(11)->scale_y_1000, 1250);
    scene.TickAnimations(-1);
    EXPECT_EQ(scene.GetPrimitive(11)->scale_x_1000, 2000);
    EXPECT_EQ(scene.GetPrimitive(11)->scale_y_1000, 1500);

    // #120 regression: ignore_skip=1 (True in HCB) MUST finish one-shot and NEVER loop/oscillate,
    // AND ease=3 is quad ease-out (System Menu circles MotionMove(..., 3, True) & EF_e08
    // MotionMoveS2)!
    scene.PrimSetXY(11, 0, 81);
    scene.MotionMove(11, kMotionKeepCurrent, 81, 0, 0, 200, 3, 1);
    // Negative Ctrl-skip dt with ignore_skip=1 advances normally (+100ms), NOT instant finish:
    scene.TickAnimations(-100);
    EXPECT_TRUE(scene.MotionMoveTest(11));
    // Quad ease-out at t=0.5: e = 1 - (0.5)^2 = 0.75 -> y = round(81 * 0.25) = 20
    EXPECT_EQ(scene.GetPrimitive(11)->y, 20);
    // Completing duration MUST stop cleanly at y=0 and stay inactive on further ticks (NO bounce!):
    scene.TickAnimations(100);
    EXPECT_FALSE(scene.MotionMoveTest(11));
    EXPECT_EQ(scene.GetPrimitive(11)->y, 0);
    scene.TickAnimations(500);
    EXPECT_FALSE(scene.MotionMoveTest(11));
    EXPECT_EQ(scene.GetPrimitive(11)->y, 0);

    // MotionAlpha type=1 holds from_a until completion then snaps to to_a (exe 0x42290c)
    scene.PrimSetAlpha(11, 255);
    scene.MotionAlpha(11, 255, 0, 200, 1, 1);
    scene.TickAnimations(100);
    EXPECT_TRUE(scene.MotionAlphaTest(11));
    EXPECT_EQ(scene.GetPrimitive(11)->alpha, 255);
    scene.TickAnimations(100);
    EXPECT_FALSE(scene.MotionAlphaTest(11));
    EXPECT_EQ(scene.GetPrimitive(11)->alpha, 0);

    // MotionMoveS2 ignores out-of-range scale values (<100 or >10000) per exe 0x43b001
    scene.PrimSetRS2(11, 0, 1000, 1000);
    scene.MotionMoveS2(11, 0, 1100, 50, 20000, 200, 1, 1);
    scene.TickAnimations(200);
    EXPECT_FALSE(scene.MotionMoveS2Test(11));
    EXPECT_EQ(scene.GetPrimitive(11)->scale_x_1000, 1100);
    EXPECT_EQ(scene.GetPrimitive(11)->scale_y_1000, 1000);  // Out-of-range kept current 1000!

    // MotionAnim play-once (mode=2) & append (kMotionKeepCurrent) swaps slot_id and terminates
    // cleanly
    scene.PrimSetSprt(11, 100, 0, 0);
    scene.MotionAnim(11, 101, 50, 2);
    scene.MotionAnim(11, 102, 50, kMotionKeepCurrent);
    EXPECT_TRUE(scene.MotionAnimTest(11));
    EXPECT_EQ(scene.GetPrimitive(11)->slot_id, 101);
    scene.TickAnimations(50);
    EXPECT_TRUE(scene.MotionAnimTest(11));
    EXPECT_EQ(scene.GetPrimitive(11)->slot_id, 102);
    scene.TickAnimations(50);
    EXPECT_FALSE(scene.MotionAnimTest(11));
    EXPECT_EQ(scene.GetPrimitive(11)->slot_id, 102);
    scene.PrimSetTile(11, 10, 200, 100, 400, 200);

    // #198 regression: HIDE runs PrimSetRS(191, 0, Null) -> kMotionKeepCurrent MUST preserve
    // existing scale=1000 on scene root group 191 (never zeroing BG/sprites to 0x0!), and
    // PrimSetXY/WH/UV/OP/RS2/Z MUST preserve any omitted kMotionKeepCurrent component!
    scene.PrimGroupIn(191, 0);
    scene.PrimSetTile(192, 10, 0, 0, 1920, 1080);
    scene.PrimGroupIn(192, 191);
    scene.PrimSetRS(191, 150, 1000);
    scene.PrimSetRS(191, 0, kMotionKeepCurrent);
    EXPECT_EQ(scene.GetPrimitive(191)->rot_deg10, 0);
    EXPECT_EQ(scene.GetPrimitive(191)->scale_x_1000, 1000);
    EXPECT_EQ(scene.GetPrimitive(191)->scale_y_1000, 1000);
    scene.PrimSetRS(191, kMotionKeepCurrent, 1250);
    EXPECT_EQ(scene.GetPrimitive(191)->rot_deg10, 0);
    EXPECT_EQ(scene.GetPrimitive(191)->scale_x_1000, 1250);
    EXPECT_EQ(scene.GetPrimitive(191)->scale_y_1000, 1250);
    scene.PrimSetRS2(191, kMotionKeepCurrent, 1000, kMotionKeepCurrent);
    EXPECT_EQ(scene.GetPrimitive(191)->scale_x_1000, 1000);
    EXPECT_EQ(scene.GetPrimitive(191)->scale_y_1000, 1250);
    scene.PrimSetXY(192, 120, 80);
    scene.PrimSetXY(192, kMotionKeepCurrent, 240);
    EXPECT_EQ(scene.GetPrimitive(192)->x, 120);
    EXPECT_EQ(scene.GetPrimitive(192)->y, 240);
    scene.PrimSetWH(192, 640, 360);
    scene.PrimSetWH(192, 800, kMotionKeepCurrent);
    EXPECT_EQ(scene.GetPrimitive(192)->w, 800);
    EXPECT_EQ(scene.GetPrimitive(192)->h, 360);
    scene.PrimSetUV(192, 16, 32);
    scene.PrimSetUV(192, kMotionKeepCurrent, 48);
    EXPECT_EQ(scene.GetPrimitive(192)->u, 16);
    EXPECT_EQ(scene.GetPrimitive(192)->v, 48);
    scene.PrimSetOP(192, 64, 96);
    scene.PrimSetOP(192, 128, kMotionKeepCurrent);
    EXPECT_EQ(scene.GetPrimitive(192)->ox, 128);
    EXPECT_EQ(scene.GetPrimitive(192)->oy, 96);
    scene.PrimSetZ(192, 1000);
    scene.PrimSetZ(192, kMotionKeepCurrent);
    EXPECT_EQ(scene.GetPrimitive(192)->z, 1000);

    // 3D Z-projected 4K CG (yuki_e03a6): wh=3840x2160, xy=(0,0), op=(1920,1080), z=2000
    // -> z_scale=0.5, cmd.xy + cmd.op == (960, 540), projecting to exact [0..1920] x [0..1080]!
    SceneState zscene;
    zscene.ColorSet(10, ColorRgba{64, 128, 255, 255});
    zscene.V3DSet(0, 0, 0);
    zscene.PrimSetTile(300, 10, 0, 0, 3840, 2160);
    zscene.PrimSetOP(300, 1920, 1080);
    zscene.PrimSetZ(300, 2000);
    zscene.PrimGroupIn(300, 0);
    const auto zlist = zscene.BuildDrawList();
    ASSERT_EQ(zlist.size(), 1U);
    EXPECT_FLOAT_EQ(zlist[0].scale_x, 0.5F);
    EXPECT_FLOAT_EQ(zlist[0].scale_y, 0.5F);
    EXPECT_FLOAT_EQ(zlist[0].x + zlist[0].ox, 960.0F);
    EXPECT_FLOAT_EQ(zlist[0].y + zlist[0].oy, 540.0F);
    // Corners of the projected quad: (cmd.x + cmd.ox) + (a_pos*wh - cmd.op)*scale
    const float left_x = (zlist[0].x + zlist[0].ox) + (0.0F - zlist[0].ox) * zlist[0].scale_x;
    const float right_x = (zlist[0].x + zlist[0].ox) + (3840.0F - zlist[0].ox) * zlist[0].scale_x;
    const float top_y = (zlist[0].y + zlist[0].oy) + (0.0F - zlist[0].oy) * zlist[0].scale_y;
    const float bottom_y = (zlist[0].y + zlist[0].oy) + (2160.0F - zlist[0].oy) * zlist[0].scale_y;
    EXPECT_FLOAT_EQ(left_x, 0.0F);
    EXPECT_FLOAT_EQ(right_x, 1920.0F);
    EXPECT_FLOAT_EQ(top_y, 0.0F);
    EXPECT_FLOAT_EQ(bottom_y, 1080.0F);
    // Hit test covers [0..1920] x [0..1080]
    EXPECT_TRUE(zscene.PrimHit(300, false, 10, 10));
    EXPECT_TRUE(zscene.PrimHit(300, false, 1910, 1070));

    // PartsAssign(parts_slot, graph_slot) attaches expression overlay directly onto the body
    // RenderCommand so body + expression composite at internal alpha=1.0 BEFORE applying primitive
    // alpha once (zero 2a-a^2 double-blended face box during fades!).
    SceneState pscene;
    pscene.ColorSet(10, ColorRgba{64, 128, 255, 255});
    pscene.PrimGroupIn(7, 0);
    pscene.PrimSetTile(70, 10, 50, 50, 100, 100);
    pscene.PrimGroupIn(70, 7);  // prim 7 becomes a character group
    ASSERT_EQ(pscene.GetPrimitive(7)->kind, PrimKind::kGroup);

    const fs::path bs_path = RepoRoot() / "build_assets" / "graphics" / "graphics_bs.pak";
    if (auto bs_pak = MountPakFile(bs_path)) {
        LayeredVfs bs_vfs;
        bs_vfs.AddArchive(2, bs_pak);
        pscene.SetVfs(&bs_vfs);
        // Body: "graph_bs/CHR_アルビレオ_基_乗り" + Expression: "..._表情"
        const std::string body_key(
            "graph_bs/CHR_"
            "\x83\x41\x83\x8b\x83\x72\x83\x8c\x83\x49_\x8a\xee_\x8f\xe6\x82\xe8");
        const std::string expr_key(
            "graph_bs/CHR_"
            "\x83\x41\x83\x8b\x83\x72\x83\x8c\x83\x49_\x8a\xee_\x8f\xe6\x82\xe8_\x95\x5c\x8f\xee");
        pscene.GraphLoad(1500, body_key);
        ASSERT_NE(pscene.GetGraphSlot(1500), nullptr);
        ASSERT_NE(pscene.GetGraphSlot(1500)->image, nullptr);
        const uint32_t body_w = pscene.GetGraphSlot(1500)->image->width;
        const uint32_t body_h = pscene.GetGraphSlot(1500)->image->height;
        const uint16_t body_ox = pscene.GetGraphSlot(1500)->image->offset_x;
        const uint16_t body_oy = pscene.GetGraphSlot(1500)->image->offset_y;

        pscene.PartsLoad(7, expr_key);
        pscene.PartsAssign(7, 1500);
        pscene.PartsSelect(7, 2);
        pscene.PartsRgb(7, 120, 90, 80);

        // prim 7 MUST remain untouched kGroup, and GraphSlot[1500] MUST keep the full body image!
        EXPECT_EQ(pscene.GetPrimitive(7)->kind, PrimKind::kGroup);
        EXPECT_EQ(pscene.GetGraphSlot(1500)->image->width, body_w);
        EXPECT_EQ(pscene.GetGraphSlot(1500)->image->height, body_h);
        ASSERT_NE(pscene.GetPartsSlot(7), nullptr);
        ASSERT_NE(pscene.GetPartsSlot(7)->current_image, nullptr);
        EXPECT_EQ(pscene.GetPartsSlot(7)->current_frame, 2);
        const uint32_t face_w = pscene.GetPartsSlot(7)->current_image->width;
        const uint32_t face_h = pscene.GetPartsSlot(7)->current_image->height;
        const uint16_t face_ox = pscene.GetPartsSlot(7)->current_image->offset_x;
        const uint16_t face_oy = pscene.GetPartsSlot(7)->current_image->offset_y;

        // Bind body graph slot 1500 to prim 71 with alpha=128 fade & Z-projection -> ONE unified
        // cmd!
        pscene.PrimGroupOut(7);
        pscene.PrimSetSprt(71, 1500, 100, 40);
        pscene.PrimSetAlpha(71, 128);
        pscene.PrimSetOP(71, 400, 600);
        pscene.PrimSetRS(71, 50, 1200);
        pscene.PrimSetZ(71, 1500);
        pscene.PrimGroupIn(71, 0);

        const auto char_cmds = pscene.BuildDrawList();
        ASSERT_EQ(char_cmds.size(), 1U);  // Unified single draw cmd (NO double-blended overlay!)
        EXPECT_EQ(char_cmds[0].kind, PrimKind::kSprite);
        EXPECT_EQ(char_cmds[0].w, static_cast<float>(body_w));
        EXPECT_EQ(char_cmds[0].h, static_cast<float>(body_h));
        EXPECT_NEAR(char_cmds[0].alpha, 128.0F / 255.0F, 0.005F);
        ASSERT_EQ(char_cmds[0].parts_overlays.size(), 1U);
        const auto& ov = char_cmds[0].parts_overlays[0];
        EXPECT_EQ(ov.frame_index, 2);
        EXPECT_FLOAT_EQ(ov.width, static_cast<float>(face_w));
        EXPECT_FLOAT_EQ(ov.height, static_cast<float>(face_h));
        EXPECT_FLOAT_EQ(ov.offset_x, static_cast<float>(face_ox));
        EXPECT_FLOAT_EQ(ov.offset_y, static_cast<float>(face_oy));
        EXPECT_FLOAT_EQ(ov.tint_r, 1.2F);

        // No-op PartsMotion to same frame MUST NOT trigger a redundant crossfade!
        pscene.PartsMotion(7, 2, 150);
        EXPECT_FALSE(pscene.PartsMotionTest(7));

        // PartsMotion to a new frame crossfades cleanly carrying prev_image + parts_blend
        pscene.PartsMotion(7, 0, 200);
        EXPECT_TRUE(pscene.PartsMotionTest(7));
        pscene.TickAnimations(100);
        const auto fade_cmds = pscene.BuildDrawList();
        ASSERT_EQ(fade_cmds.size(), 1U);
        ASSERT_EQ(fade_cmds[0].parts_overlays.size(), 1U);
        EXPECT_NE(fade_cmds[0].parts_overlays[0].prev_image, nullptr);
        EXPECT_NEAR(fade_cmds[0].parts_overlays[0].parts_blend, 0.5F, 0.01F);

        // Unloading parts slot 7 MUST NOT erase body graph slot 1500!
        pscene.PartsLoad(7, "");
        ASSERT_NE(pscene.GetGraphSlot(1500), nullptr);
        EXPECT_EQ(pscene.GetGraphSlot(1500)->image->width, body_w);
        const auto body_only = pscene.BuildDrawList();
        ASSERT_EQ(body_only.size(), 1U);
        EXPECT_TRUE(body_only[0].parts_overlays.empty());

        // Fast-forward SetDeferImageDecode(true) skips throwaway CG/sprite decodes until
        // MaterializeDeferredResources() / SetDeferImageDecode(false) decodes ONLY visible slots!
        pscene.ImageCache().Clear();
        pscene.SetDeferImageDecode(true);
        pscene.GraphLoad(1600, body_key);  // Unused throwaway slot
        pscene.GraphLoad(1601, body_key);  // Visible slot
        pscene.PrimGroupOut(71);
        pscene.PrimSetSprt(72, 1601, 0, 0);
        pscene.PrimGroupIn(72, 0);
        EXPECT_EQ(pscene.GetGraphSlot(1600)->image, nullptr);
        EXPECT_EQ(pscene.GetGraphSlot(1601)->image, nullptr);
        EXPECT_EQ(pscene.ImageCache().EntryCount(), 0U);
        // PrimHit still works via O(1) VFS metadata without decoding!
        EXPECT_TRUE(pscene.PrimHit(72, false, body_ox + 50, body_oy + 50));
        EXPECT_EQ(pscene.ImageCache().EntryCount(), 0U);
        // Turning off defer materializes ONLY visible slot 1601 (1600 stays undecoded!)
        pscene.SetDeferImageDecode(false);
        EXPECT_EQ(pscene.GetGraphSlot(1600)->image, nullptr);
        ASSERT_NE(pscene.GetGraphSlot(1601)->image, nullptr);
        EXPECT_EQ(pscene.GetGraphSlot(1601)->image->width, body_w);
        pscene.SetVfs(nullptr);
    } else {
        pscene.PartsAssign(7, 1500);
        EXPECT_EQ(pscene.GetPrimitive(7)->kind, PrimKind::kGroup);
        EXPECT_EQ(pscene.GetPartsSlot(7)->target_graph_slot, 1500);
    }

    // Synthetic host-only regression (#211/#213): always runs without external .pak files!
    // Verifies (a) PrimSetNull(0) preserves prim 292 OP movie on root 0, (b) unified body+parts
    // fade emits ONE RenderCommand with uniform alpha (zero double-blended face box), and (c)
    // PartsMotion no-op guard + crossfade state never drops current_image to blank!
    {
        std::vector<uint8_t> body_rgba(160U * 90U * 4U, 0);
        for (size_t i = 0; i < body_rgba.size(); i += 4U) {
            body_rgba[i + 0] = 200;
            body_rgba[i + 1] = 200;
            body_rgba[i + 2] = 200;
            body_rgba[i + 3] = 255;
        }
        // Build a minimal valid WEPK v1 (kRaw BGRA32) in /tmp for host testing
        const fs::path tmp_pak = fs::temp_directory_path() / "we_render_parts_unified_test.pak";
        {
            constexpr uint16_t kPW = 40;
            constexpr uint16_t kPH = 30;
            constexpr size_t kPixBytes = static_cast<size_t>(kPW) * kPH * 4U;
            // WepkCodec::kRaw expects BGRA32 -> decodes to RGBA (200, 40, 40, 255)
            std::vector<uint8_t> payload(kPixBytes);
            for (size_t i = 0; i < kPixBytes; i += 4U) {
                payload[i + 0] = 40;   // B
                payload[i + 1] = 40;   // G
                payload[i + 2] = 200;  // R
                payload[i + 3] = 255;  // A
            }

            const std::string key_str = "parts/test_expr";
            const uint64_t khash = WepkHash64(key_str.data(), key_str.size());
            const uint64_t index_off = sizeof(WepkHeader);
            const uint64_t names_off = index_off + sizeof(WepkEntry);
            const uint64_t data_off = (names_off + key_str.size() + 63U) & ~uint64_t{63U};

            WepkHeader hdr{};
            std::memcpy(hdr.magic, kWepkMagic, sizeof(kWepkMagic));
            hdr.version = kWepkVersion;
            hdr.domain_id = static_cast<uint16_t>(DomainId::kGraph);
            hdr.entry_count = 1;
            hdr.index_offset = index_off;
            hdr.names_offset = names_off;
            hdr.names_size = static_cast<uint64_t>(key_str.size());
            hdr.data_offset = data_off;

            WepkEntry e0{};
            e0.name_hash64 = khash;
            e0.data_offset = data_off;
            e0.data_size = static_cast<uint32_t>(payload.size());
            e0.name_offset = 0;
            e0.name_len = static_cast<uint16_t>(key_str.size());
            e0.codec = WepkCodec::kRaw;
            e0.nvsg_type = static_cast<uint8_t>(NvsgType::kBgra32);
            e0.width = kPW;
            e0.height = kPH;
            e0.offset_x = 60;
            e0.offset_y = 20;
            e0.frame_count = 2;

            std::vector<uint8_t> pak_bytes(data_off + payload.size(), 0);
            std::memcpy(pak_bytes.data(), &hdr, sizeof(hdr));
            std::memcpy(pak_bytes.data() + index_off, &e0, sizeof(e0));
            std::memcpy(pak_bytes.data() + names_off, key_str.data(), key_str.size());
            std::memcpy(pak_bytes.data() + data_off, payload.data(), payload.size());
            std::ofstream ofs(tmp_pak, std::ios::binary);
            ofs.write(reinterpret_cast<const char*>(pak_bytes.data()),
                      static_cast<std::streamsize>(pak_bytes.size()));
        }

        auto synth_pak = MountPakFile(tmp_pak);
        ASSERT_NE(synth_pak, nullptr);
        LayeredVfs synth_vfs;
        synth_vfs.AddArchive(1, synth_pak);

        SceneState unified(&synth_vfs);
        unified.GraphLoadRgba(10, 160, 90, body_rgba);
        unified.PartsLoad(10, "parts/test_expr");
        unified.PartsAssign(10, 10);
        unified.PartsSelect(10, 0);
        unified.PrimSetSprt(100, 10, 0, 0);
        unified.PrimSetWH(100, 1920, 1080);
        unified.PrimSetAlpha(100, 128);  // 50% fade!
        unified.PrimGroupIn(100, 0);

        // Must emit ONE unified RenderCommand (body + attached parts overlay), NOT two quads!
        const auto cmds = unified.BuildDrawList();
        ASSERT_EQ(cmds.size(), 1U);
        EXPECT_EQ(cmds[0].kind, PrimKind::kSprite);
        ASSERT_EQ(cmds[0].parts_overlays.size(), 1U);
        EXPECT_EQ(cmds[0].parts_overlays[0].frame_index, 0);
        EXPECT_FLOAT_EQ(cmds[0].parts_overlays[0].offset_x, 60.0F);
        EXPECT_FLOAT_EQ(cmds[0].parts_overlays[0].offset_y, 20.0F);

        // Software thumbnail verifies uniform 50% opacity across BOTH body (pixel 10,10) AND
        // expression patch (pixel 70,30) over black: both red channels == 200 * (128/255) ~= 100
        // (would have been ~150 on face with old 2a - a^2 double-blending!).
        const auto synth_thumb = unified.CaptureThumbnail(160, 90);
        const uint8_t body_r = synth_thumb.rgba[(10U * 160U + 10U) * 4U + 0U];
        const uint8_t face_r = synth_thumb.rgba[(30U * 160U + 70U) * 4U + 0U];
        const uint8_t face_g = synth_thumb.rgba[(30U * 160U + 70U) * 4U + 1U];
        EXPECT_NEAR(body_r, 100, 2);
        EXPECT_NEAR(face_r, 100, 2);
        EXPECT_NEAR(face_g, 20, 2);

        // No-op PartsMotion(10, 0, 150) when already on frame 0 does NOT start a redundant fade!
        unified.PartsMotion(10, 0, 150);
        EXPECT_FALSE(unified.PartsMotionTest(10));

        // PartsMotion(10, 1, 200) crossfades cleanly without dropping prev_image or current_image
        unified.PartsMotion(10, 1, 200);
        EXPECT_TRUE(unified.PartsMotionTest(10));
        unified.TickAnimations(100);
        const auto fade_cmds = unified.BuildDrawList();
        ASSERT_EQ(fade_cmds.size(), 1U);
        ASSERT_EQ(fade_cmds[0].parts_overlays.size(), 1U);
        EXPECT_NE(fade_cmds[0].parts_overlays[0].prev_image, nullptr);
        EXPECT_NE(fade_cmds[0].parts_overlays[0].image, nullptr);
        EXPECT_NEAR(fade_cmds[0].parts_overlays[0].parts_blend, 0.5F, 0.01F);

        // Out-of-range frame request MUST NOT wipe current_image to nullptr!
        unified.PartsSelect(10, 99);
        EXPECT_NE(unified.GetPartsSlot(10)->current_image, nullptr);

        // OP movie_01.mp4 sequence: PrimSetSprt(292, -2) -> PrimGroupIn(292, 0) -> PrimSetNull(0)
        // -> PrimGroupIn(774, 0) MUST keep prim 292 in BuildDrawList()!
        unified.PrimSetSprt(292, kMovieSpriteSlot, 0, 0);
        unified.PrimSetWH(292, 1920, 1080);
        unified.PrimGroupIn(292, 0);
        unified.PrimSetNull(0);
        unified.PrimGroupIn(774, 0);
        bool found_movie = false;
        for (const auto& c : unified.BuildDrawList()) {
            if (c.prim_id == 292 && c.is_movie_slot) {
                found_movie = true;
            }
        }
        EXPECT_TRUE(found_movie);

        // #224 ALBUM / CG MODE regression: MotionAnim arg1 is a detached template prim_id whose
        // (slot_id, u, v, w, h) define the animation frame on a shared sprite sheet (a_top_p1).
        SceneState album;
        album.GraphLoadRgba(2500, 160, 90, body_rgba);
        // Detached template frame prims 2602 & 2603 sharing graph_slot 2500 with distinct UV/WH
        album.PrimSetSprt(2602, 2500, 0, 0);
        album.PrimSetUV(2602, 10, 20);
        album.PrimSetWH(2602, 50, 30);
        album.PrimSetSprt(2603, 2500, 0, 0);
        album.PrimSetUV(2603, 10, 50);
        album.PrimSetWH(2603, 50, 30);
        // Visible animated button prim 2601 positioned at (300, 400) inside root 0
        album.PrimSetSprt(2601, 2500, 0, 0);
        album.PrimSetXY(2601, 300, 400);
        album.PrimGroupIn(2601, 0);
        album.MotionAnim(2601, 2602, 145, 1);
        album.MotionAnim(2601, 2603, 145, kMotionKeepCurrent);
        EXPECT_TRUE(album.HasActiveAnimations());
        {
            const auto acmds = album.BuildDrawList();
            ASSERT_EQ(acmds.size(), 1U);
            EXPECT_EQ(acmds[0].prim_id, 2601);
            EXPECT_EQ(acmds[0].slot_id, 2500);  // Copied from template prim 2602, NOT 2602!
            EXPECT_FLOAT_EQ(acmds[0].x, 300.0F);
            EXPECT_FLOAT_EQ(acmds[0].y, 400.0F);
            EXPECT_FLOAT_EQ(acmds[0].u, 10.0F);
            EXPECT_FLOAT_EQ(acmds[0].v, 20.0F);
            EXPECT_FLOAT_EQ(acmds[0].w, 50.0F);
            EXPECT_FLOAT_EQ(acmds[0].h, 30.0F);
        }
        album.TickAnimations(150);
        {
            const auto acmds = album.BuildDrawList();
            ASSERT_EQ(acmds.size(), 1U);
            EXPECT_EQ(acmds[0].slot_id, 2500);
            EXPECT_FLOAT_EQ(acmds[0].u, 10.0F);
            EXPECT_FLOAT_EQ(acmds[0].v, 50.0F);  // Advanced to template prim 2603!
        }
        // Hiding unhovered animated button (HCB 0x09e722) allows LTPO 0 FPS idle sleep!
        album.PrimSetDraw(2601, false);
        EXPECT_FALSE(album.HasActiveAnimations());

        std::error_code ec;
        fs::remove(tmp_pak, ec);
    }
}

TEST(SceneStateTest, SnapshotSerializeAndRestoreReplacesStaleSceneCompletely) {
    SceneState scene;
    const fs::path bs_path = RepoRoot() / "build_assets" / "graphics" / "graphics_bs.pak";
    auto bs_pak = MountPakFile(bs_path);
    LayeredVfs bs_vfs;
    if (bs_pak) {
        bs_vfs.AddArchive(2, bs_pak);
        scene.SetVfs(&bs_vfs);
    }

    // Build an in-game scene (palette, tile, body+parts sprite, text buffer, camera, snow)
    scene.ColorSet(5, ColorRgba{30, 60, 120, 255});
    scene.V3DSet(25, -15, 40);
    scene.PrimSetTile(12, 5, 10, 20, 300, 150);
    scene.PrimGroupIn(12, 0);

    const std::string body_key(
        "graph_bs/CHR_\x83\x41\x83\x8b\x83\x72\x83\x8c\x83\x49_\x8a\xee_\x8f\xe6\x82\xe8");
    const std::string expr_key(
        "graph_bs/CHR_"
        "\x83\x41\x83\x8b\x83\x72\x83\x8c\x83\x49_\x8a\xee_\x8f\xe6\x82\xe8_\x95\x5c\x8f\xee");
    if (bs_pak) {
        scene.GraphLoad(100, body_key);
        scene.PartsLoad(3, expr_key);
        scene.PartsAssign(3, 100);
        scene.PartsSelect(3, 1);
        scene.PrimSetSprt(15, 100, 200, 0);
        scene.PrimGroupIn(15, 0);
    }

    scene.TextBuff(0, 800, 200);
    scene.TextSize(0, 32, 16);
    scene.TextSpeed(0, 0);
    scene.TextPrint(0, "星辰恋曲的白色永恒");
    scene.PrimSetText(20, 0, 100, 800);
    scene.PrimGroupIn(20, 0);

    SnowParams sp{};
    sp.snow_id = 0;
    sp.count = 20;
    scene.SnowConfigure(sp);
    scene.SnowStart(0, 0);

    const std::vector<uint8_t> snap = scene.SerializeSceneState();
    ASSERT_GT(snap.size(), 64U);

    // Overwrite scene completely with a fake Title + Load screen (simulating Load from Title!)
    scene.PrimGroupOut(12);
    scene.PrimGroupOut(15);
    scene.PrimGroupOut(20);
    scene.PrimSetTile(999, 1, 0, 0, 1920, 1080);
    scene.PrimGroupIn(999, 0);
    scene.TextClear(0);
    scene.V3DSet(0, 0, 0);
    scene.SnowStop(0, 0);
    scene.GraphLoad(100, "");
    scene.PartsLoad(3, "");
    ASSERT_EQ(scene.BuildDrawList().size(), 1U);
    ASSERT_EQ(scene.BuildDrawList()[0].prim_id, 999);

    // Reject corrupt/truncated blob cleanly without mutating current scene
    EXPECT_FALSE(scene.RestoreSceneState(std::span<const uint8_t>(snap.data(), 10)));
    EXPECT_EQ(scene.BuildDrawList()[0].prim_id, 999);

    // Restore valid snapshot -> stale prim 999 MUST vanish; saved scene & text MUST return!
    scene.ClearRedrawFlag();
    ASSERT_TRUE(scene.RestoreSceneState(snap));
    EXPECT_TRUE(scene.NeedsRedraw());
    EXPECT_FLOAT_EQ(scene.Camera().x, 25.0F);
    EXPECT_FLOAT_EQ(scene.Camera().y, -15.0F);
    EXPECT_FLOAT_EQ(scene.Camera().z, 40.0F);
    EXPECT_TRUE(scene.SnowLayer(0).active);

    const TextBuffer* restored_tb = scene.Text().GetBuffer(0);
    ASSERT_NE(restored_tb, nullptr);
    EXPECT_EQ(restored_tb->raw_utf8, "星辰恋曲的白色永恒");
    EXPECT_EQ(restored_tb->width, 800);

    const auto restored_cmds = scene.BuildDrawList();
    for (const auto& c : restored_cmds) {
        EXPECT_NE(c.prim_id, 999);
    }
    if (bs_pak) {
        ASSERT_EQ(restored_cmds.size(), 3U);  // tile 12, unified body+parts 15, text 20
        EXPECT_EQ(restored_cmds[0].prim_id, 12);
        EXPECT_EQ(restored_cmds[1].prim_id, 15);
        EXPECT_EQ(restored_cmds[1].kind, PrimKind::kSprite);
        ASSERT_EQ(restored_cmds[1].parts_overlays.size(), 1U);
        EXPECT_EQ(restored_cmds[1].parts_overlays[0].frame_index, 1);
        EXPECT_EQ(restored_cmds[2].prim_id, 20);
    } else {
        ASSERT_EQ(restored_cmds.size(), 2U);  // tile 12, text 20
    }

    // Backward-compat regression (#170): construct an exact v1.0 (WESC v2, WITHOUT
    // format_line_pitch) blob from snap by patching version 3->2 and stripping the 4-byte
    // format_line_pitch field from the serialized TextBuffer, then verify clean restore!
    std::vector<uint8_t> v2_blob = snap;
    ASSERT_GE(v2_blob.size(), 8U);
    EXPECT_EQ(v2_blob[4], 3U);  // Current version == 3
    v2_blob[4] = 2U;            // Downgrade header version to v1.0 (WESC v2)
    // Locate "星辰恋曲的白色永恒" inside v2_blob; format_line_pitch sits directly before:
    // outline_enabled(1) + shadow_enabled(1) + speed(4) + paused(1) + instant_skip(1) +
    // revealed_progress(4) + kinsoku_count(4) + str_len(4) = 20 bytes before raw_utf8!
    const std::string needle = "星辰恋曲的白色永恒";
    const std::string_view blob_sv(reinterpret_cast<const char*>(v2_blob.data()), v2_blob.size());
    const size_t needle_pos = blob_sv.find(needle);
    ASSERT_NE(needle_pos, std::string_view::npos);
    ASSERT_GT(needle_pos, 32U);
    const size_t pitch_off = needle_pos - 24U;
    v2_blob.erase(v2_blob.begin() + static_cast<ptrdiff_t>(pitch_off),
                  v2_blob.begin() + static_cast<ptrdiff_t>(pitch_off + 4U));

    scene.PrimGroupOut(12);
    scene.PrimGroupOut(15);
    scene.PrimGroupOut(20);
    scene.TextClear(0);
    ASSERT_TRUE(scene.RestoreSceneState(v2_blob));
    const TextBuffer* v2_tb = scene.Text().GetBuffer(0);
    ASSERT_NE(v2_tb, nullptr);
    EXPECT_EQ(v2_tb->raw_utf8, needle);
    EXPECT_EQ(v2_tb->width, 800);
    EXPECT_FLOAT_EQ(scene.Camera().x, 25.0F);
    scene.SetVfs(nullptr);
}

}  // namespace
}  // namespace we
