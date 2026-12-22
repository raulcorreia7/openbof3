#include <bof3/domain/area/actor_draw_queue.hpp>
#include <bof3/domain/area/actor_visibility.hpp>
#include <bof3/domain/area/cell_corners.hpp>
#include <bof3/domain/area/encounter_camera.hpp>
#include <bof3/domain/area/scene_extra_layout.hpp>
#include <bof3/domain/area/scene_party_setup.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::area_scene_extra_ops;

bof3::u8* g_self = nullptr;
bof3::i32 g_script_dir = -1;
bof3::i32 g_draw_modes = 0;
bof3::i32 g_grid_adds = 0;
bof3::i32 g_projects = 0;
bof3::i32 g_swaps = 0;
bof3::i32 g_clears = 0;
bof3::i32 g_palettes = 0;
bof3::i32 g_routes = 0;

void reset_counts() {
    g_self = nullptr;
    g_script_dir = -1;
    g_draw_modes = 0;
    g_grid_adds = 0;
    g_projects = 0;
    g_swaps = 0;
    g_clears = 0;
    g_palettes = 0;
    g_routes = 0;
}

} // namespace

TEST_CASE("area_scene_extra_ops: encounter camera, follower, queues, corners, scene party, and projection") {
    reset_counts();

    std::array<bof3::u8, 8 * kEncounterEnemyStride> enemies{};
    enemies[0] = 1u;
    std::array<bof3::u8, 64> placement{};
    const SVector cam_angle{};
    const std::array<Vec2i16, 4> enc_offsets{};
    const std::array<bof3::i16, 3> motion_offsets{10, 20, 30};
    bof3::i32 avg_height = -1;
    const EncounterCameraOps cam_ops{
        .enemies = enemies.data(),
        .placement = placement.data(),
        .camera_angle = &cam_angle,
        .encounter_offsets = enc_offsets.data(),
        .motion_offsets = motion_offsets.data(),
        .average_height = &avg_height,
        .height_sample = [](bof3::i32, bof3::i32) { return 64; },
        .count_order = [](bof3::i32) -> bof3::u8 { return 1u; },
        .rot_matrix = [](const SVector*, Matrix3x3* m) { *m = Matrix3x3{}; },
        .apply_matrix = [](const Matrix3x3*, const SVector*, Vector3i32* o) { *o = Vector3i32{}; },
        .set_rot_matrix = [](const Matrix3x3*) {},
        .set_trans_matrix = [](const Matrix3x3*) {},
    };
    camera_set_encounter(cam_ops, 0);
    CHECK(avg_height == 64);

    std::array<bof3::u8, 0x410> game{};
    std::array<bof3::u8, 0x700> save{};
    bof3::u8* member0 = game.data();
    write_at<bof3::u8*>(game.data(), kGameCurrentOffset, game.data() + kPartyMemberStride);
    game[kPartyMemberStride + kPartyMemberFieldStepOffset] = 0xF0u;
    game[kPartyMemberStride + kPartyMemberCharIndexOffset] = 0u;
    game[kActorVarsOffset + 2u] = 1u;
    game[kActorDirectionOffset] = 5u;
    g_self = member0;
    const bool triggered = try_follower_idle_action(
        game.data(), save.data(), kGameRequestIdle, []() { return g_self; }, []() { return 0; },
        [](bof3::i32 dir) { g_script_dir = dir; });
    CHECK(triggered);
    CHECK(g_script_dir == 5);
    CHECK(game[kPartyMemberStride + kPartyMemberFieldModeOffset] == kFollowerActionMode);

    game[kGamePartySizeOffset] = 2u;
    game[kPartyMemberStride + kActorFlagsOffset] = kActorFlagHidden;
    queue_party_draw(
        game.data(), kGameRequestIdle, [](bof3::u8* m) { g_self = m; }, []() { ++g_draw_modes; },
        []() { ++g_grid_adds; });
    CHECK(g_grid_adds == 1);

    std::array<bof3::u8, kEntityMax * kActorStride> actors{};
    actors[kActorFlagsOffset] = kActorFlagInUse;
    actors[kActorVarsOffset + 3u] = 10u;
    actors[kActorStride + kActorFlagsOffset] = kActorFlagInUse;
    actors[kActorStride + kActorVarsOffset + 3u] = 7u;
    queue_actors(
        actors.data(), 6u, [](bof3::u8* a) { g_self = a; }, []() { return g_self; }, []() { ++g_projects; },
        []() { ++g_grid_adds; });
    CHECK(g_projects == 1);
    CHECK(g_grid_adds == 2);
    queue_battle_actors(
        actors.data(), [](bof3::u8* a) { g_self = a; }, []() { ++g_projects; }, []() { ++g_draw_modes; });
    CHECK(g_projects == 2);
    CHECK(g_draw_modes == 1);

    const auto get_code = [](bof3::i32 x, bof3::i32 y) -> bof3::u8 { return (x == 1 && y == 1) ? 0x23u : 0x00u; };
    CHECK(area_cell_test_corners(0x10000, 0x10000, 0, 0x20, 1u, get_code) == 0u);
    CHECK(area_cell_test_corners(0x28000, 0x28000, 1, 0x21, 0u, get_code) == 0u);

    std::array<bof3::u8, 16> reset_rec{};
    scene_clear_member_state(reset_rec.data());
    CHECK(reset_rec[4] == 3u);

    std::array<bof3::u8, 0x40> scratch{};
    std::array<bof3::u8, 0x40> area_load{};
    const std::array<bof3::u8, 6> script_bytes{0x32u, 10u, 20u, 0u, 1u, 7u};
    const std::array<const bof3::u8*, 1> scripts{script_bytes.data()};
    const std::array<bof3::uptr, 4> actor_indices{0x11u, 0x22u, 0x33u, 0x44u};
    write_at<const bof3::u8* const*>(area_load.data(), kAreaLoadScripts14Offset, scripts.data());
    write_at<const bof3::uptr*>(area_load.data(), kAreaLoadActorIndicesOffset, actor_indices.data());
    static bof3::u8* s_loads[1]{};
    s_loads[0] = area_load.data();
    game[kPartyMemberCharIdOffset] = 20u;
    game[kPartyMemberStride + kPartyMemberCharIdOffset] = 10u;
    std::array<bof3::u8, 0x200> palette{};
    const SceneSetupOps setup_ops{
        .game = game.data(),
        .save_data = save.data(),
        .scratch = scratch.data(),
        .get_area_loads = []() { return s_loads; },
        .area_id = 0u,
        .set_self = [](bof3::u8* m) { g_self = m; },
        .get_self = []() { return g_self; },
        .party_swap = [](bof3::i32, bof3::i32, bof3::i32) { ++g_swaps; },
        .battlers_clear_state = [](bof3::i32) { ++g_clears; },
        .palette_load = [](bof3::u8*, bof3::i32) { ++g_palettes; },
        .palette_stage = palette.data(),
        .scroll_start_route = [](bof3::i32) { ++g_routes; },
        .pack_addr = [](const void* p) { return static_cast<bof3::u32>(reinterpret_cast<bof3::uptr>(p)); },
    };
    CHECK(scene_setup_party(setup_ops, 0u) == 0);
    CHECK(g_swaps == 1);
    CHECK(g_clears == 2);
    CHECK(g_palettes == 2);
    CHECK(g_routes == 1);
    CHECK((read_at<bof3::u16>(game.data(), kGameFlagsOffset) & kGameFlagScrollLock) != 0u);
    CHECK((read_at<bof3::u16>(game.data(), kGameFlagsOffset) & kGameFlagScriptActive) != 0u);

    std::array<bof3::u8, kActorStride> vis_actor{};
    const std::array<bof3::u8, 4> table{0u, 1u, 0u, 0x10u};
    write_at<const bof3::u8*>(vis_actor.data(), kActorRange54Offset, table.data());
    std::array<bof3::u8, 16> area_map{};
    const std::array<bof3::u8, 8> margins{16u, 16u, 16u, 16u, 16u, 16u, 16u, 16u};
    bof3::u8 grid_count = 0u;
    std::array<bof3::u8*, kGridActorCapacity> grid_actors{};
    g_self = vis_actor.data();
    const ProjectVisibleOps vis_ops{
        .area_map = area_map.data(),
        .cull_margins = margins.data(),
        .area_draw_mode = 6u,
        .area_battle_sort_x = 0u,
        .grid_actor_count = &grid_count,
        .grid_actors = grid_actors.data(),
        .get_self = []() { return g_self; },
        .read_value = []() {},
        .gte_write = [](bof3::i32, bof3::u32) {},
        .gte_command = [](bof3::u32) {},
        .capture_projection = [](bof3::i32) {},
        .gte_read = [](bof3::i32 reg) -> bof3::u32 { return reg == 14 ? (100u | (80u << 16)) : 400u; },
    };
    actor_project_visible(vis_ops);
    CHECK(grid_count == 1u);
    CHECK(grid_actors[0] == vis_actor.data());
    CHECK(read_at<bof3::i32>(vis_actor.data(), kActorScreenDepthOffset) == 100);
}
