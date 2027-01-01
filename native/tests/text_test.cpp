#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "we/vm/text_decoder.h"

namespace we::vm {
namespace {

std::string FindRepoTablePath(const std::string& filename) {
    const std::vector<std::string> candidates = {
        "app/src/main/assets/tables/" + filename,
        "../app/src/main/assets/tables/" + filename,
        "../../app/src/main/assets/tables/" + filename,
        "/home/dwchen/文档/White-Eternity/app/src/main/assets/tables/" + filename,
    };
    for (const auto& p : candidates) {
        if (std::filesystem::exists(p)) {
            return p;
        }
    }
    return {};
}

TEST(TextDecoderTest, DecodesCp932TitleAndHalfwidthKatakana) {
    // "星辰恋曲的白色永恒 FHD Re:Eternity" in CP932 (exact bytes from WhiteEternity.hcb)
    const std::string title_cp932 =
        "\x90\xaf\x92\x43\x97\xf6\x8b\xc8\x93\x49\x94\x92\x90\x46\x89\x69\x8d\x50"
        " FHD Re:Eternity";
    EXPECT_EQ(TextDecoder::DecodeCp932ToUtf8(title_cp932), "星辰恋曲的白色永恒 FHD Re:Eternity");

    // Halfwidth katakana 0xB1 ('ｱ') -> U+FF71
    EXPECT_EQ(TextDecoder::DecodeCp932ToUtf8("\xb1"), "ｱ");
}

TEST(TextDecoderTest, LoadsRealSnowRemapAndL10nOverrides) {
    const std::string snow_path = FindRepoTablePath("snow_sjis_to_chs.json");
    const std::string l10n_path = FindRepoTablePath("l10n_strings.json");
    ASSERT_FALSE(snow_path.empty()) << "snow_sjis_to_chs.json not found";
    ASSERT_FALSE(l10n_path.empty()) << "l10n_strings.json not found";

    TextDecoder dec;
    ASSERT_EQ(dec.LoadSnowRemapFile(snow_path), StatusCode::kOk);
    EXPECT_EQ(dec.SnowMapSize(), 1136u);

    ASSERT_EQ(dec.LoadL10nOverridesFile(l10n_path), StatusCode::kOk);
    EXPECT_EQ(dec.L10nOverrideCount(), 80u);

    // 1. Carrier-glyph remapping: "繹"(0xE3 0x88)->"这", "鞁"(0xE8 0xD9)->"样", "醤"(0x8F
    // 0xDD)->"绳"
    EXPECT_EQ(dec.DecodeDisplayText("\xe3\x88\xe8\xd9"), "这样");
    EXPECT_EQ(dec.DecodeDisplayText("\x96\x7c\x92\x85\x89\xd4\x8f\xdd\x93\x49"), "翻着花绳的");

    // 2. "新市街・駅前のロータリー" in CP932 — MUST use l10n_strings.json BEFORE snow remap
    //    so '駅' (which is a carrier for '你' in snow.ttf) does NOT become "你前"!
    const std::string station_cp932 =
        "\x90\x56\x8e\x73\x8a\x58\x81\x45\x89\x77\x91\x4f\x82\xcc\x83\x8d\x81\x5b\x83\x5e\x83\x8a"
        "\x81\x5b";
    EXPECT_EQ(dec.DecodeDisplayText(station_cp932), "新市区・车站前广场");

    // 3. Chapter label override: "プロローグ" -> "序章"
    const std::string prologue_cp932 = "\x83\x76\x83\x8d\x83\x8d\x81\x5b\x83\x4f";
    EXPECT_EQ(dec.DecodeDisplayText(prologue_cp932), "序章");
}

TEST(TextDecoderTest, LoadsRealFdSnowRemapAndL10nOverrides) {
    const std::string snow_path = FindRepoTablePath("snow_fd_sjis_to_chs.json");
    const std::string l10n_path = FindRepoTablePath("l10n_fd_strings.json");
    ASSERT_FALSE(snow_path.empty()) << "snow_fd_sjis_to_chs.json not found";
    ASSERT_FALSE(l10n_path.empty()) << "l10n_fd_strings.json not found";

    TextDecoder dec;
    ASSERT_EQ(dec.LoadSnowRemapFile(snow_path), StatusCode::kOk);
    EXPECT_EQ(dec.SnowMapSize(), 935u);

    ASSERT_EQ(dec.LoadL10nOverridesFile(l10n_path), StatusCode::kOk);
    EXPECT_GE(dec.L10nOverrideCount(), 100u);

    // 1. FD carrier-glyph remapping: "駅"(0x89 0x77) -> "违" in snow_fd.ttf ("久駅了" -> "久违了")
    EXPECT_EQ(dec.DecodeDisplayText("\x8b\x76\x89\x77\x97\xb9"), "久违了");

    // 2. "新市街・駅前のロータリー" MUST use l10n_fd_strings.json BEFORE snow_fd remap
    //    so '駅' does NOT become "违前"!
    const std::string station_cp932 =
        "\x90\x56\x8e\x73\x8a\x58\x81\x45\x89\x77\x91\x4f\x82\xcc\x83\x8d\x81\x5b\x83\x5e\x83\x8a"
        "\x81\x5b";
    EXPECT_EQ(dec.DecodeDisplayText(station_cp932), "新市区・车站前广场");

    // 3. FD-only location & speaker name overrides
    EXPECT_EQ(dec.DecodeDisplayText("\x81\x40\x82\xe4\x82\xab\x82\xe4\x82\xab\x81\x40"),
              "\xe3\x80\x80雪雪\xe3\x80\x80");
    EXPECT_EQ(dec.DecodeDisplayText("\x96\x50\x93\x87\x82\xcc\x93\xb9"), "凤岛的道路");
}

TEST(TextDecoderTest, TokenizesNewlinesRubyControlAndGaiji) {
    TextDecoder dec;
    dec.RegisterGaiji("怒", 39, "graph/gaiji_ikari");
    dec.RegisterGaiji("ハ", 39, "graph/gaiji_heart");

    const std::string line = "用我的[ｒｕｎｅ|能力]~{120}生气怒吧";
    const auto toks39 = dec.TokenizeDisplayText(line, 39);
    ASSERT_EQ(toks39.size(), 7u);
    EXPECT_EQ(toks39[0].kind, TextTokenKind::kText);
    EXPECT_EQ(toks39[0].text, "用我的");
    EXPECT_EQ(toks39[1].kind, TextTokenKind::kRuby);
    EXPECT_EQ(toks39[1].ruby, "ｒｕｎｅ");
    EXPECT_EQ(toks39[1].text, "能力");
    EXPECT_EQ(toks39[2].kind, TextTokenKind::kNewline);
    EXPECT_EQ(toks39[3].kind, TextTokenKind::kControl);
    EXPECT_EQ(toks39[3].control_value, 120);
    EXPECT_EQ(toks39[4].kind, TextTokenKind::kText);
    EXPECT_EQ(toks39[4].text, "生气");
    EXPECT_EQ(toks39[5].kind, TextTokenKind::kGaiji);
    EXPECT_EQ(toks39[5].gaiji_key_cp932, "graph/gaiji_ikari");
    EXPECT_EQ(toks39[6].kind, TextTokenKind::kText);
    EXPECT_EQ(toks39[6].text, "吧");

    // At a non-registered font size (e.g. 24), '怒' stays normal text!
    const auto toks24 = dec.TokenizeDisplayText("生气怒吧", 24);
    ASSERT_EQ(toks24.size(), 1u);
    EXPECT_EQ(toks24[0].kind, TextTokenKind::kText);
    EXPECT_EQ(toks24[0].text, "生气怒吧");
}

}  // namespace
}  // namespace we::vm
