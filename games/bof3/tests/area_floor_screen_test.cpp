#include <bof3/domain/area/floor_quad.hpp>
#include <bof3/domain/area/screen_slide.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::area;

struct TestState {
    std::array<bof3::u8, 1024> arena{};
    bof3::u8* cursor = nullptr;
    bof3::i32 draw_modes = 0;
    bof3::i32 gfx_prims = 0;
    bof3::i32 cell_prims = 0;
    bof3::i32 apply_tiles = 0;
    bof3::u32 last_tile = 0u;
    bof3::i32 se_calls = 0;
    bof3::u16 last_se = 0u;
    bof3::i32 update_calls = 0;
};

TestState g_state{};

void reset_state() {
    g_state = {};
    g_state.cursor = g_state.arena.data();
}

PrimOps make_ops() {
    return PrimOps{
        .cursor = &g_state.cursor,
        .set_draw_mode = [](void*, bof3::i32, bof3::i32, bof3::i32, void*) { ++g_state.draw_modes; },
        .set_poly_ft4 = [](void*) {},
        .set_shade_tex = [](void*, bof3::i32) {},
        .gfx_add_prim =
            [](bof3::u32, bof3::i32 size) {
                ++g_state.gfx_prims;
                g_state.cursor += size;
            },
        .cell_add_prim =
            [](bof3::i32, bof3::i32, bof3::i32, bof3::i32 size) {
                ++g_state.cell_prims;
                g_state.cursor += size;
            },
        .apply_tile_to_quad =
            [](bof3::u32 tile, void*, bof3::i32) {
                ++g_state.apply_tiles;
                g_state.last_tile = tile;
            },
        .height_sample = [](bof3::i32, bof3::i32) { return 40; },
        .rot_trans_pers4 =
            [](SVector*, SVector*, SVector*, SVector*, bof3::i32*, bof3::i32*, bof3::i32*, bof3::i32*, bof3::i32* depth,
               bof3::i32* flag) {
                *depth = 10;
                *flag = 0;
            },
        .get_tpage = [](bof3::i32, bof3::i32, bof3::i32, bof3::i32) -> bof3::u16 { return 0x20u; },
    };
}

} // namespace

TEST_CASE("area screen_slide: up and down boundaries") {
    reset_state();
    std::array<bof3::u8, 0x44> actor{};

    write_at<bof3::i16>(actor.data(), kActorScreenYOffset, -0x10);
    slide_screen_step(
        actor.data(), kGameRequestIdle, kSlideStepFull, SlideDirection::Up,
        [](bof3::u16 se) {
            ++g_state.se_calls;
            g_state.last_se = se;
        },
        []() { ++g_state.update_calls; });
    CHECK(read_at<bof3::i16>(actor.data(), kActorScreenYOffset) == 0x10);
    CHECK(actor[kActorStepOffset] == 1u);
    CHECK(g_state.se_calls == 1);
    CHECK(g_state.last_se == kAreaSeSlideDone);
    CHECK(g_state.update_calls == 1);

    actor[kActorStepOffset] = 0u;
    write_at<bof3::i16>(actor.data(), kActorScreenYOffset, 0x10);
    slide_screen_step(
        actor.data(), 1u, static_cast<bof3::i16>(-kSlideStepHalf), SlideDirection::Down,
        [](bof3::u16) { ++g_state.se_calls; }, []() { ++g_state.update_calls; });
    CHECK(read_at<bof3::i16>(actor.data(), kActorScreenYOffset) == 0);
    CHECK(actor[kActorStepOffset] == 1u);
    CHECK(g_state.se_calls == 1);
    CHECK(g_state.update_calls == 2);
}

TEST_CASE("area floor_quad: area139 and area157 single quads") {
    reset_state();
    const auto ops = make_ops();
    std::array<bof3::u8, 0x44> actor{};
    std::array<SVector, 4> vectors{};
    write_at<bof3::i32>(actor.data(), kActorPosXOffset, 0x820000);
    write_at<bof3::i32>(actor.data(), kActorPosYOffset, 0x840000);
    write_at<bof3::i32>(actor.data(), kActorPosZOffset, 0x200000);
    write_at<bof3::i16>(actor.data(), kActorScreenXOffset, 0x12);
    write_at<bof3::i16>(actor.data(), kActorScreenYOffset, 0x08);
    actor[kActorDirectionOffset] = 0u;

    update_area139_floor_quad(ops, actor.data(), vectors.data());
    CHECK(g_state.cell_prims == 2);
    CHECK(g_state.last_tile == (kArea139FloorQuadPart | 0x12u));
    CHECK(vectors[0].z == -20 + kArea139TopZ);
    CHECK(vectors[2].z == -20 + kArea139BottomZ);

    std::array<bof3::u8, 66> spawns{};
    spawns[kArea157RowScaleOffset + 1u] = 2u;
    actor[kActorCounterOffset] = 1u;
    update_area157_floor_quad(ops, actor.data(), vectors.data(), spawns.data());
    CHECK(g_state.cell_prims == 4);
    CHECK(g_state.last_tile == kArea157TileBase);
    CHECK(vectors[0].z == 0x20 - kArea157ZHeight);
    CHECK(vectors[2].z == 0x20);
}

TEST_CASE("area floor_quad: area157 horizontal bias sign inversion and dual pairs") {
    reset_state();
    const auto ops = make_ops();
    std::array<bof3::u8, 0x44> actor{};
    std::array<SVector, 4> vectors{};
    const std::array<bof3::u8, 4> scales{1u, 0xFFu, 0u, 0u};

    write_at<bof3::i32>(actor.data(), kActorPosXOffset, 0x810000);
    write_at<bof3::i32>(actor.data(), kActorPosYOffset, 0x810000);
    write_at<bof3::i32>(actor.data(), kActorPosZOffset, 0x100000);
    write_at<bof3::i16>(actor.data(), kActorScreenXOffset, 0x20);
    write_at<bof3::i16>(actor.data(), kActorScreenYOffset, 0x04);
    write_at<bof3::u32>(actor.data(), kActorGravityOffset, 0x12340000u);
    actor[kActorDirectionOffset] = 1u;

    std::array<bof3::u8, 66> spawns{};
    spawns[kArea157RowScaleOffset] = 2u;
    update_area157_floor_quad(ops, actor.data(), vectors.data(), spawns.data());
    // Horizontal area157 uses product - 0x40 on near (v0) and product + 0x40 on far (v1).
    CHECK(vectors[0].x == (2 * 128) - (8 - kFloorHalfBias));
    CHECK(vectors[1].x == (1 * 128) - (8 + kFloorHalfBias));

    update_area169_floor_pair(ops, actor.data(), vectors.data(), scales.data());
    CHECK(g_state.gfx_prims == 3);
    CHECK(g_state.last_tile == ((1u << 21) | kArea169TileBase | (kArea169TileStart - 1u)));
    CHECK(vectors[0].z == 0x10 - kArea169ZHeight);

    update_area170_floor_pair(ops, actor.data(), vectors.data(), scales.data());
    CHECK(g_state.gfx_prims == 6);
    CHECK(g_state.last_tile == ((1u << 21) | kArea170TileBase | (kArea170TileStart - 1u)));
    CHECK(vectors[0].z == -20 - 0x10 - kArea170ZHeight);

    update_area174_floor_pair(ops, actor.data(), vectors.data(), scales.data());
    CHECK(g_state.cell_prims == 6);
    CHECK(g_state.last_tile == ((1u << 21) | 0x12340001u));
    CHECK(vectors[0].z == 0x10 - 0x20);
}
