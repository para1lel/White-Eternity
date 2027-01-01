#include "we/wepk.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "we/engine_api.h"
#include "we/vfs.h"

namespace {

uint64_t SimpleFnv1a64(const void* data, size_t len) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= bytes[i];
        h *= 1099511628211ULL;
    }
    return h;
}

uint64_t CollidingHash64(const void* /*data*/, size_t /*len*/) {
    return 0x123456789ABCDEF0ULL;
}

std::vector<uint8_t> BuildInMemoryWepk(
    we::DomainId domain, const std::vector<std::pair<std::string, std::vector<uint8_t>>>& items,
    we::Hash64Fn hash_fn) {
    struct Rec {
        uint64_t hash;
        std::string key;
        std::vector<uint8_t> data;
    };

    std::vector<Rec> recs;
    recs.reserve(items.size());
    for (const auto& [raw_key, payload] : items) {
        std::string folded = we::Cp932CaseFold(raw_key);
        recs.push_back(Rec{
            .hash = hash_fn(folded.data(), folded.size()),
            .key = std::move(folded),
            .data = payload,
        });
    }
    std::sort(recs.begin(), recs.end(), [](const Rec& a, const Rec& b) {
        if (a.hash != b.hash) {
            return a.hash < b.hash;
        }
        return a.key < b.key;
    });

    std::vector<char> name_pool;
    std::vector<uint32_t> name_offsets;
    name_offsets.reserve(recs.size());
    for (const auto& rec : recs) {
        name_offsets.push_back(static_cast<uint32_t>(name_pool.size()));
        name_pool.insert(name_pool.end(), rec.key.begin(), rec.key.end());
    }

    const uint64_t index_offset = sizeof(we::WepkHeader);
    const uint64_t names_offset = index_offset + recs.size() * sizeof(we::WepkEntry);
    const uint64_t names_end = names_offset + name_pool.size();
    const uint64_t data_offset = (names_end + 63U) & ~uint64_t{63U};

    std::vector<we::WepkEntry> entries(recs.size());
    uint64_t cur_offset = data_offset;
    for (size_t i = 0; i < recs.size(); ++i) {
        cur_offset = (cur_offset + 15U) & ~uint64_t{15U};
        entries[i] = we::WepkEntry{
            .name_hash64 = recs[i].hash,
            .data_offset = cur_offset,
            .data_size = static_cast<uint32_t>(recs[i].data.size()),
            .name_offset = name_offsets[i],
            .name_len = static_cast<uint16_t>(recs[i].key.size()),
            .codec = we::WepkCodec::kRaw,
            .nvsg_type = 0,
            .width = 1920,
            .height = 1080,
            .offset_x = 0,
            .offset_y = 0,
            .frame_count = 1,
            .flags = 0,
        };
        cur_offset += recs[i].data.size();
    }

    we::WepkHeader header{};
    std::memcpy(header.magic, we::kWepkMagic, sizeof(we::kWepkMagic));
    header.version = we::kWepkVersion;
    header.domain_id = static_cast<uint16_t>(domain);
    header.entry_count = static_cast<uint32_t>(recs.size());
    header.flags = 0;
    header.index_offset = index_offset;
    header.names_offset = names_offset;
    header.names_size = name_pool.size();
    header.data_offset = data_offset;

    std::vector<uint8_t> buf(static_cast<size_t>(cur_offset), 0);
    std::memcpy(buf.data(), &header, sizeof(header));
    if (!entries.empty()) {
        std::memcpy(buf.data() + index_offset, entries.data(),
                    entries.size() * sizeof(we::WepkEntry));
    }
    if (!name_pool.empty()) {
        std::memcpy(buf.data() + names_offset, name_pool.data(), name_pool.size());
    }
    for (size_t i = 0; i < recs.size(); ++i) {
        if (!recs[i].data.empty()) {
            std::memcpy(buf.data() + entries[i].data_offset, recs[i].data.data(),
                        recs[i].data.size());
        }
    }
    return buf;
}

TEST(WepkFormatTest, StructSizesAndOffsets) {
    EXPECT_EQ(sizeof(we::WepkHeader), 64U);
    EXPECT_EQ(sizeof(we::WepkEntry), 40U);
    EXPECT_EQ(sizeof(we::WepkFrameSlice), 8U);
}

TEST(WepkFormatTest, Cp932CaseFoldPreservesTrailBytes) {
    // 0x82 0x4F is Shift-JIS fullwidth '0' (trail byte 0x4F == ASCII 'O'!).
    // It must NOT be folded to 0x6F ('o'), while ASCII "BGM\\TEST" must fold to "bgm/test".
    const std::string raw = std::string("BGM\\") + "\x82\x4F" + "_ABC";
    const std::string expected = std::string("bgm/") + "\x82\x4F" + "_abc";
    EXPECT_EQ(we::Cp932CaseFold(raw), expected);
}

TEST(WepkFormatTest, MountLookupAndHashCollisionTieBreak) {
    const auto pak_bytes = BuildInMemoryWepk(we::DomainId::kGraph,
                                             {
                                                 {"GRAPH/Alpha", {'A', '1'}},
                                                 {"GRAPH/Beta", {'B', '2', '3'}},
                                             },
                                             &CollidingHash64);

    we::WepkArchive archive;
    ASSERT_EQ(archive.MountMemory(pak_bytes), we::StatusCode::kOk);
    EXPECT_EQ(archive.EntryCount(), 2U);

    const auto hit_b = archive.FindByHashAndKey(0x123456789ABCDEF0ULL, "graph/beta");
    ASSERT_TRUE(hit_b.has_value());
    ASSERT_EQ(hit_b->payload.size(), 3U);
    EXPECT_EQ(hit_b->payload[0], 'B');
    EXPECT_EQ(hit_b->payload[2], '3');

    const auto miss = archive.FindByHashAndKey(0x123456789ABCDEF0ULL, "graph/gamma");
    EXPECT_FALSE(miss.has_value());
}

TEST(WepkFormatTest, LayeredVfsPriorityOverride) {
    const auto base_bytes =
        BuildInMemoryWepk(we::DomainId::kGraph, {{"graph/opt_001", {'J', 'P'}}}, &SimpleFnv1a64);
    const auto patch_bytes = BuildInMemoryWepk(
        we::DomainId::kPatch, {{"graph/opt_001", {'C', 'N', '!'}}}, &SimpleFnv1a64);

    auto base = std::make_shared<we::WepkArchive>();
    auto patch = std::make_shared<we::WepkArchive>();
    ASSERT_EQ(base->MountMemory(base_bytes), we::StatusCode::kOk);
    ASSERT_EQ(patch->MountMemory(patch_bytes), we::StatusCode::kOk);

    we::LayeredVfs vfs(&SimpleFnv1a64);
    vfs.AddArchive(2, base);
    vfs.AddArchive(1, patch);

    const auto resolved = vfs.Open("GRAPH/OPT_001");
    ASSERT_TRUE(resolved.has_value());
    ASSERT_EQ(resolved->payload.size(), 3U);
    EXPECT_EQ(resolved->payload[0], 'C');
    EXPECT_EQ(resolved->payload[1], 'N');
}

TEST(EngineStubTest, LifecycleAndIdleTransition) {
    we::Engine engine(we::EngineConfig{});
    ASSERT_EQ(engine.Initialize(), we::StatusCode::kOk);
    EXPECT_EQ(engine.Tick(16.0), we::RenderMode::kActiveAnimating);
    EXPECT_EQ(engine.Tick(16.0), we::RenderMode::kIdleStatic);
    engine.OnTouch(we::TouchInputEvent{});
    EXPECT_EQ(engine.Tick(16.0), we::RenderMode::kActiveAnimating);
    engine.Shutdown();
}

}  // namespace
