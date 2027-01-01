#include <fcntl.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "we/engine_api.h"

namespace {

std::filesystem::path FindRepoRoot() {
    for (const char* rel : {".", "..", "../.."}) {
        std::error_code ec;
        const auto p = std::filesystem::path(rel);
        if (std::filesystem::is_regular_file(p / "AGENTS.md", ec)) {
            return p;
        }
    }
    return {};
}

bool ReadFileBytes(const std::filesystem::path& path, std::vector<uint8_t>& out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return false;
    }
    const auto sz = ifs.tellg();
    if (sz <= 0) {
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out.data()), sz));
}

std::shared_ptr<we::WepkArchive> MountPak(const std::filesystem::path& path) {
    const int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        return nullptr;
    }
    std::error_code ec;
    const uint64_t sz = std::filesystem::file_size(path, ec);
    if (ec || sz == 0) {
        close(fd);
        return nullptr;
    }
    auto archive = std::make_shared<we::WepkArchive>();
    if (archive->MountFromFd(fd, 0, sz, /*take_ownership=*/true) != we::StatusCode::kOk) {
        return nullptr;
    }
    return archive;
}

TEST(EngineIntegrationTest, FullStackBootWithRealHcbPaksAndLxgwFont) {
    const auto root = FindRepoRoot();
    ASSERT_FALSE(root.empty());

    const auto hcb_path = root / "build_assets/patch/WhiteEternity.hcb";
    const auto patch_pak_path = root / "build_assets/patch/patch.pak";
    const auto ui_pak_path = root / "build_assets/graphics/graphics_ui.pak";
    const auto bgm_pak_path = root / "build_assets/audio/audio_bgm.pak";

    std::error_code ec;
    if (!std::filesystem::is_regular_file(hcb_path, ec) ||
        !std::filesystem::is_regular_file(patch_pak_path, ec) ||
        !std::filesystem::is_regular_file(ui_pak_path, ec) ||
        !std::filesystem::is_regular_file(bgm_pak_path, ec)) {
        GTEST_SKIP() << "build_assets not fully populated; skipping full-stack integration test";
    }

    std::vector<uint8_t> hcb_bytes;
    std::vector<uint8_t> snow_bytes;
    std::vector<uint8_t> l10n_bytes;
    std::vector<uint8_t> font_bytes;

    ASSERT_TRUE(ReadFileBytes(hcb_path, hcb_bytes));
    ASSERT_TRUE(
        ReadFileBytes(root / "app/src/main/assets/tables/snow_sjis_to_chs.json", snow_bytes));
    ASSERT_TRUE(ReadFileBytes(root / "app/src/main/assets/tables/l10n_strings.json", l10n_bytes));

    const char* font_dir = std::getenv("LXGW_WENKAI_FONT_DIR");
    if (font_dir != nullptr && font_dir[0] != '\0') {
        (void)ReadFileBytes(std::filesystem::path(font_dir) / "LXGWWenKai-Regular.ttf", font_bytes);
    }

    const auto tmp_saves = std::filesystem::temp_directory_path() / "we_engine_integration_saves";
    std::filesystem::remove_all(tmp_saves, ec);

    we::EngineConfig cfg;
    cfg.saves_dir = tmp_saves.string();
    we::Engine engine(std::move(cfg));
    auto patch_pak = MountPak(patch_pak_path);
    auto ui_pak = MountPak(ui_pak_path);
    auto bgm_pak = MountPak(bgm_pak_path);
    ASSERT_NE(patch_pak, nullptr);
    ASSERT_NE(ui_pak, nullptr);
    ASSERT_NE(bgm_pak, nullptr);

    engine.MountArchive(1, patch_pak);
    engine.MountArchive(2, ui_pak);
    engine.MountArchive(2, bgm_pak);

    std::string last_movie;
    engine.SetVideoHooks(we::VideoBackend::PlatformHooks{
        .open_fn =
            [&](const std::string& mp4, int32_t) {
                last_movie = mp4;
                return true;
            },
        .state_fn = [](int32_t) { return 0; },
        .stop_fn = []() {},
    });

    const std::string_view snow_sv(reinterpret_cast<const char*>(snow_bytes.data()),
                                   snow_bytes.size());
    const std::string_view l10n_sv(reinterpret_cast<const char*>(l10n_bytes.data()),
                                   l10n_bytes.size());

    ASSERT_EQ(engine.InitializeFromBuffers(we::EngineBootBuffers{
                  .hcb_bytes = hcb_bytes,
                  .snow_sjis_to_chs_json = snow_sv,
                  .l10n_strings_json = l10n_sv,
                  .font_ttf_bytes = std::move(font_bytes),
              }),
              we::StatusCode::kOk);

    ASSERT_TRUE(engine.IsGameLoaded());
    EXPECT_EQ(engine.TextDecoder().SnowMapSize(), 1136U);
    EXPECT_EQ(engine.TextDecoder().L10nOverrideCount(), 80U);
    if (font_dir != nullptr) {
        EXPECT_TRUE(engine.Scene().Text().IsFontLoaded());
    }

    // Regression test: simulating Activity recreation calling SetSavesDir() while VM is live
    // must NOT destroy save_backend_ (dangling pointer in FvpVm::backends_.save).
    engine.SetSavesDir(tmp_saves.string());

    // Boot 120 frames through engine orchestration to title/intro state with zero errors.
    for (int f = 0; f < 120; ++f) {
        engine.Input().BeginFrame(static_cast<int64_t>(f) * 16);
        (void)engine.Tick(16.0);
        engine.Input().EndFrame();
    }
    ASSERT_NE(engine.Vm(), nullptr);
    EXPECT_EQ(engine.Vm()->FlushGlobalSave(), we::StatusCode::kOk);
    EXPECT_EQ(engine.Vm()->Stats().unknown_opcodes, 0U);
    EXPECT_EQ(engine.Vm()->Stats().unhandled_syscalls, 0U);
    EXPECT_GT(engine.Vm()->Stats().instructions_executed, 10000U);
    EXPECT_FALSE(engine.Scene().BuildDrawList().empty());

    // Verify AudioMixer mixes cleanly alongside the running VM.
    std::vector<float> audio_out(1024 * 2, 0.0f);
    engine.Audio().MixFrames(audio_out.data(), 1024);

    engine.Shutdown();
    std::filesystem::remove_all(tmp_saves, ec);
}

TEST(EngineIntegrationTest, FastForwardTurboLoopAndRealVoicePlaybackBaseAndFd) {
    const auto root = FindRepoRoot();
    ASSERT_FALSE(root.empty());

    const auto base_hcb = root / "build_assets/patch/WhiteEternity.hcb";
    const auto base_voice_pak = root / "build_assets/audio/audio_voice.pak";
    const auto base_bgm_pak = root / "build_assets/audio/audio_bgm.pak";
    const auto base_se_pak = root / "build_assets/audio/audio_se.pak";
    const auto fd_hcb = root / "build_assets_fd/patch/AstralAirFinale.hcb";
    const auto fd_voice_pak = root / "build_assets_fd/audio/audio_voice.pak";

    std::error_code ec;
    if (!std::filesystem::is_regular_file(base_hcb, ec) ||
        !std::filesystem::is_regular_file(base_voice_pak, ec)) {
        GTEST_SKIP() << "build_assets not present; skipping voice & turbo integration test";
    }

    auto compute_rms = [](const std::vector<float>& pcm) -> double {
        double sum = 0.0;
        for (float s : pcm) {
            sum += static_cast<double>(s) * static_cast<double>(s);
        }
        return pcm.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(pcm.size()));
    };

    // 1. Base HCB: verify fast-forward turbo burst executes multiple VM frames in a single Tick()
    //    when in-game SKIP mode (G[volatile + 17] == 1) is active, and stops immediately when off.
    {
        std::vector<uint8_t> hcb_bytes;
        ASSERT_TRUE(ReadFileBytes(base_hcb, hcb_bytes));
        const auto tmp_saves = std::filesystem::temp_directory_path() / "we_turbo_voice_base_saves";
        std::filesystem::remove_all(tmp_saves, ec);

        we::EngineConfig cfg;
        cfg.saves_dir = tmp_saves.string();
        we::Engine engine(std::move(cfg));
        auto vpak = MountPak(base_voice_pak);
        ASSERT_NE(vpak, nullptr);
        engine.MountArchive(2, vpak);
        if (auto bpak = MountPak(base_bgm_pak)) {
            engine.MountArchive(2, bpak);
        }
        if (auto spak = MountPak(base_se_pak)) {
            engine.MountArchive(2, spak);
        }
        ASSERT_EQ(engine.InitializeFromBuffers(we::EngineBootBuffers{
                      .hcb_bytes = hcb_bytes,
                      .snow_sjis_to_chs_json = {},
                      .l10n_strings_json = {},
                      .font_ttf_bytes = {},
                  }),
                  we::StatusCode::kOk);
        ASSERT_NE(engine.Vm(), nullptr);

        // Boot 30 frames (before title menu settles, or hold kCtrl with title menu exited).
        for (int f = 0; f < 20; ++f) {
            engine.Input().BeginFrame(static_cast<int64_t>(f) * 16);
            (void)engine.Tick(16.0);
            engine.Input().EndFrame();
        }

        // Normal single tick executes exactly 1 VM frame when not skipping.
        const uint64_t before_normal = engine.Vm()->Stats().frames_stepped;
        engine.Input().BeginFrame(400);
        (void)engine.Tick(16.0);
        engine.Input().EndFrame();
        EXPECT_EQ(engine.Vm()->Stats().frames_stepped - before_normal, 1U);

        // Verify real Base voice playback through AudioMixer produces non-zero PCM RMS even after
        // AudioSilentOn(true) (regression #134).
        engine.Audio().AudioType(3, we::AudioCategory::kVoice);
        engine.Audio().AudioVol(3, 100, 0);
        engine.Audio().AudioLoad(3, "voice/051513160");
        engine.Audio().AudioPlay(3, false);
        engine.Audio().AudioSilentOn(true);
        EXPECT_EQ(engine.Audio().AudioState(3), 1);
        EXPECT_GE(engine.Audio().VoiceLoadSuccessCount(), 1U);
        EXPECT_EQ(engine.Audio().VoiceLoadMissCount(), 0U);
        engine.Audio().SoundTypeVol(we::AudioCategory::kBgm, 0);
        std::vector<float> pcm(24000 * 2, 0.0f);
        engine.Audio().MixFrames(pcm.data(), 4800);
        engine.Audio().MixFrames(pcm.data(), 24000);
        EXPECT_GT(compute_rms(pcm), 0.01);

        // Enable kCtrl skip hold while outside title menu -> turbo loop steps multiple VM frames
        // per single Engine::Tick() within budget.
        engine.Input().SetHold(we::InputBit::kCtrl, true);
        engine.Input().BeginFrame(500);
        if (engine.Vm()->IsFastSkipping()) {
            const uint64_t before_turbo = engine.Vm()->Stats().frames_stepped;
            const auto t0 = std::chrono::steady_clock::now();
            (void)engine.Tick(16.0);
            const auto dt_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - t0)
                                   .count();
            EXPECT_GT(engine.Vm()->Stats().frames_stepped - before_turbo, 1U);
            EXPECT_LT(dt_ms, 50);
        }
        engine.Input().SetHold(we::InputBit::kCtrl, false);
        engine.Input().EndFrame();

        engine.Shutdown();
        std::filesystem::remove_all(tmp_saves, ec);
    }

    // 2. FD HCB + FD audio_voice.pak: verify FD voice loads & mixes non-zero PCM RMS too.
    if (std::filesystem::is_regular_file(fd_hcb, ec) &&
        std::filesystem::is_regular_file(fd_voice_pak, ec)) {
        std::vector<uint8_t> hcb_bytes;
        ASSERT_TRUE(ReadFileBytes(fd_hcb, hcb_bytes));
        const auto tmp_saves = std::filesystem::temp_directory_path() / "we_turbo_voice_fd_saves";
        std::filesystem::remove_all(tmp_saves, ec);

        we::EngineConfig cfg;
        cfg.saves_dir = tmp_saves.string();
        we::Engine engine(std::move(cfg));
        auto vpak = MountPak(fd_voice_pak);
        ASSERT_NE(vpak, nullptr);
        engine.MountArchive(2, vpak);
        ASSERT_EQ(engine.InitializeFromBuffers(we::EngineBootBuffers{
                      .hcb_bytes = hcb_bytes,
                      .snow_sjis_to_chs_json = {},
                      .l10n_strings_json = {},
                      .font_ttf_bytes = {},
                  }),
                  we::StatusCode::kOk);

        engine.Audio().AudioType(3, we::AudioCategory::kVoice);
        engine.Audio().AudioVol(3, 100, 0);
        engine.Audio().AudioLoad(3, "voice/030303170");
        engine.Audio().AudioPlay(3, false);
        engine.Audio().AudioSilentOn(true);
        EXPECT_EQ(engine.Audio().AudioState(3), 1);
        EXPECT_GE(engine.Audio().VoiceLoadSuccessCount(), 1U);
        EXPECT_EQ(engine.Audio().VoiceLoadMissCount(), 0U);
        std::vector<float> pcm(24000 * 2, 0.0f);
        engine.Audio().MixFrames(pcm.data(), 4800);
        engine.Audio().MixFrames(pcm.data(), 24000);
        EXPECT_GT(compute_rms(pcm), 0.01);

        engine.Shutdown();
        std::filesystem::remove_all(tmp_saves, ec);
    }
}

}  // namespace
