#include <fcntl.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "we/audio/audio_mixer.h"
#include "we/audio/file_save_backend.h"
#include "we/audio/input_backend.h"
#include "we/audio/opus_stream.h"
#include "we/audio/video_backend.h"
#include "we/vfs.h"
#include "we/wepk.h"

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

TEST(AudioMixerTest, SerializeAndRestoreAudioSnapshotRestoresBgmAndSkipsSilentVoice) {
    // Minimal 381-byte valid 48kHz Ogg Opus clip (zero external file dependency).
    static constexpr std::array<uint8_t, 381> kMiniOpus = {
        0x4f, 0x67, 0x67, 0x53, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x41,
        0xb7, 0x28, 0x3e, 0x00, 0x00, 0x00, 0x00, 0x60, 0xa5, 0x5d, 0xb5, 0x01, 0x13, 0x4f, 0x70,
        0x75, 0x73, 0x48, 0x65, 0x61, 0x64, 0x01, 0x01, 0x38, 0x01, 0x80, 0xbb, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x4f, 0x67, 0x67, 0x53, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x41, 0xb7, 0x28, 0x3e, 0x01, 0x00, 0x00, 0x00, 0x45, 0x0c, 0x8c, 0x34, 0x01, 0x93,
        0x4f, 0x70, 0x75, 0x73, 0x54, 0x61, 0x67, 0x73, 0x1d, 0x00, 0x00, 0x00, 0x6c, 0x69, 0x62,
        0x6f, 0x70, 0x75, 0x73, 0x20, 0x31, 0x2e, 0x36, 0x2e, 0x31, 0x2c, 0x20, 0x6c, 0x69, 0x62,
        0x6f, 0x70, 0x75, 0x73, 0x65, 0x6e, 0x63, 0x20, 0x30, 0x2e, 0x33, 0x02, 0x00, 0x00, 0x00,
        0x23, 0x00, 0x00, 0x00, 0x45, 0x4e, 0x43, 0x4f, 0x44, 0x45, 0x52, 0x3d, 0x6f, 0x70, 0x75,
        0x73, 0x65, 0x6e, 0x63, 0x20, 0x66, 0x72, 0x6f, 0x6d, 0x20, 0x6f, 0x70, 0x75, 0x73, 0x2d,
        0x74, 0x6f, 0x6f, 0x6c, 0x73, 0x20, 0x30, 0x2e, 0x32, 0x3b, 0x00, 0x00, 0x00, 0x45, 0x4e,
        0x43, 0x4f, 0x44, 0x45, 0x52, 0x5f, 0x4f, 0x50, 0x54, 0x49, 0x4f, 0x4e, 0x53, 0x3d, 0x2d,
        0x2d, 0x62, 0x69, 0x74, 0x72, 0x61, 0x74, 0x65, 0x20, 0x31, 0x36, 0x20, 0x2d, 0x2d, 0x70,
        0x61, 0x64, 0x64, 0x69, 0x6e, 0x67, 0x20, 0x30, 0x20, 0x2d, 0x2d, 0x64, 0x69, 0x73, 0x63,
        0x61, 0x72, 0x64, 0x2d, 0x63, 0x6f, 0x6d, 0x6d, 0x65, 0x6e, 0x74, 0x73, 0x4f, 0x67, 0x67,
        0x53, 0x00, 0x04, 0xf8, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x41, 0xb7, 0x28, 0x3e,
        0x02, 0x00, 0x00, 0x00, 0xf4, 0x1f, 0x6d, 0xd2, 0x02, 0x49, 0x39, 0x78, 0x83, 0x3f, 0x2d,
        0x56, 0x82, 0x74, 0xf4, 0x00, 0x00, 0x0a, 0x96, 0xde, 0x06, 0x82, 0x2a, 0xbc, 0x32, 0x97,
        0xeb, 0x59, 0x29, 0x12, 0xbb, 0x06, 0xfb, 0x22, 0xfc, 0xb4, 0xbf, 0xc3, 0x41, 0x99, 0x88,
        0x3a, 0x6c, 0xd2, 0x5c, 0x63, 0x35, 0xe8, 0x47, 0xba, 0x31, 0xfa, 0x2a, 0x76, 0xa1, 0xe2,
        0xaa, 0x57, 0x89, 0xea, 0xdb, 0x36, 0x74, 0x8c, 0x64, 0x01, 0xb3, 0x3f, 0x6b, 0xe0, 0x4f,
        0xcb, 0x54, 0x2d, 0x21, 0xc2, 0xe3, 0x14, 0x00, 0xb3, 0x78, 0xac, 0x31, 0x41, 0x08, 0xd2,
        0xd6, 0x47, 0x69, 0x5b, 0xd8, 0x66, 0x19, 0x1b, 0x0b, 0x8c, 0xbd, 0x47, 0x6c, 0xf0, 0x90,
        0x58, 0x00, 0x38, 0x89, 0x61, 0x79, 0x6d, 0x0c, 0x38, 0xba, 0xf7, 0xd7, 0x9e, 0xe6, 0xe0,
        0x99, 0x9b, 0x80, 0xb1, 0x3e, 0x21, 0xdc, 0xe1, 0x17, 0x5e, 0x55, 0x15, 0x8c, 0xac, 0x4e,
        0x2c, 0x7a, 0x8f, 0x1e, 0xa7, 0xe2,
    };

    // Build a tiny synthetic WEPK archive containing bgm/001, bgm/002, se_env/001, voice/010000160.
    const std::vector<std::string> keys = {"bgm/001", "bgm/002", "se_env/001", "voice/010000160"};
    struct Rec {
        std::string key;
        uint64_t hash;
        uint32_t name_off;
    };
    std::vector<Rec> recs;
    std::string name_pool;
    for (const auto& k : keys) {
        const auto off = static_cast<uint32_t>(name_pool.size());
        name_pool.append(k);
        recs.push_back(Rec{k, we::WepkHash64(k.data(), k.size()), off});
    }
    std::sort(recs.begin(), recs.end(), [](const Rec& a, const Rec& b) {
        return a.hash != b.hash ? (a.hash < b.hash) : (a.key < b.key);
    });

    const uint64_t index_off = sizeof(we::WepkHeader);
    const uint64_t names_off = index_off + recs.size() * sizeof(we::WepkEntry);
    const uint64_t data_off = (names_off + name_pool.size() + 63ULL) & ~63ULL;
    const uint64_t total_size = data_off + kMiniOpus.size();
    std::vector<uint8_t> pak_bytes(total_size, 0);

    we::WepkHeader hdr{};
    std::memcpy(hdr.magic, we::kWepkMagic, 4);
    hdr.version = we::kWepkVersion;
    hdr.domain_id = 2;
    hdr.entry_count = static_cast<uint32_t>(recs.size());
    hdr.index_offset = index_off;
    hdr.names_offset = names_off;
    hdr.names_size = name_pool.size();
    hdr.data_offset = data_off;
    std::memcpy(pak_bytes.data(), &hdr, sizeof(hdr));
    for (size_t i = 0; i < recs.size(); ++i) {
        we::WepkEntry e{};
        e.name_hash64 = recs[i].hash;
        e.data_offset = data_off;
        e.data_size = static_cast<uint32_t>(kMiniOpus.size());
        e.name_offset = recs[i].name_off;
        e.name_len = static_cast<uint16_t>(recs[i].key.size());
        e.codec = we::WepkCodec::kOggOpus;
        std::memcpy(pak_bytes.data() + index_off + i * sizeof(we::WepkEntry), &e, sizeof(e));
    }
    std::memcpy(pak_bytes.data() + names_off, name_pool.data(), name_pool.size());
    std::memcpy(pak_bytes.data() + data_off, kMiniOpus.data(), kMiniOpus.size());

    const auto tmp_pak = std::filesystem::temp_directory_path() / "we_audio_snap_test.pak";
    {
        std::ofstream ofs(tmp_pak, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(ofs.good());
        ofs.write(reinterpret_cast<const char*>(pak_bytes.data()),
                  static_cast<std::streamsize>(pak_bytes.size()));
    }
    auto archive = MountPakFile(tmp_pak);
    ASSERT_NE(archive, nullptr);

    we::LayeredVfs vfs;
    vfs.AddArchive(2, archive);

    we::AudioMixer mixer(&vfs);
    // Scene A: BGM/001 looping + looping ambient SE + voice marked AudioMarkSilentOnSave(3).
    mixer.AudioType(0, we::AudioCategory::kBgm);
    mixer.AudioLoad(0, "BGM/001");
    mixer.AudioPlay(0, true);
    mixer.SoundType(1, we::AudioCategory::kSeEnv);
    mixer.SoundLoad(1, "se_env/001");
    mixer.SoundPlay(1, true, 0);
    mixer.AudioType(3, we::AudioCategory::kVoice);
    mixer.AudioLoad(3, "voice/010000160");
    mixer.AudioPlay(3, false);
    mixer.AudioMarkSilentOnSave(3);

    const auto snap = mixer.SerializeAudioState();
    ASSERT_GE(snap.size(), 12U);

    // Switch to Scene B: BGM/002 playing, ambient SE stopped.
    mixer.AudioLoad(0, "BGM/002");
    mixer.AudioPlay(0, true);
    mixer.SoundStop(1, 0);
    EXPECT_EQ(mixer.ActiveAudioKey(0), "BGM/002");
    EXPECT_EQ(mixer.SoundState(1), 0);

    // Reject corrupt blob without disrupting current playback.
    const std::vector<uint8_t> bad_blob = {'B', 'A', 'D', '!', 1, 2};
    EXPECT_FALSE(mixer.RestoreAudioState(bad_blob));
    EXPECT_EQ(mixer.ActiveAudioKey(0), "BGM/002");

    // Restore Scene A snapshot -> BGM/001 & ambient SE resume, voice does NOT replay!
    ASSERT_TRUE(mixer.RestoreAudioState(snap));
    EXPECT_EQ(mixer.AudioState(0), 1);
    EXPECT_EQ(mixer.ActiveAudioKey(0), "BGM/001");
    EXPECT_EQ(mixer.SoundState(1), 1);
    EXPECT_EQ(mixer.AudioState(3), 0);

    std::error_code ec;
    std::filesystem::remove(tmp_pak, ec);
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

    // Two-finger pinch/drag (> slop) must NOT fire kMouseRight/kCancel
    input.OnTouchDown(0, 1000.0f, 500.0f, 1, 2200);
    input.OnTouchDown(1, 1300.0f, 500.0f, 2, 2210);
    input.OnTouchMove(0, 900.0f, 500.0f, 2240);
    input.OnTouchUp(1, 1400.0f, 500.0f, 1, 2260);
    input.OnTouchUp(0, 900.0f, 500.0f, 0, 2270);
    input.BeginFrame(2270);
    EXPECT_EQ(input.InputGetDown() & we::InputBitMask(we::InputBit::kMouseRight), 0U);
    EXPECT_EQ(input.InputGetDown() & kCancelMask, 0U);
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

TEST(InputBackendTest, HorizontalSliderScrollbarAndContinuousWheelDrag) {
    we::InputBackend input;
    // 1920x1080 1:1 surface for exact coordinate assertions.
    input.SetSurfaceSize(1920, 1080);

    constexpr uint32_t kLmbMask = we::InputBitMask(we::InputBit::kMouseLeft);
    constexpr uint32_t kRmbMask = we::InputBitMask(we::InputBit::kMouseRight);
    constexpr uint32_t kCtrlMask = we::InputBitMask(we::InputBit::kCtrl);
    constexpr uint32_t kSpaceMask = we::InputBitMask(we::InputBit::kSpace);

    // 1) Horizontal drag (OPTION slider): Down fires at touch-down coords (800, 320), then
    //    cursor streams to 950 -> 1150 while kMouseLeft stays held (never triggering kCtrl),
    //    and OnTouchUp emits InputGetUp(kMouseLeft).
    input.OnTouchDown(0, 800.0f, 320.0f, 1, 1000);
    input.OnTouchMove(0, 950.0f, 325.0f, 1030);
    input.BeginFrame(1030);
    EXPECT_NE(input.InputGetDown() & kLmbMask, 0U);
    EXPECT_NE(input.InputGetState() & kLmbMask, 0U);
    EXPECT_NEAR(input.InputGetCursX(), 800, 1);
    EXPECT_NEAR(input.InputGetCursY(), 320, 1);
    input.EndFrame();

    // Frame after drag start advances cursor to live drag position (950, 325) while holding LMB.
    input.BeginFrame(1046);
    EXPECT_EQ(input.InputGetDown() & kLmbMask, 0U);
    EXPECT_NE(input.InputGetState() & kLmbMask, 0U);
    EXPECT_NEAR(input.InputGetCursX(), 950, 1);
    EXPECT_NEAR(input.InputGetCursY(), 325, 1);
    input.EndFrame();

    // Continue dragging past long-press threshold (1400ms): kCtrl must NOT activate.
    input.OnTouchMove(0, 1150.0f, 322.0f, 1400);
    input.BeginFrame(1400);
    EXPECT_NE(input.InputGetState() & kLmbMask, 0U);
    EXPECT_EQ(input.InputGetState() & kCtrlMask, 0U);
    EXPECT_NEAR(input.InputGetCursX(), 1150, 1);
    input.EndFrame();

    input.OnTouchUp(0, 1150.0f, 322.0f, 0, 1450);
    input.BeginFrame(1450);
    EXPECT_EQ(input.InputGetState() & kLmbMask, 0U);
    EXPECT_NE(input.InputGetUp() & kLmbMask, 0U);
    input.EndFrame();

    // 2) Right-edge scrollbar vertical drag (vx >= 1720): holds kMouseLeft & tracks Y instead of
    //    firing Hide UI (kSpace).
    input.OnTouchDown(0, 1820.0f, 300.0f, 1, 2000);
    input.OnTouchMove(0, 1822.0f, 450.0f, 2030);
    input.BeginFrame(2030);
    EXPECT_NE(input.InputGetDown() & kLmbMask, 0U);
    EXPECT_EQ(input.InputGetDown() & kSpaceMask, 0U);
    EXPECT_NEAR(input.InputGetCursY(), 300, 1);
    input.EndFrame();

    input.BeginFrame(2046);
    EXPECT_NE(input.InputGetState() & kLmbMask, 0U);
    EXPECT_NEAR(input.InputGetCursY(), 450, 1);
    input.EndFrame();

    // OnTouchCancel (e.g. APP_CMD_PAUSE) releases held LMB cleanly.
    input.OnTouchCancel();
    input.BeginFrame(2062);
    EXPECT_EQ(input.InputGetState() & kLmbMask, 0U);
    EXPECT_NE(input.InputGetUp() & kLmbMask, 0U);
    input.EndFrame();

    // 3) Continuous vertical swipe-up Backlog scroll: initial -60px emits +1, continued -200px
    //    emits additional +2, and reversing downward +120px while still holding emits -1.
    input.OnTouchDown(0, 960.0f, 800.0f, 1, 3000);
    input.OnTouchMove(0, 960.0f, 720.0f, 3020);  // -80px -> initial +1
    input.BeginFrame(3020);
    EXPECT_EQ(input.InputGetWheel(), 1);
    input.EndFrame();

    input.OnTouchMove(0, 960.0f, 520.0f, 3050);  // additional -200px -> +2 ticks
    input.BeginFrame(3050);
    EXPECT_EQ(input.InputGetWheel(), 2);
    input.EndFrame();

    input.OnTouchMove(0, 960.0f, 640.0f, 3080);  // reverse +120px -> -1 tick
    input.BeginFrame(3080);
    EXPECT_EQ(input.InputGetWheel(), -1);
    input.EndFrame();
    input.OnTouchUp(0, 960.0f, 640.0f, 0, 3100);
    input.BeginFrame(3100);
    input.EndFrame();

    // 4) Two-finger pinch where ONLY the second finger moves must suppress kMouseRight.
    input.OnTouchDown(0, 800.0f, 540.0f, 1, 4000);
    input.OnTouchDown(1, 1100.0f, 540.0f, 2, 4010);
    input.OnTouchMove(1, 1250.0f, 540.0f, 4040);
    input.OnTouchUp(1, 1250.0f, 540.0f, 1, 4060);
    input.OnTouchUp(0, 800.0f, 540.0f, 0, 4070);
    input.BeginFrame(4070);
    EXPECT_EQ(input.InputGetDown() & kRmbMask, 0U);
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
