#include <bof3/domain/area/overlay_fans.hpp>
#include <bof3/domain/area/overlay_floor_quads.hpp>
#include <bof3/domain/area/overlay_layout.hpp>
#include <bof3/domain/area/overlay_triggers.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::area_overlay_ops;

std::array<bof3::u8, 4096> g_arena{};
bof3::u8* g_cursor = nullptr;
bof3::i32 g_draw_modes = 0;
bof3::i32 g_gfx_prims = 0;
bof3::i32 g_cell_prims = 0;
bof3::i32 g_apply_tiles = 0;
bof3::i32 g_se_calls = 0;
bof3::u32 g_last_se = 0u;
bof3::i32 g_update_calls = 0;
bof3::i32 g_last_update_arg = 0;
bof3::i32 g_sprite_calls = 0;
bof3::i32 g_text_calls = 0;

void reset_state() {
    g_arena.fill(0u);
    g_cursor = g_arena.data();
    g_draw_modes = 0;
    g_gfx_prims = 0;
    g_cell_prims = 0;
    g_apply_tiles = 0;
    g_se_calls = 0;
    g_last_se = 0u;
    g_update_calls = 0;
    g_last_update_arg = 0;
    g_sprite_calls = 0;
    g_text_calls = 0;
}

PrimOps make_ops() {
    return PrimOps{
        .cursor = &g_cursor,
        .set_draw_mode = [](void*, bof3::i32, bof3::i32, bof3::i32, void*) { ++g_draw_modes; },
        .set_poly_g3 = [](void* p) { static_cast<bof3::u8*>(p)[kPrimCodeOffset] = 0x30u; },
        .set_poly_ft4 = [](void* p) { static_cast<bof3::u8*>(p)[kPrimCodeOffset] = 0x2Cu; },
        .set_semi_trans = [](void*, bof3::i32) {},
        .set_shade_tex = [](void*, bof3::i32) {},
        .gfx_add_prim =
            [](bof3::u32, bof3::i32 size) {
                ++g_gfx_prims;
                g_cursor += size;
            },
        .cell_add_prim =
            [](bof3::i32, bof3::i32, bof3::i32, bof3::i32 size) {
                ++g_cell_prims;
                g_cursor += size;
            },
        .apply_tile_to_quad = [](bof3::u32, void*, bof3::i32) { ++g_apply_tiles; },
        .height_sample = [](bof3::i32, bof3::i32) { return 64; },
        .rot_trans_pers4 =
            [](SVector*, SVector*, SVector*, SVector*, bof3::i32*, bof3::i32*, bof3::i32*, bof3::i32*, bof3::i32* depth,
               bof3::i32* flag) {
                *depth = 100;
                *flag = 0;
            },
        .rcos_fn = [](bof3::i32) { return 4096; },
        .rsin_fn = [](bof3::i32) { return 0; },
        .get_tpage = [](bof3::i32, bof3::i32, bof3::i32, bof3::i32) -> bof3::u16 { return 0x12u; },
        .project_world_point =
            [](void*, const bof3::u16* size, bof3::u16* scale) {
                scale[0] = size[0];
                scale[1] = size[1];
            },
        .camera_project_point =
            [](bof3::i32*, Vec2i16* screen) {
                screen->x = 100;
                screen->y = 80;
            },
        .camera_set_matrix = [](void*) {},
    };
}

} // namespace

TEST_CASE("area_overlay_ops: spawn slot, color fan, hop, banner, slides, and quad pairs") {
    reset_state();
    const auto ops = make_ops();

    std::array<bof3::u8, 0x20> slot{};
    write_at<bof3::u16>(slot.data(), kSpawnSlotRadiusOffset, 12u);
    slot[kSpawnSlotCoreShadeOffset] = 0x40u;
    slot[kSpawnSlotRimShadeOffset] = 0x10u;
    draw_spawn_slot(ops, slot.data(), 1u);
    CHECK(g_draw_modes == 1);
    CHECK(g_gfx_prims == 1 + kFanSegments);

    std::array<bof3::i32, 3> fan_pos{0, 0, 0};
    draw_color_fan(ops, fan_pos.data(), 16, 0b101, 0u);
    CHECK(g_draw_modes == 2);
    CHECK(g_gfx_prims == 2 + 2 * kFanSegments);

    std::array<bof3::u8, 0x150> actor{};
    std::array<bof3::u8, 0x150> member{};
    const std::array<bof3::u8, 4> speed_scale{1u, 1u, 1u, 2u};
    write_at<bof3::i8>(member.data(), kPartyFieldSlideCounterOffset, 5);
    hop_start(actor.data(), member.data(), speed_scale.data());
    CHECK(actor[kActorParamOffset] == kHopParamValue);
    CHECK(actor[kActorCounterOffset] == kHopFinalCounter);
    CHECK(read_at<bof3::i8>(member.data(), kPartyFieldSlideCounterOffset) == 3);

    write_at<bof3::i32>(actor.data(), kActorPosXOffset, 2 * kCoordUnit);
    write_at<bof3::i32>(actor.data(), kActorPosYOffset, 2 * kCoordUnit);
    actor[kActorDirectionOffset] = 0u;
    advance_outside_party_cell(actor.data(), 10 * kCoordUnit, 2 * kCoordUnit);
    CHECK(actor[kActorStepOffset] == 1u);

    actor[kActorStepOffset] = 0u;
    advance_when_party_near(
        actor.data(), (3 * kCoordUnit) | kCoordHalf, 2 * kCoordUnit, kGameRequestIdle,
        [](bof3::u32 se) {
            ++g_se_calls;
            g_last_se = se;
        },
        []() { ++g_update_calls; });
    CHECK(actor[kActorStepOffset] == 1u);
    CHECK(g_se_calls == 1);
    CHECK(g_last_se == kAreaSeDoorOpen);
    CHECK(g_update_calls == 1);

    write_at<bof3::u16>(actor.data(), kActorScreenYOffset, 0x70u);
    slide_screen_y(actor.data(), 0x10u, 0x80, []() { ++g_update_calls; });
    CHECK(actor[kActorStepOffset] == 2u);
    write_at<bof3::u16>(actor.data(), kActorScreenYOffset, 0x10u);
    slide_screen_down_16(
        actor.data(), kGameRequestIdle,
        [](bof3::u32 se) {
            ++g_se_calls;
            g_last_se = se;
        },
        []() { ++g_update_calls; });
    CHECK(actor[kActorStepOffset] == 1u);
    CHECK(g_last_se == kAreaSeSlideDone);

    write_at<bof3::u16>(actor.data(), kActorScreenYOffset, 0x10u);
    write_at<bof3::u16>(actor.data(), kActorSortKeyOffset, 0u);
    advance_countdown(
        actor.data(), 1u, [](bof3::u32) { ++g_se_calls; }, [](bof3::i32 arg) { g_last_update_arg = arg; });
    CHECK(g_last_update_arg == -1);

    static const std::array<bof3::u8, 8> msg_table{0x02u, 0x00u, 'H', 'i', 0u, 0u, 0u, 0u};
    draw_hud_banner(
        10, 20, 0u, [](bof3::i16, bof3::i16, bof3::i32) { ++g_sprite_calls; }, []() { return msg_table.data(); },
        [](bof3::i32, bof3::i32, bof3::i32, bof3::i32, const bof3::u8*) { ++g_text_calls; });
    CHECK(g_sprite_calls == 0);
    draw_hud_banner(
        10, 20, kAreaDrawBannerMask, [](bof3::i16, bof3::i16, bof3::i32) { ++g_sprite_calls; },
        []() { return msg_table.data(); },
        [](bof3::i32, bof3::i32, bof3::i32, bof3::i32, const bof3::u8*) { ++g_text_calls; });
    CHECK(g_sprite_calls == 2);
    CHECK(g_text_calls == 1);

    std::array<SVector, 4> scratch{};
    draw_floor_quad(ops, actor.data(), scratch.data(), kArea160FloorSpriteWord);
    CHECK(g_apply_tiles == 1);

    const std::array<bof3::u8, 8> scales{1u, 2u, 0u, 0u, 0u, 0u, 0u, 0u};
    update_terrain_pair(ops, actor.data(), scratch.data(),
                        TerrainPairParams{.scale_src = scales.data(), .init_z_from_actor = true});
    CHECK(g_apply_tiles == 3);
    CHECK(g_cell_prims == 4);

    write_at<bof3::u16>(actor.data(), kActorSortKeyOffset, 1u);
    update_floor_pair(ops, actor.data(), scratch.data(),
                      FloorPairParams{.top_z = kArea147TopZOffset,
                                      .extra_z = kArea147ExtraZOffset,
                                      .layer_arg = 2,
                                      .scale_src = scales.data(),
                                      .extra_quads_bytes = scales.data(),
                                      .base_tile_word = kArea147FloorPartWord,
                                      .use_extra_z = true});
    CHECK(g_apply_tiles == 6);
    CHECK(g_cell_prims == 7);
}
