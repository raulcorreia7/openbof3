#include <bof3/ui_panel_ops.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::ui_panel_ops;

std::array<bof3::u8, 128> g_fake_mem{};
bof3::i32 g_wait_calls = 0;
bof3::i32 g_frame_calls = 0;
bof3::i32 g_started_msg = -1;
bof3::i32 g_script_active = 0;
bof3::i32 g_archive_slot = -1;
bof3::i32 g_archive_family_idx = -1;
bof3::i32 g_archive_family = -1;
bof3::i32 g_palette_bank = -1;
bof3::i32 g_master_init = 0;
bof3::i32 g_master_update = 0;
bof3::i32 g_ready = 1;

void* fake_host_ptr(bof3::u32 addr) {
    return g_fake_mem.data() + (addr - kSlusLoadAddress);
}

void reset_stubs() {
    g_fake_mem.fill(0u);
    g_wait_calls = 0;
    g_frame_calls = 0;
    g_started_msg = -1;
    g_script_active = 0;
    g_archive_slot = -1;
    g_archive_family_idx = -1;
    g_archive_family = -1;
    g_palette_bank = -1;
    g_master_init = 0;
    g_master_update = 0;
    g_ready = 1;
}

} // namespace

TEST_CASE("ui_panel_ops: literal LP64 offsets and panel slide clamps") {
    CHECK(kMenuPanelModeOffset == 0x02u);
    CHECK(kMenuPanelStateOffset == 0x03u);
    CHECK(kMenuPanelPosXOffset == 0x04u);
    CHECK(kMenuPanelPosYOffset == 0x06u);
    CHECK(kMsgEntryOffset == 0x10u);
    CHECK(kMsgCursorOffset == 0x18u);
    CHECK(kSaveSceneEventStepOffset == 0x14u);
    CHECK(kSaveEmiLoadedCharOffset == 0x74Cu);
    CHECK(kSysThreadStride == 0x90u);

    std::array<bof3::u8, 0x28> panel{};
    write_at<bof3::u8>(panel.data(), kMenuPanelStateOffset, 3u);
    write_at<bof3::i16>(panel.data(), kMenuPanelPosXOffset, -160);
    panel_slide_out_menu(panel.data());
    CHECK(read_at<bof3::i16>(panel.data(), kMenuPanelPosXOffset) == kMenuPanelFloorX);
    CHECK(read_at<bof3::u8>(panel.data(), kMenuPanelStateOffset) == 0u);

    write_at<bof3::u8>(panel.data(), kMenuPanelStateOffset, 2u);
    write_at<bof3::i16>(panel.data(), kMenuPanelPosXOffset, 60);
    panel_slide_in_menu(panel.data());
    CHECK(read_at<bof3::i16>(panel.data(), kMenuPanelPosXOffset) == kMenuPanelOpenX);
    CHECK(read_at<bof3::u8>(panel.data(), kMenuPanelStateOffset) == 0u);
}

TEST_CASE("ui_panel_ops: message start, run area, wait effect, and master menu state machine") {
    reset_stubs();
    write_at<bof3::u16>(g_fake_mem.data(), 4u, 0x20u);
    std::array<bof3::u8, 0x48> msg{};
    message_start_area(msg.data(), 2, &fake_host_ptr, []() { ++g_wait_calls; });
    CHECK(g_wait_calls == 1);
    CHECK(read_at<bof3::i16>(msg.data(), kMsgRequestOffset) == 2);
    CHECK(read_at<void*>(msg.data(), kMsgEntryOffset) == g_fake_mem.data() + 0x20u);
    CHECK(read_at<void*>(msg.data(), kMsgCursorOffset) == g_fake_mem.data() + 0x20u);

    message_start_request(msg.data(), &fake_host_ptr);
    CHECK(read_at<bof3::u8>(msg.data(), kMsgCountOffset) == 8u);
    CHECK(read_at<bof3::u8>(msg.data(), kMsgStateOffset) == 1u);

    std::array<bof3::u8, 0x10B0> save{};
    bof3::u8 request = 0u;
    message_run_area(
        save.data(), request, []() { ++g_script_active; }, []() { --g_script_active; },
        [](bof3::i32 id) { g_started_msg = id; });
    CHECK(g_script_active == 1);
    CHECK(g_started_msg == kAreaMessageRequest);
    CHECK(request == kGameRequestMessage);
    CHECK(read_at<bof3::i8>(save.data(), kSaveSceneEventStepOffset) == 1);

    request = 0u;
    message_run_area(
        save.data(), request, []() { ++g_script_active; }, []() { --g_script_active; },
        [](bof3::i32 id) { g_started_msg = id; });
    CHECK(g_script_active == 0);
    CHECK(read_at<bof3::i8>(save.data(), kSaveSceneEventStepOffset) == 0);

    std::array<bof3::u8, 4 * kSysThreadStride> threads{};
    g_wait_calls = 0;
    wait_window_effect(
        0u, threads.data(), [](bof3::i32) { ++g_wait_calls; }, []() { ++g_frame_calls; });
    CHECK(g_wait_calls == 2);
    CHECK(g_frame_calls == 0);

    bof3::u16 walk_flags = 0u;
    bof3::u8 stream_flags = 0u;
    bof3::u8 scene_mode = 2u;
    write_at<bof3::u8>(save.data(), kSaveEmiLoadedCharOffset, 0x83u);
    const MasterMenuContext ctx{
        .save_data = save.data(),
        .area_walk_flags = &walk_flags,
        .emi_stream_flags = &stream_flags,
        .area_scene_mode = &scene_mode,
        .archive_load = [](bof3::i32 s) { g_archive_slot = s; },
        .archive_load_family =
            [](bof3::i32 idx, bof3::i32 fam) {
                g_archive_family_idx = idx;
                g_archive_family = fam;
            },
        .is_ready = []() { return g_ready; },
        .palette_copy = [](bof3::i32 b) { g_palette_bank = b; },
        .init_master_menu = []() { ++g_master_init; },
        .update_master_menu = []() { ++g_master_update; },
        .clear_script_active = []() { --g_script_active; },
    };
    panel_open_master(ctx);
    CHECK(g_archive_slot == kEmiSlotSisyou);
    CHECK(walk_flags == kAreaWalkBusyAll);
    panel_open_master(ctx);
    CHECK(g_palette_bank == 2);
    CHECK(g_master_init == 1);
    panel_open_master(ctx);
    CHECK(g_master_update == 1);
    write_at<bof3::i8>(save.data(), kSaveSceneEventStepOffset, 3);
    panel_open_master(ctx);
    CHECK(stream_flags == 0x20u);
    CHECK(g_archive_family_idx == 0x03);
    CHECK(g_archive_family == kEmiFamilyPlayer);
    panel_open_master(ctx);
    CHECK(walk_flags == 0u);
    CHECK(read_at<bof3::i8>(save.data(), kSaveSceneEventStepOffset) == 0);
}
