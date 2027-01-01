#include <fcntl.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "we/audio/audio_mixer.h"
#include "we/audio/file_save_backend.h"
#include "we/audio/input_backend.h"
#include "we/audio/opus_stream.h"
#include "we/audio/video_backend.h"
#include "we/vfs.h"

namespace {

std::filesystem::path FindBuildAssetsAudioDir() {
    for (const char* rel :
         {"build_assets/audio", "../build_assets/audio", "../../build_assets/audio"}) {
        std::error_code ec;
        const auto p = std::filesystem::path(rel);
        if (std::filesystem::is_directory(p, ec)) {
            return p;
        }
    }
    return {};
}

std::shared_ptr<we::WepkArchive> MountPakFile(const std::filesystem::path& path) {
    const int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        return nullptr;
    }
    std::error_code ec;
    const uint64_t len = std::filesystem::file_size(path, ec);
    if (ec || len == 0) {
        close(fd);
        return nullptr;
    }
    auto archive = std::make_shared<we::WepkArchive>();
    if (archive->MountFromFd(fd, 0, len, /*take_ownership=*/true) != we::StatusCode::kOk) {
        return nullptr;
    }
    return archive;
}

double ComputeRms(const std::vector<float>& interleaved) {
    if (interleaved.empty()) {
        return 0.0;
    }
    double sum_sq = 0.0;
    for (float s : interleaved) {
        sum_sq += static_cast<double>(s) * static_cast<double>(s);
    }
    return std::sqrt(sum_sq / static_cast<double>(interleaved.size()));
}

TEST(AudioMixerTest, DecodeRealOpusPacksAndVerifyLoopFadeMuteMix) {
    const auto audio_dir = FindBuildAssetsAudioDir();
    if (audio_dir.empty()) {
        GTEST_SKIP() << "build_assets/audio not present; skipping real-pack Opus tests";
    }

    auto bgm_pak = MountPakFile(audio_dir / "audio_bgm.pak");
    auto voice_pak = MountPakFile(audio_dir / "audio_voice.pak");
    auto se_pak = MountPakFile(audio_dir / "audio_se.pak");
    ASSERT_NE(bgm_pak, nullptr);
    ASSERT_NE(voice_pak, nullptr);
    ASSERT_NE(se_pak, nullptr);

    we::LayeredVfs vfs;
    vfs.AddArchive(2, bgm_pak);
    vfs.AddArchive(2, voice_pak);
    vfs.AddArchive(2, se_pak);

    // 1. Verify BGM & BGM2 non-silent streaming decode
    {
        const auto bgm1 = vfs.Open("BGM/001");
        const auto bgm2 = vfs.Open("BGM2/002");
        ASSERT_TRUE(bgm1.has_value());
        ASSERT_TRUE(bgm2.has_value());

        we::OpusMemoryStream stream;
        ASSERT_EQ(stream.Open(bgm2->payload), we::StatusCode::kOk);
        EXPECT_GT(stream.TotalPcmFrames(), 48000LL * 60);  // Multi-minute pre-looped BGM

        std::vector<float> pcm(48000 * 2, 0.0f);
        const int32_t frames = stream.ReadStereoFloat(pcm.data(), 48000, false);
        EXPECT_EQ(frames, 48000);
        EXPECT_GT(ComputeRms(pcm), 0.001);
    }

    // 2. Verify gapless EOF -> 0 loop continuity on short se_sys/001 clip
    {
        const auto se = vfs.Open("se_sys/001");
        ASSERT_TRUE(se.has_value());
        we::OpusMemoryStream stream;
        ASSERT_EQ(stream.Open(se->payload), we::StatusCode::kOk);
        const int64_t total = stream.TotalPcmFrames();
        ASSERT_GT(total, 0);

        const auto request_frames = static_cast<int32_t>(total * 2 + 2048);
        std::vector<float> pcm(static_cast<size_t>(request_frames) * 2, 0.0f);
        const int32_t got = stream.ReadStereoFloat(pcm.data(), request_frames, /*loop=*/true);
        EXPECT_EQ(got, request_frames);

        // Verify post-wrap region (second loop) is also non-silent
        const auto second_loop_start = static_cast<size_t>(total) * 2;
        std::vector<float> second_loop(pcm.begin() + static_cast<ptrdiff_t>(second_loop_start),
                                       pcm.end());
        EXPECT_GT(ComputeRms(second_loop), 0.001);
    }

    // 3. Verify Voice & Voice_SV decode + Mixer fade-out, category mute, and multi-channel mix
    {
        we::AudioMixer mixer(&vfs);
        mixer.AudioType(0, we::AudioCategory::kBgm);
        mixer.AudioLoad(0, "BGM2/002");
        mixer.AudioPlay(0, true);
        EXPECT_EQ(mixer.AudioState(0), 1);

        mixer.SoundType(0, we::AudioCategory::kSeSys);
        mixer.SoundLoad(0, "se_sys/001");
        mixer.SoundPlay(0, true, 0);
        EXPECT_EQ(mixer.SoundState(0), 1);

        // Warm up smoothing and verify non-silent mixed output bounded in [-1, 1]
        std::vector<float> mix_buf(4800 * 2, 0.0f);
        mixer.MixFrames(mix_buf.data(), 4800);
        EXPECT_GT(ComputeRms(mix_buf), 0.001);
        for (float s : mix_buf) {
            EXPECT_GE(s, -1.0f);
            EXPECT_LE(s, 1.0f);
        }

        // Regression #134: AudioSilentOn / SoundSilentOn must NEVER globally mute voice or BGM.
        mixer.AudioType(3, we::AudioCategory::kVoice);
        mixer.AudioLoad(3, "voice/051513160");
        mixer.AudioVol(3, 100, 0);
        mixer.AudioPlay(3, false);
        mixer.AudioSilentOn(true);
        mixer.SoundSilentOn(true);
        EXPECT_EQ(mixer.AudioState(3), 1);
        EXPECT_TRUE(mixer.IsCategoryPlaying(we::AudioCategory::kVoice));
        EXPECT_GE(mixer.VoiceLoadSuccessCount(), 1U);
        EXPECT_EQ(mixer.VoiceLoadMissCount(), 0U);

        // Mute BGM + SE_SYS via category volume; mono voice on slot 3 must still produce audible
        // PCM (mix 0.5s to clear any brief leading breath/silence in the studio recording).
        mixer.SoundTypeVol(we::AudioCategory::kBgm, 0);
        mixer.SoundTypeVol(we::AudioCategory::kSeSys, 0);
        mixer.MixFrames(mix_buf.data(), 4800);  // flush ~2ms smoother
        std::vector<float> voice_buf(24000 * 2, 0.0f);
        mixer.MixFrames(voice_buf.data(), 24000);
        EXPECT_GT(ComputeRms(voice_buf), 0.01);

        // Mute Voice category as well -> output drops to near-zero
        mixer.SoundTypeVol(we::AudioCategory::kVoice, 0);
        mixer.MixFrames(mix_buf.data(), 4800);  // flush ~2ms smoother
        mixer.MixFrames(mix_buf.data(), 2400);
        EXPECT_LT(ComputeRms(mix_buf), 1e-4);

        // Restore volumes and verify smooth fade-out stops BGM cleanly
        mixer.AudioStop(3, 0);
        mixer.SoundTypeVol(we::AudioCategory::kVoice, 100);
        mixer.SoundTypeVol(we::AudioCategory::kBgm, 100);
        mixer.SoundTypeVol(we::AudioCategory::kSeSys, 100);
        mixer.SoundStop(0, 0);
        EXPECT_EQ(mixer.SoundState(0), 0);

        mixer.AudioStop(0, 50);  // 50 ms = 2400 frames at 48 kHz
        EXPECT_EQ(mixer.AudioState(0), 1);
        std::vector<float> fade_buf(3000 * 2, 0.0f);
        mixer.MixFrames(fade_buf.data(), 3000);
        EXPECT_EQ(mixer.AudioState(0), 0);
    }
}

TEST(InputBackendTest, Xiaomi20x9ProjectionAndGestures) {
    we::InputBackend input;
    // Xiaomi 20:9 landscape (2400x1080): centered 16:9 rect is x in [240..2160], y in [0..1080].
    input.SetSurfaceSize(2400, 1080);

    int32_t vx = -1;
    int32_t vy = -1;
    EXPECT_FALSE(input.ProjectToVirtual(50.0f, 540.0f, vx, vy));
    EXPECT_EQ(vx, 0);

    EXPECT_TRUE(input.ProjectToVirtual(1200.0f, 540.0f, vx, vy));
    EXPECT_NEAR(vx, 960, 1);
    EXPECT_NEAR(vy, 540, 1);

    // Instant tap (DOWN + UP before 2 hover frames) settles 2 frames at the touch cursor so FVP's
    // quick-bar watcher can latch hover (G[124]=True), then fires kMouseLeft + kConfirm on Frame 2,
    // followed by InputGetUp on Frame 3, then idle.
    constexpr uint32_t kConfirmMask = we::InputBitMask(we::InputBit::kConfirm);
    constexpr uint32_t kCancelMask = we::InputBitMask(we::InputBit::kCancel);
    input.OnTouchDown(0, 1200.0f, 540.0f, 1, 1000);
    input.OnTouchUp(0, 1202.0f, 541.0f, 0, 1080);
    for (int settle = 0; settle < 2; ++settle) {
        input.BeginFrame(1080 + settle * 16);
        EXPECT_EQ(input.InputGetDown(), 0U);
        EXPECT_TRUE(input.HasPendingInput());
        EXPECT_EQ(input.NextWakeupMs(1080 + settle * 16), 0);
        input.EndFrame();
    }
    input.BeginFrame(1112);
    EXPECT_NE(input.InputGetDown() & we::InputBitMask(we::InputBit::kMouseLeft), 0U);
    EXPECT_NE(input.InputGetDown() & kConfirmMask, 0U);
    EXPECT_EQ(input.InputGetUp(), 0U);
    EXPECT_TRUE(input.HasPendingInput());
    EXPECT_EQ(input.NextWakeupMs(1112), 0);
    input.EndFrame();

    input.BeginFrame(1128);
    EXPECT_EQ(input.InputGetDown(), 0U);
    EXPECT_NE(input.InputGetUp() & we::InputBitMask(we::InputBit::kMouseLeft), 0U);
    EXPECT_NE(input.InputGetUp() & kConfirmMask, 0U);
    EXPECT_FALSE(input.HasPendingInput());
    EXPECT_EQ(input.NextWakeupMs(1128), -1);
    input.EndFrame();

    // Realistic tap (2+ frames elapsed while finger is down) fires kMouseLeft immediately on UP!
    input.OnTouchDown(0, 1200.0f, 540.0f, 1, 1500);
    EXPECT_TRUE(input.HasPendingInput());
    input.BeginFrame(1500);
    input.EndFrame();
    input.BeginFrame(1516);
    input.EndFrame();
    input.OnTouchUp(0, 1200.0f, 540.0f, 0, 1560);
    input.BeginFrame(1560);
    EXPECT_NE(input.InputGetDown() & we::InputBitMask(we::InputBit::kMouseLeft), 0U);
    EXPECT_NE(input.InputGetDown() & kConfirmMask, 0U);
    input.EndFrame();
    input.BeginFrame(1576);
    EXPECT_NE(input.InputGetUp() & we::InputBitMask(we::InputBit::kMouseLeft), 0U);
    input.EndFrame();

    // Two-finger tap -> kMouseRight + synthetic kCancel (bit 3) + Frame N+1 InputGetUp
    input.OnTouchDown(0, 1000.0f, 500.0f, 1, 2000);
    input.OnTouchDown(1, 1300.0f, 500.0f, 2, 2020);
    input.OnTouchUp(1, 1300.0f, 500.0f, 1, 2080);
    input.OnTouchUp(0, 1000.0f, 500.0f, 0, 2090);
    input.BeginFrame(2090);
    EXPECT_NE(input.InputGetDown() & we::InputBitMask(we::InputBit::kMouseRight), 0U);
    EXPECT_NE(input.InputGetDown() & kCancelMask, 0U);
    input.EndFrame();
    input.BeginFrame(2106);
    EXPECT_NE(input.InputGetUp() & we::InputBitMask(we::InputBit::kMouseRight), 0U);
    EXPECT_NE(input.InputGetUp() & kCancelMask, 0U);
    input.EndFrame();

    // ControlMask(1) suppresses ONLY kCtrl (bit 1), preserving LMB/kConfirm and Back/kCancel
    input.ControlMask(1);
    input.SetHold(we::InputBit::kCtrl, true);
    input.InjectPulse(we::InputBit::kMouseLeft);
    input.BeginFrame(2500);
    EXPECT_EQ(input.InputGetState() & we::InputBitMask(we::InputBit::kCtrl), 0U);
    EXPECT_NE(input.InputGetDown() & we::InputBitMask(we::InputBit::kMouseLeft), 0U);
    EXPECT_NE(input.InputGetDown() & kConfirmMask, 0U);
    input.EndFrame();
    input.SetHold(we::InputBit::kCtrl, false);
    input.ControlMask(0);
    input.BeginFrame(2516);
    input.EndFrame();

    // Swipe up -> Wheel > 0 & kUp
    input.OnTouchDown(0, 1200.0f, 700.0f, 1, 3000);
    input.OnTouchMove(0, 1200.0f, 600.0f, 3050);
    input.OnTouchUp(0, 1200.0f, 580.0f, 0, 3070);
    input.BeginFrame(3070);
    EXPECT_GT(input.InputGetWheel(), 0);
    EXPECT_NE(input.InputGetDown() & we::InputBitMask(we::InputBit::kUp), 0U);
    input.EndFrame();

    // Swipe down -> kSpace (Hide UI)
    input.OnTouchDown(0, 1200.0f, 400.0f, 1, 4000);
    input.OnTouchMove(0, 1200.0f, 500.0f, 4050);
    input.OnTouchUp(0, 1200.0f, 520.0f, 0, 4070);
    input.BeginFrame(4070);
    EXPECT_NE(input.InputGetDown() & we::InputBitMask(we::InputBit::kSpace), 0U);
    input.EndFrame();
    // Frame N+1 releases kSpace so InputGetUp fires and input returns to idle.
    input.BeginFrame(4086);
    EXPECT_NE(input.InputGetUp() & we::InputBitMask(we::InputBit::kSpace), 0U);
    input.EndFrame();

    // Long press (>= 250ms) -> holds kCtrl skip until release
    input.OnTouchDown(0, 1200.0f, 540.0f, 1, 5000);
    input.BeginFrame(5000);
    input.EndFrame();
    input.BeginFrame(5016);
    input.EndFrame();
    EXPECT_GT(input.NextWakeupMs(5100), 0);
    input.BeginFrame(5260);
    EXPECT_NE(input.InputGetState() & we::InputBitMask(we::InputBit::kCtrl), 0U);
    input.EndFrame();
    input.OnTouchUp(0, 1200.0f, 540.0f, 0, 5600);
    input.BeginFrame(5600);
    EXPECT_EQ(input.InputGetState() & we::InputBitMask(we::InputBit::kCtrl), 0U);
    EXPECT_NE(input.InputGetUp() & we::InputBitMask(we::InputBit::kCtrl), 0U);
    input.EndFrame();
}

TEST(AndroidSaveBackendTest, AtomicWriteReadDeleteAndNoTmpLeftover) {
    const auto tmp_dir = std::filesystem::temp_directory_path() / "we_save_backend_test";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);

    we::AndroidSaveBackend saves(tmp_dir.string());
    const std::vector<uint8_t> global_data = {'W', 'E', 'S', 'A', 'V', 'E', 1, 2, 3};
    ASSERT_EQ(saves.WriteGlobalSave(global_data), we::StatusCode::kOk);
    EXPECT_FALSE(std::filesystem::exists(tmp_dir / "save.bin.tmp"));

    std::vector<uint8_t> loaded;
    ASSERT_EQ(saves.ReadGlobalSave(loaded), we::StatusCode::kOk);
    EXPECT_EQ(loaded, global_data);

    EXPECT_FALSE(saves.SlotExists(12));
    const std::vector<uint8_t> slot_data = {9, 8, 7, 6};
    ASSERT_EQ(saves.WriteSlotSave(12, slot_data), we::StatusCode::kOk);
    EXPECT_TRUE(saves.SlotExists(12));
    ASSERT_EQ(saves.ReadSlotSave(12, loaded), we::StatusCode::kOk);
    EXPECT_EQ(loaded, slot_data);

    ASSERT_EQ(saves.DeleteSlotSave(12), we::StatusCode::kOk);
    EXPECT_FALSE(saves.SlotExists(12));

    std::filesystem::remove_all(tmp_dir, ec);
}

TEST(VideoBackendTest, MapsCp932PathsToMp4AndTracksState) {
    EXPECT_EQ(we::MapFvpVideoPathToMp4("movie/01.wmv"), "movie_01.mp4");
    EXPECT_EQ(we::MapFvpVideoPathToMp4("MOVIE\\02.WMV"), "movie_02.mp4");
    EXPECT_EQ(we::MapFvpVideoPathToMp4("meffect/001.wmv"), "meffect_001.mp4");

    std::string opened;
    bool ready = false;
    bool done = false;
    we::VideoBackend video(we::VideoBackend::PlatformHooks{
        .open_fn =
            [&](const std::string& mp4, int32_t) {
                opened = mp4;
                ready = false;
                done = false;
                return true;
            },
        .state_fn =
            [&](int32_t mode) {
                if (mode == 0) {
                    return (ready || done) ? 1 : 0;
                }
                return done ? 1 : 0;
            },
        .stop_fn =
            [&]() {
                ready = false;
                done = true;
            },
    });

    EXPECT_TRUE(video.MovieOpen("movie/01.wmv", 0));
    EXPECT_EQ(opened, "movie_01.mp4");
    EXPECT_EQ(video.MovieState(0), 0);  // Not yet ready before first decoded frame
    EXPECT_EQ(video.MovieState(1), 0);  // Not yet finished

    ready = true;
    video.NotifyFrameAvailable();
    EXPECT_EQ(video.MovieState(0), 1);  // Ready to lift Dissolve curtain
    EXPECT_EQ(video.MovieState(1), 0);  // Still playing
    EXPECT_TRUE(video.ConsumeFrameAvailable());
    EXPECT_FALSE(video.ConsumeFrameAvailable());

    done = true;
    EXPECT_EQ(video.MovieState(0), 1);
    EXPECT_EQ(video.MovieState(1), 1);
    video.MovieStop();
    EXPECT_FALSE(video.IsPlaying());
}

}  // namespace
