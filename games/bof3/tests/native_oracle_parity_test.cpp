#include <bof3/compat/angel_adult_factory.hpp>
#include <bof3/compat/battle.hpp>
#include <bof3/compat/cell.hpp>
#include <bof3/compat/dragnier_desert_myria.hpp>
#include <bof3/compat/dragon.hpp>
#include <bof3/compat/epilogue_state.hpp>
#include <bof3/compat/height.hpp>
#include <bof3/compat/input.hpp>
#include <bof3/compat/manor_wyndia.hpp>
#include <bof3/compat/mine.hpp>
#include <bof3/compat/progression.hpp>
#include <bof3/compat/sea_voyage_ship.hpp>
#include <bof3/compat/shop.hpp>
#include <bof3/compat/tower_contest_rhapala.hpp>
#include <bof3/compat/woods.hpp>
#include <bof3/field_triggers.hpp>
#include <bof3/map_geometry.hpp>
#include <bof3/rpg_formulas.hpp>

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <vector>

namespace {

using namespace bof3;

CellFlags decode_raw_cell_for_oracle(u8 code) noexcept {
    CellFlags flags = CellFlags::None;
    if (compat::cell_is_blocked(code)) flags |= CellFlags::Blocked;
    switch (code & 0xf0u) {
    case 0x20u:
        flags |= CellFlags::SplitLayer;
        if ((code & 1u) != 0u) flags |= CellFlags::SplitLayerOdd;
        break;
    case 0x70u:
        flags |= CellFlags::Ledge;
        break;
    case 0x80u:
        flags |= CellFlags::Hazard;
        break;
    case 0xb0u:
        flags |= CellFlags::Ladder;
        for (u8 facing = 0u; facing < 8u; ++facing) {
            if (compat::ladder_accepts_facing(code, facing)) flags |= ladder_facing_flag(facing);
        }
        break;
    case 0xc0u:
        flags |= CellFlags::Threshold;
        break;
    default:
        break;
    }
    if (code != 0u && flags == CellFlags::None) flags |= CellFlags::Special;
    return flags;
}

TEST_CASE("native_oracle: CellFlags bit-exact parity across all 256 cell codes") {
    for (u32 a = 0; a < 256u; ++a) {
        const auto fa = decode_cell_code_flags(static_cast<u8>(a));
        CHECK(fa == decode_raw_cell_for_oracle(static_cast<u8>(a)));
        CHECK(has_flag(fa, CellFlags::Blocked) == compat::cell_is_blocked(static_cast<u8>(a)));
        CHECK(is_cell_ordinary(fa) == (a == 0u));
        for (u8 facing = 0u; facing < 8u; ++facing) {
            CHECK(is_ladder_facing_allowed(fa, facing) == compat::ladder_accepts_facing(static_cast<u8>(a), facing));
            CHECK(is_ladder_climb_up_allowed(fa, facing) ==
                  compat::ladder_accepts_climb_up(static_cast<u8>(a), facing));
        }
        for (u32 b = 0; b < 256u; ++b) {
            const auto fb = decode_cell_code_flags(static_cast<u8>(b));
            CHECK(is_split_layer_passable(fa, fb) ==
                  compat::player_split_layer_passable(static_cast<u8>(a), static_cast<u8>(b)));
        }
    }
}

TEST_CASE("native_oracle: float terrain heightfield & step rise exact parity") {
    constexpr u32 kW = 6u;
    constexpr u32 kH = 6u;
    std::vector<std::array<i8, 4>> raw_corners(kW * kH);
    std::vector<i8> raw_offsets(kW * kH);
    std::vector<std::array<f32, 4>> float_corners(kW * kH);
    std::vector<std::array<f32, 4>> float_lifted(kW * kH);

    // Deterministic mix of flat terraces, slopes, cliffs, negative dips, and lift offsets (including 8-bit wrap).
    for (u32 y = 0; y < kH; ++y) {
        for (u32 x = 0; x < kW; ++x) {
            const usize idx = y * kW + x;
            const i8 base = static_cast<i8>(((x * 7 + y * 13) % 41) - 16);
            raw_corners[idx] = {base, static_cast<i8>(base + static_cast<i8>((x + y) % 5)),
                                static_cast<i8>(base - static_cast<i8>(y % 3)),
                                static_cast<i8>(base + static_cast<i8>(x % 4))};
            if ((x + y) % 3 == 0) {
                raw_offsets[idx] = 4;
            } else if (x == 5 && y == 5) {
                raw_offsets[idx] = -128;
            } else {
                raw_offsets[idx] = 0;
            }
            for (usize c = 0; c < 4u; ++c) {
                float_corners[idx][c] = static_cast<f32>(raw_corners[idx][c]) / 16.0f;
                float_lifted[idx][c] =
                    static_cast<f32>(static_cast<i8>(raw_corners[idx][c] + raw_offsets[idx])) / 16.0f;
            }
        }
    }

    for (u32 y = 0; y < kH; ++y) {
        for (u32 x = 0; x < kW; ++x) {
            for (const f32 fx : {0.0f, 0.25f, 0.5f, 0.75f}) {
                for (const f32 fy : {0.0f, 0.25f, 0.5f, 0.75f}) {
                    const Vec2 pos{static_cast<f32>(x) + fx, static_cast<f32>(y) + fy};
                    const i32 fix_x = static_cast<i32>(pos.x * 65536.0f);
                    const i32 fix_y = static_cast<i32>(pos.y * 65536.0f);
                    for (const bool lift : {false, true}) {
                        const auto& corners = lift ? float_lifted : float_corners;
                        const f32 nat_h = sample_terrain_height(kW, kH, corners, pos);
                        const i16 ora_h =
                            compat::sample_area_height(kW, kH, raw_corners, raw_offsets, fix_x, fix_y, lift);
                        CHECK(nat_h == static_cast<f32>(ora_h) / 512.0f);
                        for (u8 mode = 0u; mode < 8u; ++mode) {
                            const auto nat_s = sample_terrain_step(kW, kH, corners, pos, mode);
                            const auto ora_s = compat::sample_area_step_height(kW, kH, raw_corners, raw_offsets, fix_x,
                                                                               fix_y, mode, lift);
                            CHECK(nat_s.is_step == ora_s.is_step);
                            CHECK(nat_s.too_high() == ora_s.too_high());
                            CHECK(nat_s.rise_tiles == static_cast<f32>(ora_s.height) / 512.0f);
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("native_oracle: SCENA00-SCENA19 FieldTrigger exact 0-drift equivalence") {
    constexpr f32 kEps = 1.0f / 65536.0f;

    // SCENA00: Mine
    for (const u32 area : {2u, 24u, 4u}) {
        for (const u32 room : {0u, 1u}) {
            for (const bool met : {false, true}) {
                for (const bool esc : {false, true}) {
                    for (const f32 x : {19.5f, 20.0f - kEps, 20.0f, 20.5f, 21.0f, 42.9f, 43.0f, 43.5f, 44.0f}) {
                        TriggerContext ctx{};
                        ctx.room = room;
                        ctx.flags = (met ? (u64{1} << 6u) : 0u) | (esc ? (u64{1} << 7u) : 0u);
                        const auto nat = evaluate_trigger_point(0u, area, TriggerPhase::Step, {x, 5.0f}, ctx);
                        const auto ora = compat::mine_step(area, room, x, met, esc);
                        CHECK(nat.scene == ora.scene);
                        CHECK(nat.blocks_step == ora.blocks_step);
                        CHECK(nat.script_active == ora.script_active);
                    }
                }
            }
        }
    }

    // SCENA01: Woods step & cell triggers
    struct WoodsProbe {
        u32 area;
        Vec2 pos;
        u64 flags;
    };
    const std::vector<WoodsProbe> woods_probes{
        {10u, {105.5f, 6.5f}, 0u},
        {10u, {105.5f, 6.5f}, u64{1} << 28u},
        {10u, {105.0f, 6.5f}, 0u},
        {7u, {0.5f, 20.0f}, 0u},
        {7u, {21.5f, 1.0f}, 0u},
        {7u, {39.5f, 25.5f}, 0u},
        {7u, {39.5f, 25.5f}, u64{1} << 27u},
        {8u, {84.5f, 28.5f}, 0u},
        {8u, {86.0f, 29.0f}, u64{1} << 6u},
        {8u, {86.0f, 29.0f}, (u64{1} << 6u) | (u64{1} << 5u)},
        {19u, {27.0f, 27.5f}, u64{1} << 27u},
        {19u, {22.0f, 13.0f}, u64{1} << 2u},
        {23u, {73.0f, 13.0f}, 0u},
        {22u, {81.5f, 32.0f}, u64{1} << 12u},
        {22u, {2.5f, 7.5f}, (u64{1} << 12u) | (u64{1} << 13u)},
        {22u, {48.0f, 8.5f}, (u64{1} << 12u) | (u64{1} << 13u)},
        {22u, {61.0f, 11.0f}, (u64{1} << 12u) | (u64{1} << 13u) | (u64{1} << 15u)},
        {96u, {1.5f, 18.0f}, 0u},
    };
    for (const auto& p : woods_probes) {
        for (const f32 dx : {-0.5f, -kEps, 0.0f, kEps, 0.5f}) {
            const Vec2 pt{p.pos.x + dx, p.pos.y};
            TriggerContext ctx{};
            ctx.flags = p.flags;
            const auto nat = evaluate_trigger_point(1u, p.area, TriggerPhase::Step, pt, ctx);
            const auto ora = compat::woods_step(p.area, pt.x, pt.y, p.flags);
            CHECK(nat.scene == ora.scene);
            CHECK(nat.sub_step == ora.sub_step);
            CHECK(nat.warp_area == ora.warp_area);
            CHECK(nat.warp_pos.x == ora.warp_x);
            CHECK(nat.warp_pos.y == ora.warp_y);
            CHECK(nat.warp_facing == ora.warp_facing);
            CHECK(nat.set_flag == ora.set_flag);
            CHECK(nat.blocks_step == ora.blocks_step);
            CHECK(nat.script_active == ora.script_active);
        }
    }
    for (const u32 cx : {49u, 50u, 51u, 52u}) {
        for (const u32 f : {1u, 7u}) {
            for (const u64 flags : {u64{0}, u64{1} << 3u, (u64{1} << 3u) | (u64{1} << 4u)}) {
                TriggerContext ctx{};
                ctx.facing = f;
                ctx.flags = flags;
                const auto nat =
                    evaluate_trigger_point(1u, 8u, TriggerPhase::CellInteract, {static_cast<f32>(cx), 22.0f}, ctx);
                const auto ora = compat::woods_cell(8u, cx, 22u, f, flags);
                CHECK(nat.scene == ora.scene);
                CHECK(nat.blocks_step == ora.blocks_step);
            }
        }
    }

    // SCENA02: Manor
    for (const auto& [area, room, party, sv1, pos, flags] : std::vector<std::tuple<u32, u32, u32, u32, Vec2, u64>>{
             {3u, 0u, 3u, 0u, {86.0f, 29.0f}, u64{1} << 0x1fu},
             {15u, 0u, 3u, 0u, {55.0f, 81.5f}, 0u},
             {26u, 0u, 3u, 0u, {52.5f, 8.0f}, u64{1} << 0x32u},
             {26u, 0u, 3u, 0u, {52.5f, 8.0f}, (u64{1} << 0x32u) | (u64{1} << 7u) | (u64{1} << 0x34u)},
             {26u, 1u, 3u, 0u, {7.0f, 15.5f}, u64{1} << 0x34u},
             {26u, 0u, 3u, 0u, {30.0f, 50.5f}, u64{1} << 7u},
             {26u, 0u, 3u, 0u, {53.5f, 77.0f}, 0u},
             {26u, 0u, 3u, 0u, {38.0f, 76.5f}, 0u},
             {26u, 0u, 3u, 0u, {49.0f, 41.5f}, 0u},
             {26u, 0u, 3u, 0u, {49.5f, 36.5f}, 0u},
             {26u, 0u, 3u, 0u, {59.5f, 40.0f}, 0u},
             {26u, 0u, 3u, 0u, {41.5f, 82.0f}, 0u},
             {26u, 0u, 3u, 0u, {42.5f, 82.0f}, u64{1} << 0x25u},
             {26u, 0u, 3u, 1u, {42.5f, 82.0f}, 0u},
             {27u, 0u, 3u, 0u, {40.5f, 38.0f}, 0u},
             {27u, 0u, 2u, 0u, {28.0f, 28.5f}, 0u},
             {27u, 0u, 3u, 0u, {28.0f, 28.5f}, 0u},
             {27u, 0u, 3u, 0u, {24.0f, 38.0f}, 0u},
             {27u, 0u, 3u, 0u, {10.0f, 65.0f}, 0u},
             {27u, 0u, 3u, 0u, {13.5f, 4.0f}, 0u},
             {27u, 0u, 3u, 0u, {58.0f, 72.5f}, 0u},
             {27u, 0u, 3u, 0u, {32.5f, 53.0f}, 0u},
             {28u, 0u, 3u, 0u, {35.5f, 95.5f}, 0u},
         }) {
        TriggerContext ctx{};
        ctx.room = room;
        ctx.party_size = party;
        ctx.script_var1 = sv1;
        ctx.flags = flags;
        const auto nat = evaluate_trigger_point(2u, area, TriggerPhase::Step, pos, ctx);
        const auto ora = compat::manor_step(area, room, party, sv1, pos.x, pos.y, flags);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.warp_area == ora.warp_area);
        CHECK(nat.warp_pos.x == ora.warp_x);
        CHECK(nat.warp_pos.y == ora.warp_y);
        CHECK(nat.warp_facing == ora.warp_facing);
        CHECK(nat.blocks_step == ora.blocks_step);
        CHECK(nat.script_active == ora.script_active);
    }

    // SCENA03: Wyndia step, arrive, cell
    for (const auto& [area, room, pos, flags] : std::vector<std::tuple<u32, u32, Vec2, u64>>{
             {37u, 0u, {33.0f, 65.5f}, 0u},
             {41u, 0u, {92.0f, 8.0f}, 0u},
             {50u, 0u, {21.5f, 53.0f}, u64{1} << 26u},
             {51u, 0u, {3.0f, 6.0f}, 0u},
             {51u, 0u, {4.0f, 4.0f}, u64{1} << 0u},
             {69u, 0u, {58.5f, 61.0f}, 0u},
             {69u, 0u, {32.0f, 2.5f}, 0u},
             {69u, 0u, {32.0f, 76.5f}, 0u},
             {99u, 2u, {10.5f, 37.0f}, 0u},
             {99u, 3u, {6.0f, 11.5f}, u64{1} << 27u},
             {99u, 3u, {6.0f, 11.5f}, (u64{1} << 27u) | (u64{1} << 28u)},
         }) {
        TriggerContext ctx{};
        ctx.room = room;
        ctx.flags = flags;
        const auto nat = evaluate_trigger_point(3u, area, TriggerPhase::Step, pos, ctx);
        const auto ora = compat::wyndia_step(area, room, pos.x, pos.y, flags);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.set_flag == ora.set_flag);
        CHECK(nat.message_id == ora.message_id);
        CHECK(nat.blocks_step == ora.blocks_step);
    }
    {
        TriggerContext ctx{};
        const auto nat = evaluate_trigger_point(3u, 71u, TriggerPhase::Arrive, {15.0f, 73.0f}, ctx);
        const auto ora = compat::wyndia_arrive(71u, 15.0f, 73.0f, 0u);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        ctx.facing = 1u;
        const auto cnat = evaluate_trigger_point(3u, 99u, TriggerPhase::CellInteract, {35.0f, 79.0f}, ctx);
        const auto cora = compat::wyndia_cell(99u, 35u, 79u, 1u);
        CHECK(cnat.scene == cora.scene);
        CHECK(cnat.message_id == cora.message_id);
    }

    // SCENA04..06: Tower, Contest, Rhapala
    for (u32 f = 0; f < 8u; ++f) {
        TriggerContext ctx{};
        ctx.facing = f;
        const auto nat = evaluate_trigger_point(4u, 40u, TriggerPhase::Step, {88.0f, 20.0f}, ctx);
        const auto ora = compat::tower_step(40u, f, 88.0f, 20.0f, 0u);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.set_flag == ora.set_flag);
        CHECK(nat.blocks_step == ora.blocks_step);
    }
    {
        TriggerContext ctx{};
        ctx.facing = 5u;
        const auto nat = evaluate_trigger_point(4u, 48u, TriggerPhase::CellInteract, {0x83, 6}, ctx);
        const auto ora = compat::tower_cell(48u, 0x83u, 6u, 5u);
        CHECK(nat.scene == ora.scene);
    }
    for (const auto& [area, pos, flags] : std::vector<std::tuple<u32, Vec2, u64>>{
             {49u, {77.5f, 35.0f}, u64{1} << 9u},
             {52u, {148.0f, 6.5f}, 0u},
             {52u, {133.0f, 12.5f}, u64{1} << 5u},
             {52u, {133.0f, 24.0f}, u64{1} << 5u},
             {67u, {30.0f, 52.5f}, 0u},
             {68u, {28.0f, 36.0f}, 0u},
             {78u, {40.5f, 127.0f}, u64{1} << 61u},
             {78u, {31.5f, 114.0f}, u64{1} << 61u},
             {78u, {31.5f, 114.0f}, (u64{1} << 61u) | (u64{1} << 50u)},
         }) {
        TriggerContext ctx{};
        ctx.flags = flags;
        const auto nat = evaluate_trigger_point(5u, area, TriggerPhase::Step, pos, ctx);
        const auto ora = compat::contest_step(area, pos.x, pos.y, flags);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.blocks_step == ora.blocks_step);
    }
    for (const auto& [area, pos, flags] : std::vector<std::tuple<u32, Vec2, u64>>{
             {39u, {49.5f, 40.0f}, 0u},
             {39u, {68.0f, 55.5f}, u64{1} << 7u},
             {57u, {45.0f, 82.0f}, u64{1} << 16u},
             {67u, {30.0f, 31.5f}, 0u},
             {77u, {49.5f, 6.0f}, u64{1} << 39u},
             {77u, {27.5f, 6.0f}, u64{1} << 39u},
             {94u, {67.5f, 51.0f}, u64{1} << 13u},
             {94u, {28.0f, 62.0f}, 0u},
             {94u, {28.0f, 62.0f}, u64{1} << 30u},
         }) {
        TriggerContext ctx{};
        ctx.flags = flags;
        const auto nat = evaluate_trigger_point(6u, area, TriggerPhase::Step, pos, ctx);
        const auto ora = compat::rhapala_step(area, pos.x, pos.y, flags);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.set_flag == ora.set_flag);
        CHECK(nat.blocks_step == ora.blocks_step);
    }

    // SCENA07..09: Angel, Adult, Factory
    for (const auto& [area, f, garr, pos, flags] : std::vector<std::tuple<u32, u32, bool, Vec2, u64>>{
             {74u, 1u, true, {52.5f, 20.0f}, u64{1} << 4u},
             {82u, 1u, false, {35.0f, 61.0f}, u64{1} << 4u},
             {82u, 1u, true, {35.0f, 61.0f}, u64{1} << 4u},
             {85u, 1u, true, {38.0f, 28.5f}, 0u},
             {105u, 3u, true, {10.0f, 30.0f}, 0u},
             {175u, 1u, true, {30.0f, 34.0f}, u64{1} << 0u},
         }) {
        TriggerContext ctx{};
        ctx.facing = f;
        ctx.has_garr = garr;
        ctx.flags = flags;
        const auto nat = evaluate_trigger_point(7u, area, TriggerPhase::Step, pos, ctx);
        const auto ora = compat::angel_step(area, f, garr, pos.x, pos.y, flags);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.message_id == ora.message_id);
        CHECK(nat.blocks_step == ora.blocks_step);
    }
    {
        TriggerContext ctx{};
        const auto nat = evaluate_trigger_point(7u, 103u, TriggerPhase::Arrive, {75.0f, 31.0f}, ctx);
        const auto ora = compat::gisshan_arrive(103u, 75.0f, 31.0f, 0u);
        CHECK(nat.scene == ora.scene);
    }
    for (const auto& [area, room, leader, pos, flags] : std::vector<std::tuple<u32, u32, u32, Vec2, u64>>{
             {37u, 0u, 0u, {33.0f, 65.5f}, u64{1} << 0x2eu},
             {39u, 0u, 0u, {49.5f, 40.0f}, 0u},
             {41u, 0u, 0u, {64.0f, 40.0f}, u64{1} << 0x38u},
             {46u, 0u, 0u, {16.0f, 34.5f}, u64{1} << 0x23u},
             {49u, 0u, 0u, {40.0f, 45.0f}, 0u},
             {59u, 0u, 0u, {72.0f, 10.0f}, u64{1} << 0x3au},
             {119u, 0u, 0u, {67.0f, 61.0f}, u64{1} << 0x3du},
             {82u, 0u, 2u, {35.0f, 61.0f}, 0u},
             {82u, 0u, 0u, {35.0f, 61.0f}, 0u},
             {82u, 0u, 2u, {35.0f, 66.0f}, u64{1} << 0x20u},
         }) {
        TriggerContext ctx{};
        ctx.room = room;
        ctx.facing = 1u;
        ctx.leader_id = leader;
        ctx.flags = flags;
        const auto nat = evaluate_trigger_point(9u, area, TriggerPhase::Step, pos, ctx);
        const auto ora = compat::factory_step(area, room, 1u, leader, pos.x, pos.y, flags);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.set_flag == ora.set_flag);
        CHECK(nat.blocks_step == ora.blocks_step);
    }

    // SCENA10..12: Sea, Voyage, Ship
    for (const auto& [area, room, pos, flags] : std::vector<std::tuple<u32, u32, Vec2, u64>>{
             {75u, 1u, {3.5f, 108.0f}, 0u},
             {82u, 0u, {35.0f, 61.0f}, 0u},
             {82u, 0u, {69.5f, 36.0f}, u64{1} << 0x3du},
             {120u, 0u, {5.5f, 18.0f}, 0u},
             {120u, 5u, {43.5f, 117.0f}, u64{1} << 0x3bu},
             {128u, 0u, {26.0f, 17.5f}, u64{1} << 0x0bu},
             {128u, 3u, {82.0f, 8.0f}, u64{1} << 0x0cu},
         }) {
        TriggerContext ctx{};
        ctx.room = room;
        ctx.facing = 1u;
        ctx.has_garr = true;
        ctx.flags = flags;
        const auto nat = evaluate_trigger_point(10u, area, TriggerPhase::Step, pos, ctx);
        const auto ora = compat::sea_step(area, room, 1u, true, pos.x, pos.y, flags);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.set_flag == ora.set_flag);
        CHECK(nat.clear_flag == ora.clear_flag);
        CHECK(nat.warp_area == ora.warp_area);
        CHECK(nat.blocks_step == ora.blocks_step);
    }
    for (u32 f = 0; f < 8u; ++f) {
        TriggerContext ctx{};
        ctx.facing = f;
        const auto nat = evaluate_trigger_point(11u, 121u, TriggerPhase::Arrive, {20.0f, 10.0f}, ctx);
        const auto ora = compat::voyage_arrive(121u, f, 20.0f, 10.0f, 0u);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
    }
    for (const auto& [area, pos, z, flags] : std::vector<std::tuple<u32, Vec2, f32, u64>>{
             {134u, {32.0f, 37.0f}, 0.0f, 0u},
             {134u, {47.0f, 41.5f}, 100.0f, u64{1} << 1u},
             {134u, {47.0f, 41.5f}, 600.0f, u64{1} << 1u},
             {133u, {52.0f, 41.5f}, 0.0f, 0u},
             {136u, {28.0f, 9.0f}, 0.0f, u64{1} << 0x25u},
             {188u, {29.0f, 4.0f}, 0.0f, 0u},
             {188u, {58.0f, 72.0f}, 0.0f, 0u},
             {188u, {55.0f, 63.5f}, 0.0f, 0u},
         }) {
        TriggerContext ctx{};
        ctx.z = z;
        ctx.flags = flags;
        const auto nat = evaluate_trigger_point(12u, area, TriggerPhase::Step, pos, ctx);
        const auto ora = compat::ship_step(area, pos.x, pos.y, z, flags);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.set_flag == ora.set_flag);
        CHECK(nat.blocks_step == ora.blocks_step);
    }

    // SCENA13..15: Dragnier, Desert, Myria
    for (const auto& [area, room, leader, pos, flags] : std::vector<std::tuple<u32, u32, u32, Vec2, u64>>{
             {86u, 1u, 0u, {66.5f, 59.0f}, 0u},
             {112u, 4u, 0u, {55.0f, 51.0f}, 0u},
             {127u, 0u, 0u, {3.5f, 7.0f}, 0u},
             {143u, 0u, 0u, {59.5f, 32.0f}, 0u},
             {143u, 0u, 0u, {59.5f, 32.0f}, (u64{1} << 20u) | (u64{1} << 29u)},
             {143u, 1u, 0u, {66.5f, 101.0f}, 0u},
             {144u, 2u, 2u, {37.5f, 29.5f}, 0u},
             {144u, 2u, 8u, {37.5f, 29.5f}, u64{1} << 0x18u},
             {144u, 2u, 7u, {37.5f, 29.5f}, (u64{1} << 0x18u) | (u64{1} << 0x19u) | (u64{1} << 0x1au)},
             {145u, 0u, 0u, {11.0f, 99.0f}, 0u},
             {151u, 0u, 0u, {20.5f, 20.0f}, 0u},
             {155u, 0u, 0u, {2.5f, 49.0f}, 0u},
         }) {
        TriggerContext ctx{};
        ctx.room = room;
        ctx.facing = (area == 112u) ? 2u : 0u;
        ctx.leader_id = leader;
        ctx.colony_event_45 = true;
        ctx.flags = flags;
        const auto nat = evaluate_trigger_point(13u, area, TriggerPhase::Step, pos, ctx);
        const auto ora = compat::dragnier_step(area, room, ctx.facing, leader, true, pos.x, pos.y, flags);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.set_flag == ora.set_flag);
        CHECK(nat.setup_party == ora.setup_party);
        CHECK(nat.blocks_step == ora.blocks_step);
    }
    for (const auto& [area, room, pos, flags] : std::vector<std::tuple<u32, u32, Vec2, u64>>{
             {141u, 0u, {78.0f, 10.0f}, 0u},
             {141u, 0u, {70.0f, 10.0f}, u64{1} << 21u},
             {141u, 0u, {60.0f, 10.0f}, (u64{1} << 21u) | (u64{1} << 22u)},
             {141u, 1u, {50.0f, 50.0f}, 0u},
             {142u, 1u, {20.0f, 28.0f}, 0u},
             {142u, 3u, {40.0f, 39.0f}, 0u},
             {148u, 0u, {19.0f, 28.5f}, 0u},
             {172u, 0u, {10.0f, 64.0f}, 0u},
             {191u, 0u, {30.0f, 21.0f}, u64{1} << 8u},
         }) {
        TriggerContext ctx{};
        ctx.room = room;
        ctx.dream_event_7a = true;
        ctx.flags = flags;
        const auto nat = evaluate_trigger_point(14u, area, TriggerPhase::Arrive, pos, ctx);
        const auto ora = compat::desert_arrive(area, room, true, pos.x, pos.y, flags);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.blocks_step == ora.blocks_step);
    }
    for (const auto& [pos, flags] : std::vector<std::pair<Vec2, u64>>{
             {{68.0f, 4.0f}, 0u},
             {{83.0f, 47.0f}, u64{1} << 2u},
             {{36.0f, 58.0f}, (u64{1} << 2u) | (u64{1} << 4u)},
             {{49.0f, 40.0f}, (u64{1} << 2u) | (u64{1} << 4u) | (u64{1} << 5u)},
             {{49.0f, 40.0f},
              (u64{1} << 2u) | (u64{1} << 4u) | (u64{1} << 5u) | (u64{1} << 12u) | (u64{1} << 13u) | (u64{1} << 14u) |
                  (u64{1} << 15u) | (u64{1} << 16u)},
         }) {
        TriggerContext ctx{};
        ctx.flags = flags;
        const auto nat = evaluate_trigger_point(15u, 174u, TriggerPhase::Arrive, pos, ctx);
        const auto ora = compat::myria_arrive(174u, pos.x, pos.y, flags);
        CHECK(nat.scene == ora.scene);
        CHECK(nat.sub_step == ora.sub_step);
        CHECK(nat.script_active == ora.script_active);
    }

    // SCENA16..19: Epilogue no-op triggers
    for (u32 ch = 16u; ch <= 19u; ++ch) {
        TriggerContext ctx{};
        CHECK_FALSE(evaluate_trigger_point(ch, 10u, TriggerPhase::Step, {5.0f, 5.0f}, ctx).active());
        CHECK_FALSE(evaluate_trigger_point(ch, 10u, TriggerPhase::Arrive, {5.0f, 5.0f}, ctx).active());
        CHECK(compat::epilogue_trigger(ch, false, 5 << 16, 5 << 16) == 0);
    }

    // EnTT spawned segment probe crossing exact half-cell line X == 105.5 in SCENA01 AREA010.
    engine::sim::SimWorld world;
    spawn_area_triggers(world, 1u, 10u);
    REQUIRE(world.registry().view<FieldTrigger>().size() == 1u);
    const auto hit = probe_field_triggers(world, {105.2f, 6.5f}, {105.8f, 6.5f}, TriggerContext{});
    REQUIRE(hit.has_value());
    CHECK(hit->position.x == doctest::Approx(105.5f));
    CHECK(hit->effect.scene == 20u);
    CHECK(hit->effect.blocks_step);
}

TEST_CASE("FieldTrigger movement visits the first matching crossing, then the destination") {
    engine::sim::SimWorld world;
    auto& registry = world.registry();
    const auto add = [&](FieldTrigger trigger) { registry.emplace<FieldTrigger>(registry.create(), trigger); };
    const auto probe = [&](Vec2 from, Vec2 to) { return probe_field_triggers(world, from, to, {}); };

    SUBCASE("Long diagonal paths merge both axes in travel order") {
        add({.x = AxisRange::exact(20.5f), .effect = {.scene = 1}});
        add({.y = AxisRange::exact(20.5f), .effect = {.scene = 2}});
        const auto forward = probe({0, 0}, {32, 64});
        REQUIRE(forward);
        CHECK(forward->effect.scene == 2);
        CHECK(forward->position.x == 10.25f);
        const auto reverse = probe({32, 64}, {0, 0});
        REQUIRE(reverse);
        CHECK(reverse->effect.scene == 1);
        CHECK(reverse->position.y == 41.0f);
    }

    SUBCASE("A non-lattice destination survives long and stationary moves") {
        add({.phase = TriggerPhase::Arrive, .x = AxisRange::exact(75.25f), .effect = {.scene = 1}});
        CHECK(probe({0, 0}, {75.25f, 0}));
        CHECK(probe({75.25f, 0}, {75.25f, 0}));
        CHECK_FALSE(probe({75.25f, 0}, {75.75f, 0}));
    }

    SUBCASE("Step precedes arrival and the X crossing is sampled first on ties") {
        add({.phase = TriggerPhase::Arrive, .x = AxisRange::exact(0.5f), .effect = {.scene = 1}});
        add({.x = AxisRange::exact(0.5f), .effect = {.scene = 2}});
        add({.priority = 1, .y = AxisRange::exact(0.5f), .effect = {.scene = 3}});
        const auto hit = probe({0.05f, 0.05f}, {1.1f, 1.1f});
        REQUIRE(hit);
        CHECK(hit->effect.scene == 2);
        CHECK(hit->position.x == 0.5f);
        CHECK_FALSE(probe({0.5f, 0.5f}, {0.6f, 0.6f}));
    }

    SUBCASE("Extreme endpoints are bounded by the matchable field") {
        add({.x = AxisRange::exact(4.5f), .effect = {.scene = 1}});
        constexpr auto far = std::numeric_limits<f32>::max();
        CHECK(probe({-far, 1}, {far, 1}));
        CHECK_FALSE(probe({far, 1}, {far, 1}));
        CHECK_FALSE(probe({std::numeric_limits<f32>::infinity(), 1}, {4.5f, 1}));
        CHECK_FALSE(probe({4, 1}, {5, std::numeric_limits<f32>::quiet_NaN()}));
    }
}

TEST_CASE("native_oracle: RPG, battle, dragon, progression & shop formulas 0-drift parity") {
    // Shop prices
    for (const i64 base : {0LL, 1LL, 19LL, 100LL, 999LL, 12345LL}) {
        for (const u32 pct : {70u, 80u, 100u}) {
            CHECK(shop_buy_price(base, pct) == compat::buy_price(base, pct));
        }
        for (const u32 item : {42u, 43u, 54u, 55u}) {
            CHECK(shop_sell_price(base, 0u, item, true) == compat::sell_price(base, 0u, item, true));
            CHECK(shop_sell_price(base, 0u, item, false) == compat::sell_price(base, 0u, item, false));
        }
    }

    // Battle combat formulas
    for (i32 diff = -64; diff <= 96; diff += 4) {
        for (const u8 attempt : {u8{1}, u8{2}}) {
            for (const bool low_hp : {false, true}) {
                CHECK(battle_escape_chance(diff, attempt, low_hp) == compat::escape_chance(diff, attempt, low_hp));
            }
        }
    }
    for (const i64 hp : {0LL, 1LL, 4LL, 5LL, 15LL, 99LL, 1000LL, 999999LL}) {
        CHECK(battle_poison_damage(hp) == compat::poison_damage(hp));
    }
    const std::array<i64, 3> party_defs{18, 24, 30};
    CHECK(battle_party_defense(72, 3u, 20) == compat::calc_party_defense(party_defs, 20));
    CHECK(is_agility_high_for_ex_turn(40, 20, 35) == compat::is_agility_high_for_ex_turn(40, 20, 35));
    CHECK(is_agility_high_for_ex_turn(39, 20, 35) == compat::is_agility_high_for_ex_turn(39, 20, 35));

    // Progression & AP rings
    for (u32 cost = 0u; cost <= 40u; ++cost) {
        for (const bool spirit : {false, true}) {
            for (const bool shaman : {false, true}) {
                CHECK(ability_ap_cost(cost, spirit, shaman) == compat::ability_ap_cost(cost, spirit, shaman));
            }
        }
    }
    for (i8 aff = -5; aff <= 5; ++aff) {
        CHECK(dragon_affinity_bonus(aff) == compat::affinity_bonus(aff));
    }
    const std::array<u8, 9> ranks{0, 1, 2, 3, 4, 5, 6, 7, 2};
    for (u16 mask = 0u; mask < 512u; mask += 17u) {
        CHECK(element_damage_percent(ranks, mask) == compat::sum_element_damage(ranks, mask));
        CHECK(element_status_hit_percent(ranks, mask) == compat::element_status_hit_rate(ranks, mask));
        CHECK(element_mental_damage_percent(ranks, mask) == compat::element_damage_rate(ranks, mask));
        CHECK(holy_hit_percent(ranks, mask) == compat::holy_hit_rate(ranks, mask));
    }
    for (const u8 power : {u8{10}, u8{40}, u8{120}}) {
        for (const u16 intl : {u16{0}, u16{25}, u16{150}}) {
            for (u8 holy = 0u; holy < 8u; ++holy) {
                CHECK(calculate_heal_amount(power, intl, holy) == compat::calc_heal(power, intl, holy));
            }
        }
    }
    for (const StrView key :
         {"whelp", "dragon", "pygmy", "hybrid_0", "hybrid_6", "tiamat", "behemoth", "warrior", "kaiser", "unknown"}) {
        CHECK(dragon_sprite_slot(key, key) == compat::dragon_sprite_slot(key, key));
    }
}

} // namespace
