#include <bof3/domain/field/camera_motion.hpp>
#include <bof3/domain/field/cell_grid.hpp>
#include <bof3/domain/field/layout.hpp>
#include <bof3/domain/field/scroll_routes.hpp>
#include <bof3/domain/state/record_io.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <vector>

namespace {

using bof3::i16;
using bof3::i32;
using bof3::i8;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using namespace bof3::domain::field;
using bof3::domain::state::read_at;
using bof3::domain::state::write_at;

TEST_CASE("area_map_ops cell_get_code and scroll_advance use exact LP64 offsets") {
    std::array<u8, 64> codes{};
    codes[3 * 8 + 5] = 0xABu;
    std::array<u8, 16> area_map{};
    u8* ptr = codes.data();
    std::memcpy(area_map.data(), static_cast<const void*>(&ptr), sizeof(ptr));
    std::array<u8, 0x20> bundle{};
    bundle[kMapBundleWidthOffset] = 8u;

    CHECK(cell_get_code(area_map.data(), bundle.data(), 5, 3) == 0xAB);

    std::array<u8, 0x50> camera{};
    std::array<u8, 0x10> motion{};
    write_at<i32>(camera.data(), kCameraHeightOffset, 100);
    i16 rem_y = 50;

    // scroll == 0 updates tile remainder by -2 * (height - old_height).
    scroll_advance(bundle.data(), camera.data(), &rem_y, motion.data(), 120);
    CHECK(rem_y == 10);
    CHECK(read_at<i32>(camera.data(), kCameraHeightOffset) == 120);
    CHECK(motion[kCameraMotionRefreshCountOffset] == 2u);

    // scroll != 0 leaves tile remainder unchanged.
    write_at<u16>(bundle.data(), kMapBundleScrollOffset, 1u);
    scroll_advance(bundle.data(), camera.data(), &rem_y, motion.data(), 140);
    CHECK(rem_y == 10);
    CHECK(read_at<i32>(camera.data(), kCameraHeightOffset) == 140);
}

TEST_CASE("area_map_ops cell_reset_packet_lists resets two banks per row") {
    std::array<u8, kPacketListRowStride * kAreaCellGridRows> lists{};
    lists.fill(0x5Au);
    cell_reset_packet_lists(lists.data(), 1u);

    for (i32 row = 0; row < kAreaCellGridRows; ++row) {
        const bof3::usize row_off = static_cast<bof3::usize>(row) * kPacketListRowStride;
        for (bof3::usize col : {1u, 3u}) {
            u8* entry = lists.data() + row_off + col * kPacketListStride;
            CHECK(read_at<u8*>(entry, 0u) == nullptr);
            CHECK(read_at<u8*>(entry, kPacketListTailOffset) == entry);
        }
        // Unselected bank 0 remains untouched.
        CHECK(lists[row_off] == 0x5Au);
    }
}

TEST_CASE("area_map_ops cell_sort_packets sorts by high halfword via scratchpad slot") {
    static std::array<u8, 0x20> scratchpad{};
    scratchpad.fill(0u);
    std::array<u32, 4> packets{0x00050001u, 0x00020002u, 0x00090003u, 0x00010004u};
    cell_sort_packets(packets.data(), 4u, []() -> u8* { return scratchpad.data(); });
    CHECK(packets == std::array<u32, 4>{0x00010004u, 0x00020002u, 0x00050001u, 0x00090003u});
    CHECK(read_at<u32>(scratchpad.data(), kScratchpadSwapWordOffset) != 0u);
}

TEST_CASE("area_map_ops wait_window_effect handles immediate idle and busy loops") {
    static std::array<u8, 0x130> threads{};
    static i32 waits = 0;
    static i32 frames = 0;
    auto wait_fn = [](i32) { ++waits; };
    auto frame_fn = []() {
        ++frames;
        if (frames == 2) {
            write_at<u16>(threads.data(), kSysThreadWindowEffectOffset, 0u);
        }
    };

    waits = 0;
    frames = 0;
    write_at<u16>(threads.data(), kSysThreadWindowEffectOffset, 0u);
    wait_window_effect(0u, threads.data(), wait_fn, frame_fn);
    CHECK(waits == 2);
    CHECK(frames == 0);

    waits = 0;
    frames = 0;
    write_at<u16>(threads.data(), kSysThreadWindowEffectOffset, 1u);
    wait_window_effect(0u, threads.data(), wait_fn, frame_fn);
    CHECK(waits == 2);
    CHECK(frames == 2);
}

TEST_CASE("area_map_ops run_setup_branch dispatches all opcodes and sign-extends scenario id") {
    u16 scenario_id = 0u;
    std::array<u8, 4> buf{};
    auto if_fn = [](u8* s) -> u8* { return s + 10; };
    auto if_not_fn = [](u8* s) -> u8* { return s + 20; };
    auto chain_fn = [](u8* s) -> u8* { return s + 30; };
    static i8 mock_scen = -5;
    auto read_scen = []() -> const i8* { return &mock_scen; };

    buf[0] = 0xF0u;
    CHECK(run_setup_branch(buf.data(), &scenario_id, if_fn, if_not_fn, chain_fn, read_scen) == buf.data() + 11);
    buf[0] = 0xF1u;
    CHECK(run_setup_branch(buf.data(), &scenario_id, if_fn, if_not_fn, chain_fn, read_scen) == buf.data() + 21);
    buf[0] = 0xF4u;
    CHECK(run_setup_branch(buf.data(), &scenario_id, if_fn, if_not_fn, chain_fn, read_scen) == buf.data() + 31);
    buf[0] = 0xF9u;
    buf[1] = 0xFEu;
    CHECK(run_setup_branch(buf.data(), &scenario_id, if_fn, if_not_fn, chain_fn, read_scen) == buf.data() + 2);
    CHECK(scenario_id == 0x00FEu);
    buf[0] = 0xFAu;
    CHECK(run_setup_branch(buf.data(), &scenario_id, if_fn, if_not_fn, chain_fn, read_scen) == buf.data() + 1);
    CHECK(scenario_id == 0xFFFBu);
}

TEST_CASE("area_map_ops cell_load helpers wrap grid cursors and update origins") {
    std::array<u8, 0x10> area_map{};
    std::array<u8, kAreaCellGridRows * kAreaCellGridCols * kAreaCellStride> cells{};
    static i32 releases = 0;
    static i32 gets = 0;
    auto rel = [](void*) { ++releases; };
    auto get = [](i32, i32, void*) { ++gets; };

    write_at<i16>(area_map.data(), kAreaMapGridColumnOffset, static_cast<i16>(kAreaCellGridCols - 1));
    write_at<i16>(area_map.data(), kAreaMapGridRowOffset, static_cast<i16>(kAreaCellGridRows - 1));
    write_at<i16>(area_map.data(), kAreaMapTileOriginXOffset, 10);
    write_at<i16>(area_map.data(), kAreaMapTileOriginYOffset, 20);

    releases = gets = 0;
    cell_load_column_next(area_map.data(), cells.data(), rel, get);
    CHECK(releases == kAreaCellGridRows);
    CHECK(gets == kAreaCellGridRows);
    CHECK(read_at<i16>(area_map.data(), kAreaMapGridColumnOffset) == 0);
    CHECK(read_at<i16>(area_map.data(), kAreaMapTileOriginXOffset) == 11);
    CHECK(read_at<i16>(area_map.data(), kAreaMapTileOriginYOffset) == 19);

    cell_load_column_prev(area_map.data(), cells.data(), rel, get);
    CHECK(read_at<i16>(area_map.data(), kAreaMapGridColumnOffset) == kAreaCellGridCols - 1);
    CHECK(read_at<i16>(area_map.data(), kAreaMapTileOriginXOffset) == 10);
    CHECK(read_at<i16>(area_map.data(), kAreaMapTileOriginYOffset) == 20);

    releases = gets = 0;
    cell_load_rows_next(area_map.data(), cells.data(), rel, get);
    CHECK(releases == 2 * kAreaCellGridCols);
    CHECK(read_at<i16>(area_map.data(), kAreaMapGridRowOffset) == 1);
    CHECK(read_at<i16>(area_map.data(), kAreaMapTileOriginXOffset) == 11);
    CHECK(read_at<i16>(area_map.data(), kAreaMapTileOriginYOffset) == 21);

    cell_load_rows_prev(area_map.data(), cells.data(), rel, get);
    CHECK(read_at<i16>(area_map.data(), kAreaMapGridRowOffset) == kAreaCellGridRows - 1);
    CHECK(read_at<i16>(area_map.data(), kAreaMapTileOriginXOffset) == 10);
    CHECK(read_at<i16>(area_map.data(), kAreaMapTileOriginYOffset) == 20);
}

TEST_CASE("area_map_ops project_position, entity callback, scroll, and camera helpers match PSX math") {
    std::array<u16, 2> out{};
    static SVector captured{};
    u16* ret = project_position(out.data(), (0x4010 << 9), (0x3FF0 << 9), (64 << 16),
                                [](SVector* in, i32* sxy, i32*, i32*) -> i32 {
                                    captured = *in;
                                    *sxy = 0x00400080;
                                    return 1;
                                });
    CHECK(ret == out.data());
    CHECK(captured.vx == 16);
    CHECK(captured.vy == -16);
    CHECK(captured.vz == -32);
    CHECK(out[0] == 0x0080u);
    CHECK(out[1] == 0x0040u);

    std::array<u8, 0x90> actor{};
    const std::array<u8, 4> sel_msg{0, 0, 0x12, 0x34};
    set_entity_callback(sel_msg.data(), actor.data());
    CHECK(read_at<u16>(actor.data(), kActorMessageIdOffset) == 0x1234u);
    const std::array<u8, 4> sel_cb{0, 1, 0x99, 0x07};
    set_entity_callback(sel_cb.data(), actor.data());
    CHECK(actor[kActorCallbackIndexOffset] == 0x07u);

    std::array<u8, 0x50> camera{};
    std::array<u8, 0x10> bias{};
    std::array<u8, 0x10> orbit{};
    write_at<u16>(camera.data(), kCameraAngleXOffset, 100u);
    write_at<u16>(bias.data(), kCameraAngleXOffset, 10u);
    CHECK(camera_step_axis(camera.data(), bias.data(), orbit.data(), kCameraAngleXOffset, kCameraOrbitBiasXOffset, 150,
                           20) == 1u);
    CHECK(read_at<u16>(camera.data(), kCameraAngleXOffset) == 120u);
    CHECK(camera_step_axis(camera.data(), bias.data(), orbit.data(), kCameraAngleXOffset, kCameraOrbitBiasXOffset, 150,
                           40) == 0u);
    CHECK(read_at<u16>(camera.data(), kCameraAngleXOffset) == 150u);
    CHECK(read_at<u16>(orbit.data(), kCameraAngleXOffset) == static_cast<u16>(150 + 10 + kCameraOrbitBiasXOffset));

    i32 remaining = 0;
    std::array<u8, 0x10> origin{};
    std::array<u8, 0x10> step{};
    std::array<u8, 0xA0> scroll_actor{};
    scroll_actor[kScrollDirectionOffset] = 2u;
    scroll_actor[kScrollMoveModeOffset] = 0u;
    const std::array<u8, 4> speed_scale{2u, 1u, 1u, 1u};
    write_at<u16>(camera.data(), kCameraAngleZOffset, 0u);
    CHECK(camera_step_angle(90, 1, &remaining, origin.data(), step.data(), camera.data(), scroll_actor.data(),
                            speed_scale.data()));
    CHECK(remaining == 16); // 1 * (128 / (4 * 2))
}

} // namespace
