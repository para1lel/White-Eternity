#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "we/vm/fvp_vm.h"
#include "we/vm/save_format.h"

namespace we::vm {
namespace {

TEST(SaveFormatTest, ReadTextBitsetSemantics) {
    GlobalSaveData gs;
    EXPECT_FALSE(gs.IsTextRead(0x12345));
    EXPECT_TRUE(gs.MarkTextRead(0x12345));  // First time: was unread -> returns true
    EXPECT_TRUE(gs.IsTextRead(0x12345));
    EXPECT_FALSE(gs.MarkTextRead(0x12345));  // Second time: already read -> returns false
    EXPECT_FALSE(gs.IsTextRead(0x12346));
}

TEST(SaveFormatTest, RealGlobalSaveByteExactRoundTrip) {
    const std::string real_save =
        "/home/dwchen/下载/White-Eternity/本体/全CG存档/astralair_fhd/save.bin";
    if (!std::filesystem::exists(real_save)) {
        GTEST_SKIP() << "Source save.bin not present at " << real_save;
    }

    std::vector<uint8_t> orig_bytes;
    ASSERT_EQ(SaveFormat::ReadFileAll(real_save, orig_bytes), StatusCode::kOk);
    ASSERT_EQ(orig_bytes.size(), kGlobalSaveExactBytes);

    GlobalSaveData parsed;
    ASSERT_EQ(SaveFormat::ParseGlobalSave(orig_bytes, kNonVolatileGlobalCount, parsed),
              StatusCode::kOk);
    EXPECT_EQ(parsed.non_volatile_globals.size(), kNonVolatileGlobalCount);
    EXPECT_EQ(parsed.save_thumb_width, 160);
    EXPECT_EQ(parsed.save_thumb_height, 90);
    EXPECT_EQ(parsed.font_param, 40);
    EXPECT_EQ(parsed.font_name_cp932, "\x83\x81\x83\x43\x83\x8a\x83\x49");  // メイリオ

    // Full-CG save has read-text bits set across the script.
    size_t set_bytes = 0;
    for (uint8_t b : parsed.read_bitset) {
        if (b != 0) {
            ++set_bytes;
        }
    }
    EXPECT_GT(set_bytes, 10000u);

    std::vector<uint8_t> reserialized;
    ASSERT_EQ(SaveFormat::SerializeGlobalSave(parsed, reserialized), StatusCode::kOk);
    ASSERT_EQ(reserialized.size(), orig_bytes.size());
    EXPECT_EQ(std::memcmp(reserialized.data(), orig_bytes.data(), orig_bytes.size()), 0);
}

TEST(SaveFormatTest, RealFdGlobalSaveByteExactRoundTrip) {
    const std::string fd_save =
        "/home/dwchen/下载/White-Eternity/FD/全CG存档/astralair_finale_fhd/save.bin";
    if (!std::filesystem::exists(fd_save)) {
        GTEST_SKIP() << "FD save.bin not present at " << fd_save;
    }

    constexpr uint16_t kFdNvGlobals = 2813;
    constexpr size_t kFdGlobalSaveExactBytes = 1071371;
    static_assert(ExpectedGlobalSaveBytes(kFdNvGlobals) == kFdGlobalSaveExactBytes);

    std::vector<uint8_t> orig_bytes;
    ASSERT_EQ(SaveFormat::ReadFileAll(fd_save, orig_bytes), StatusCode::kOk);
    ASSERT_EQ(orig_bytes.size(), kFdGlobalSaveExactBytes);

    GlobalSaveData parsed(kFdNvGlobals);
    ASSERT_EQ(SaveFormat::ParseGlobalSave(orig_bytes, kFdNvGlobals, parsed), StatusCode::kOk);
    EXPECT_EQ(parsed.non_volatile_globals.size(), kFdNvGlobals);
    EXPECT_EQ(parsed.save_thumb_width, 160);
    EXPECT_EQ(parsed.save_thumb_height, 90);
    EXPECT_EQ(parsed.font_param, 40);
    EXPECT_EQ(parsed.font_name_cp932, "\x83\x81\x83\x43\x83\x8a\x83\x49");  // メイリオ

    std::vector<uint8_t> reserialized;
    ASSERT_EQ(SaveFormat::SerializeGlobalSave(parsed, reserialized), StatusCode::kOk);
    ASSERT_EQ(reserialized.size(), orig_bytes.size());
    EXPECT_EQ(std::memcmp(reserialized.data(), orig_bytes.data(), orig_bytes.size()), 0);
}

TEST(SaveFormatTest, SlotSaveAndAtomicFileBackendRoundTrip) {
    const std::filesystem::path tmp_dir =
        std::filesystem::temp_directory_path() / "we_save_format_test";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);

    FileSaveBackend backend(tmp_dir.string());
    EXPECT_FALSE(backend.SlotExists(7));

    SlotSaveData slot;
    slot.slot_id = 7;
    slot.timestamp_unix = 1735689600u;
    slot.caption_utf8 = "新市区・车站前广场";
    slot.location_utf8 = "第1章";
    slot.thumbnail.width = 4;
    slot.thumbnail.height = 2;
    slot.thumbnail.rgba.assign(4 * 2 * 4, 0xAB);
    slot.volatile_globals.push_back(RawFvpValue{.tag = 2, .aux0 = 0, .aux1 = 0, .payload = 42});
    slot.volatile_globals.push_back(RawFvpValue{.tag = 6, .aux0 = 0, .aux1 = 0, .payload = 0});
    slot.dyn_strings.emplace_back("BGM/001");
    SavedArray arr;
    arr.entries.push_back(SavedArrayEntry{
        .key = 13, .value = RawFvpValue{.tag = 2, .aux0 = 0, .aux1 = 0, .payload = 777}});
    arr.entries.push_back(SavedArrayEntry{
        .key = -5, .value = RawFvpValue{.tag = 5, .aux0 = 0, .aux1 = 0, .payload = 0}});
    slot.arrays.push_back(std::move(arr));
    slot.scene_blob = {0x53, 0x43, 0x4E, 0x31, 0x01, 0x02, 0x03, 0x04};
    SavedThreadState th;
    th.active = true;
    th.pc = 0x403c5;
    th.stack.push_back(RawFvpValue{.tag = 2, .aux0 = 0, .aux1 = 0, .payload = 99});
    th.frames.push_back(
        SavedCallFrame{.return_pc = 0x40400, .base_sp = 1, .arg_count = 2, .local_count = 3});
    slot.threads.push_back(th);

    std::vector<uint8_t> bytes;
    ASSERT_EQ(SaveFormat::SerializeSlotSave(slot, bytes), StatusCode::kOk);
    ASSERT_EQ(backend.WriteSlotSave(7, bytes), StatusCode::kOk);
    EXPECT_TRUE(backend.SlotExists(7));

    std::vector<uint8_t> read_back;
    ASSERT_EQ(backend.ReadSlotSave(7, read_back), StatusCode::kOk);
    SlotSaveData decoded;
    ASSERT_EQ(SaveFormat::ParseSlotSave(read_back, decoded), StatusCode::kOk);
    EXPECT_EQ(decoded.slot_id, 7);
    EXPECT_EQ(decoded.timestamp_unix, 1735689600u);
    EXPECT_EQ(decoded.caption_utf8, "新市区・车站前广场");
    EXPECT_EQ(decoded.thumbnail.rgba.size(), 32u);
    ASSERT_EQ(decoded.volatile_globals.size(), 2u);
    EXPECT_EQ(decoded.volatile_globals[0].payload, 42u);
    EXPECT_EQ(decoded.volatile_globals[1].tag, 6u);
    ASSERT_EQ(decoded.arrays.size(), 1u);
    ASSERT_EQ(decoded.arrays[0].entries.size(), 2u);
    EXPECT_EQ(decoded.arrays[0].entries[0].key, 13);
    EXPECT_EQ(decoded.arrays[0].entries[0].value.payload, 777u);
    EXPECT_EQ(decoded.arrays[0].entries[1].key, -5);
    EXPECT_EQ(decoded.arrays[0].entries[1].value.tag, 5u);
    ASSERT_EQ(decoded.threads.size(), 1u);
    EXPECT_EQ(decoded.threads[0].pc, 0x403c5u);
    EXPECT_EQ(decoded.scene_blob, slot.scene_blob);
    EXPECT_TRUE(decoded.audio_blob.empty());  // Legacy WES1 without audio_blob loads cleanly!

    // Round-trip WES1 WITH optional audio_blob (v1.0.3+ BGM/SE restore)
    SlotSaveData slot_with_audio = slot;
    slot_with_audio.audio_blob = {'W', 'E', 'A', 'U', 0x01, 0x00, 0x00, 0x00, 0x2A};
    std::vector<uint8_t> audio_bytes;
    ASSERT_EQ(SaveFormat::SerializeSlotSave(slot_with_audio, audio_bytes), StatusCode::kOk);
    SlotSaveData decoded_audio;
    ASSERT_EQ(SaveFormat::ParseSlotSave(audio_bytes, decoded_audio), StatusCode::kOk);
    EXPECT_EQ(decoded_audio.scene_blob, slot_with_audio.scene_blob);
    EXPECT_EQ(decoded_audio.audio_blob, slot_with_audio.audio_blob);

    // End-to-end FvpVm array (GA[]) SaveCreate(3, Null) + ThreadNext -> SaveWrite -> Load
    // round-trip via FileSaveBackend.
    HcbProgram prog;
    prog.volatile_global_count = 8;
    prog.non_volatile_global_count = 4;
    prog.entry_point = 0;
    prog.syscalls = {
        HcbSyscallDef{.id = 0, .arg_count = 2, .name = "SaveCreate"},
        HcbSyscallDef{.id = 1, .arg_count = 1, .name = "SaveWrite"},
        HcbSyscallDef{.id = 2, .arg_count = 1, .name = "Load"},
        HcbSyscallDef{.id = 3, .arg_count = 0, .name = "ThreadNext"},
    };
    prog.bytecode = {
        // Save path (PC = 0):
        //   G[0][3] = 123; SaveCreate(3, Null); ThreadNext();
        //   G[2] = temp (Null live, Bool(true) on Load);
        //   SaveWrite(2); G[1] = G[0][3]; ret
        0x0c, 3,           // pushi8 3 (key)
        0x0c, 123,         // pushi8 123 (val)
        0x17, 0x00, 0x00,  // popga 0
        0x0c, 3,           // pushi8 3 (cmd = capture)
        0x08,              // push0 (Null = stage in pending_save_)
        0x03, 0x00, 0x00,  // syscall 0: SaveCreate(3, Null)
        0x03, 0x03, 0x00,  // syscall 3: ThreadNext()
        0x14,              // pushtemp
        0x15, 0x02, 0x00,  // popg 2
        0x0c, 2,           // pushi8 2 (slot)
        0x03, 0x01, 0x00,  // syscall 1: SaveWrite(2)
        0x0c, 3,           // pushi8 3 (key)
        0x11, 0x00, 0x00,  // pushga 0
        0x15, 0x01, 0x00,  // popg 1
        0x04,              // ret
    };
    const auto load_pc = static_cast<uint32_t>(prog.bytecode.size());
    prog.bytecode.insert(prog.bytecode.end(), {
                                                  0x0c,
                                                  2,  // pushi8 2 (slot)
                                                  0x03,
                                                  0x02,
                                                  0x00,  // syscall 2: Load(2)
                                                  0x04,  // ret
                                              });

    VmBackends vm_backends;
    vm_backends.save = &backend;
    FvpVm vm_src(&prog, vm_backends);
    ASSERT_EQ(vm_src.Reset(), StatusCode::kOk);
    ASSERT_TRUE(vm_src.StepFrame(16));  // Frame 1: G[0][3]=123, SaveCreate(3,Null), ThreadNext
    ASSERT_TRUE(vm_src.StepFrame(16));  // Frame 2: G[2]=Null (live), SaveWrite(2), G[1]=123, ret
    EXPECT_FALSE(FvpVm::IsTruthy(vm_src.GetGlobal(2)));
    EXPECT_EQ(FvpVm::AsInt(vm_src.GetGlobal(1)), 123);
    EXPECT_TRUE(backend.SlotExists(2));

    // Load slot 2 into a completely fresh VM instance and verify G[0][3] == 123 & temp == true.
    HcbProgram prog_load = prog;
    prog_load.entry_point = load_pc;
    FvpVm vm_dst(&prog_load, vm_backends);
    ASSERT_EQ(vm_dst.Reset(), StatusCode::kOk);
    ASSERT_TRUE(vm_dst.StepFrame(16));  // Executes Load(2) and stops current frame
    ASSERT_TRUE(vm_dst.StepFrame(16));  // Resumes right after ThreadNext with temp == Bool(true)
    EXPECT_TRUE(FvpVm::IsTruthy(vm_dst.GetGlobal(2)));
    EXPECT_EQ(FvpVm::AsInt(vm_dst.GetGlobal(1)), 123);
    EXPECT_EQ(backend.DeleteSlotSave(2), StatusCode::kOk);

    EXPECT_EQ(backend.DeleteSlotSave(7), StatusCode::kOk);
    EXPECT_FALSE(backend.SlotExists(7));
    std::filesystem::remove_all(tmp_dir, ec);
}

}  // namespace
}  // namespace we::vm
