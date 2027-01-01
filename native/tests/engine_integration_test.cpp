#include <fcntl.h>
#include <gtest/gtest.h>
#include <unistd.h>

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

}  // namespace
