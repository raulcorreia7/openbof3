#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/data/disc_content_compiler.hpp>
#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/field/actor_vm.hpp>
#include <bof3/sim/field/field_camera.hpp>
#include <bof3/sim/field/field_engine.hpp>
#include <bof3/sim/field/field_map.hpp>
#include <bof3/sim/field/scenario_sequencer.hpp>
#include <bof3/sim/party/party_actions.hpp>
#include <bof3/sim/party/party_state.hpp>
#include <bof3/sim/rules/rule_engine.hpp>
#include <bof3/sim/world/phase_stack.hpp>
#include <bof3/sim/world/world_navigation.hpp>
#include <engine/core/bytes.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include "compat/cdrom/disc.h"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/disc_catalog.h"
#include "games/bof3/tests/oracle/oracle_harness.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <format>
#include <vector>

extern "C" {
#include "area/area.h"
#include "area/map.h"
#include "game/character.h"
#include "game/game.h"
#include "game/item.h"
#include "game/script.h"
#include "game/state.h"
#include "menu/save_data.h"
#include "scenario/flags.h"
#include "scenario/state.h"
#include "slus/data.h"
#include "slus/exports.h"
#include "sys/actor.h"
#include "sys/scene.h"

#undef g_Items
#undef g_VitalItems
#undef g_Weapons
#undef g_Armors
#undef g_Accessories
#undef g_Abilities
#undef g_LevelGrowth

// Exact retail struct layouts matching engine/game/00/game_00.h.
typedef struct {
    u8 cx;
    u8 cy;
    u16 key;
    u16 index;
    u16 alt;
    u8 mode;
    u8 span;
    u8 type;
    u8 pad;
} OracleGameLocale;

typedef struct {
    u16 area_id;
    u16 x;
    u16 y;
    u8 flag_row;
    u8 flag_bit;
    u8 facing;
    u8 pad_09;
} OracleGameLocaleChoice;

// Real compiled bof3-decomp functions in bof3_code.
s16 Area_HeightSample(s32 x, s32 y);
s32 Area_HeightGet(s32 x, s32 y, u8 mode);
u8 Area_CellIsBlocked(u16 cell_x, u16 cell_y);
s32 Area_IsStepTooHighAt(s32 x, s32 y);
u8 Game_TestMapCells(s32 pos_x, s32 pos_y, s32 flag, s32 wanted_code, u8 mask_cells);
u8 Area_CellTestCorners(s32 pos_x, s32 pos_y, s32 flag, s32 wanted_code, u8 mask_cells);
s32 Game_TestPlacement(s32 pos_x, s32 pos_y, s32 probe_flag, s16 probe_range);
void Area_SetWalkVelocity(void);
void Area_ScrollUpdateWalk(void);
void Area_ScrollAdvance(s16 height);
void Area_CheckWalkStepHeight(void);
bool Area_RequestLinkAtCell(s32 cell_x, s32 cell_y);
void Area_PickEntryRequestType(void);
u8 Camera_StepX(s16 target, s8 step);
u8 Camera_StepY(s16 target, s8 step);
u8 Camera_StepZ(s16 target, s8 step);
s32 Camera_TurnX(s16 target_degrees, s8 step_degrees);
s32 Camera_TurnY(s16 target_degrees, s8 step_degrees);
s32 Camera_TurnZ(s16 target_degrees, s8 step_degrees);
void Camera_PanAngleStart(void);
void Camera_PanAngleStep(void);
void Camera_PanAngleEnd(void);
void Camera_PanZoomStart(void);
void Camera_PanZoomStep(void);
void Camera_PanZoomEnd(void);
void Game_CameraOrbitByPad(void);
void Game_EaseCameraToRest(void);
u8 Actor_IsInRange(s32 pos_x, s32 pos_y, s16 z, s32 reach, Actor* record);
s8 Actor_FindInRange(s32 pos_x, s32 pos_y, s32 range_mode);
void Area_RunSetupStream(u8* cursor);
s32 Script_ReadValue(u32 type);
u16 Script_FindLabel(ScriptState* state, u8 wanted_id, ScriptStream base);
u8 Script_Run(ScriptState* sub, ScriptStream target);
s8 Game_FindAreaTrigger(u8* entry, u8 count, u16 x, u16 y);
void Scene_RequestChapterAdvance(void);
void Party_JumpStart(void);
void Party_JumpLaunch(void);
void Party_JumpTravel(void);
void Party_JumpFall(void);
void Area_ClimbUp(void);
void Area_ClimbDown(void);
void Area_ClimbJumpOff(void);
void Game_GatherStepFollow(void);
void Party_FloorDamageApply(u8 damage_index);
void Party_TickConfusion(void);
void Party_RegenHPByEquipment(void);
void SYS_SetFlag(void* bits, u32 bit_index);
s32 SYS_TestFlag(void* bits, s32 bit_index);

// Compiled globals in bof3_code.
extern u16 g_AreaTileRemainderX;
extern u16 g_AreaTileRemainderY;
extern u8 s_ScriptOpcodeLengths[SETUP_SCRIPT_OPCODE_COUNT];
extern u8 s_ActorScriptLengths[BYTE_VALUE_COUNT];
extern const ScriptOpCallback g_AreaScriptTests[AREA_SCRIPT_TEST_COUNT];
extern u16 g_InputMasks[];
extern s32 g_SndBankHeaders[];
}

namespace {

using namespace bof3;
using namespace bof3::data;
using namespace bof3::oracle;
using namespace bof3::sim_field;
using namespace bof3::sim_party;
using namespace bof3::sim_rules;
using namespace bof3::sim_world;
using FieldFacing = bof3::sim_field::Facing;

void SetSelf(void* ptr) noexcept {
    g_Self = static_cast<Self*>(ptr);
}

// Seeds a minimal valid AreaScripts table in PSX guest RAM at AREA_SCRIPT_TABLE
// so compiled Script_Request / Script_Select / Script_AnimStepOnce work cleanly.
void SeedDummyAreaScriptTable() noexcept {
    g_AreaRuntime.scripts = AREA_SCRIPT_TABLE;
    u8* base = MEM_PTR(u8, AREA_SCRIPT_TABLE);
    std::memset(base, 0, 1024u);
    // 16 sections in directory (64 bytes), each pointing to offset 64.
    for (u32 sec = 0u; sec < 16u; ++sec) {
        const u32 off = 64u;
        base[sec * 4u + 0u] = static_cast<u8>(off & 0xFFu);
        base[sec * 4u + 1u] = static_cast<u8>((off >> 8u) & 0xFFu);
        base[sec * 4u + 2u] = 0u;
        base[sec * 4u + 3u] = 0u;
    }
    // Section at base + 64: 128 record slots (256 bytes), each pointing to offset 256.
    u8* section = base + 64u;
    for (u32 rec = 0u; rec < 128u; ++rec) {
        const u16 off = 256u;
        section[rec * 2u + 0u] = static_cast<u8>(off & 0xFFu);
        section[rec * 2u + 1u] = static_cast<u8>((off >> 8u) & 0xFFu);
    }
    // Minimal 1-step clip at section + 256: step_count=1, step0=(delay=1, frame=0), range_table=(0, 0).
    u8* clip = section + 256u;
    clip[0u] = 0u;
    clip[1u] = 1u;
    clip[2u] = 1u;
    clip[3u] = 0u;
    clip[4u] = 0u;
    clip[5u] = 0u;
}

// Seeds valid PSX guest RAM pointers for g_SndBankHeaders[0..6] so compiled
// SND_SEPlay (called by Party_JumpLaunch & actor sound opcodes) reads zeroed
// VAB tone entries instead of dereferencing PSX address 0.
void SeedDummySoundBanks() noexcept {
    constexpr u32 kDummyVabBase = AREA_SCRIPT_TABLE + 0x1000u;
    std::memset(MEM_PTR(u8, kDummyVabBase), 0, 0x2000u);
    for (u32 bank = 0u; bank < 7u; ++bank) {
        g_SndBankHeaders[bank] = static_cast<s32>(kDummyVabBase);
    }
}
using ::core::byte;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

// Builds a valid 48-byte AreaMapBundle binary payload in memory and mirrors it into PSX guest RAM
// at MAP_BUNDLE_BASE (AREA_MAP_BYTES) + g_AreaMap.cell_codes so compiled bof3-decomp functions
// operate on the exact same bytes as FieldMapGrid::ParseMapBundleBytes.
std::vector<byte> BuildAndLoadMapBundle(u8 width, u8 height, Span<const FieldTile> tiles, u16 scroll_seat = 0u) {
    const usize count = static_cast<usize>(width) * static_cast<usize>(height);
    REQUIRE(tiles.size() == count);
    const usize aligned_codes = (count + 3u) & ~usize{3u};
    const usize aligned_grid = (count * 2u + 3u) & ~usize{3u};
    const usize code_off = 48u + count * 4u;
    const usize grid_off = code_off + aligned_codes;
    const usize height_off = grid_off + aligned_grid;
    const usize total_size = height_off + count;

    std::vector<byte> buf(total_size, byte{0});
    auto put16 = [&](usize off, u16 v) {
        buf[off] = static_cast<byte>(v & 0xFFu);
        buf[off + 1u] = static_cast<byte>((v >> 8u) & 0xFFu);
    };

    buf[0u] = static_cast<byte>(width);
    buf[1u] = static_cast<byte>(height);
    put16(2u, static_cast<u16>(grid_off / 4u));
    put16(20u, static_cast<u16>(code_off / 4u));
    put16(30u, scroll_seat);
    put16(42u, static_cast<u16>(height_off / 4u));

    for (usize i = 0u; i < count; ++i) {
        for (usize c = 0u; c < 4u; ++c) {
            buf[48u + i * 4u + c] = static_cast<byte>(static_cast<u8>(tiles[i].corners[c]));
        }
        buf[code_off + i] = static_cast<byte>(tiles[i].code);
        put16(grid_off + i * 2u, tiles[i].grid);
        buf[height_off + i] = static_cast<byte>(static_cast<u8>(tiles[i].height_offset));
    }

    std::memcpy(AREA_MAP_BYTES, buf.data(), buf.size());
    g_AreaMap.cell_codes = AREA_MAP_BYTES + code_off;
    g_AreaHeightOffsetEnabled = 0u;
    return buf;
}

void LoadRawMapBundleToDecomp(Span<const byte> raw_map) {
    REQUIRE(raw_map.size() >= 48u);
    std::memcpy(AREA_MAP_BYTES, raw_map.data(), raw_map.size());
    const usize code_off = static_cast<usize>(::core::LoadLe<u16>(raw_map.data() + 20u)) * 4u;
    g_AreaMap.cell_codes = AREA_MAP_BYTES + code_off;
    g_AreaHeightOffsetEnabled = 0u;
}

std::vector<FieldTile> BuildRichTerrainGrid(u8 w, u8 h) {
    std::vector<FieldTile> tiles(static_cast<usize>(w) * static_cast<usize>(h));
    for (u8 y = 0u; y < h; ++y) {
        for (u8 x = 0u; x < w; ++x) {
            FieldTile& t = tiles[static_cast<usize>(y) * w + x];
            t.grid = 1u;
            t.code = 0x00u;
            t.height_offset = static_cast<i8>((x + y) % 5 - 2);
            // Mix flat areas, smooth ramps, stairs, and sheer cliffs.
            if (y < 4u) {
                t.corners = {2, 2, 2, 2};
            } else if (y < 8u) {
                // Smooth diagonal slope.
                const i8 base = static_cast<i8>((x - 2) * 2 + (y - 4));
                t.corners = {base, static_cast<i8>(base + 1), static_cast<i8>(base + 1), static_cast<i8>(base + 2)};
            } else if (y == 8u) {
                // Steep stairs rising by +3 per tile.
                const i8 base = static_cast<i8>(x * 3);
                t.corners = {base, static_cast<i8>(base + 2), base, static_cast<i8>(base + 2)};
            } else if (y == 10u && x >= 4u && x <= 7u) {
                // High cliff platform (+12 height units -> step > 64).
                t.corners = {14, 14, 14, 14};
            } else {
                t.corners = {static_cast<i8>(x % 4 - 2), static_cast<i8>(y % 4 - 1), static_cast<i8>((x + y) % 3),
                             static_cast<i8>((x * 2 + y) % 5 - 2)};
            }
        }
    }

    // Stamp all retail cell code classes across row 2..3 and row 11..13.
    const std::array<u8, 18u> sample_codes{{
        0x00u,
        0x10u,
        0x11u,
        0x20u,
        0x21u,
        0x30u,
        0x40u,
        0x50u,
        0x60u,
        0x70u,
        0x80u,
        0x84u,
        0xA0u,
        0xA2u,
        0xA4u,
        0xB0u,
        0xC0u,
        0xF0u,
    }};
    for (usize i = 0u; i < sample_codes.size() && i < w; ++i) {
        tiles[2u * w + i].code = sample_codes[i];
        tiles[12u * w + i].code = sample_codes[i];
    }
    tiles[1u * w + 1u].grid = 0u; // void tile for RockCollision test
    return tiles;
}

TEST_CASE("oracle/field_scenario: height sampling, slopes, stairs, collision, placement, and walk velocity") {
    DecompOracle oracle;
    GameStateDiff diff;

    constexpr u8 kW = 16u;
    constexpr u8 kH = 16u;
    const auto tiles = BuildRichTerrainGrid(kW, kH);
    const auto raw_bundle = BuildAndLoadMapBundle(kW, kH, tiles, 0u);
    auto parsed = FieldMapGrid::ParseMapBundleBytes(raw_bundle);
    REQUIRE(parsed.has_value());
    FieldMapGrid grid = std::move(*parsed);

    // 1. Exhaustive Area_HeightSample & Area_HeightGet parity across whole, half-X, half-Y, diagonal-half, and OOB.
    const std::array<i32, 3u> fracs{{0, 0x4000, 0x8000}};
    for (i32 off_en = 0; off_en <= 1; ++off_en) {
        g_AreaHeightOffsetEnabled = static_cast<u8>(off_en);
        const bool offset_on = off_en != 0;
        for (i32 cy = -1; cy <= static_cast<i32>(kH); ++cy) {
            for (i32 cx = -1; cx <= static_cast<i32>(kW); ++cx) {
                if ((cx < 0 || cy < 0 || cx >= kW || cy >= kH) && (cx != -1 && cy != -1 && cx != kW && cy != kH)) {
                    continue;
                }
                for (i32 fx : fracs) {
                    for (i32 fy : fracs) {
                        if (fx == 0x4000 && fy == 0x4000) continue; // redundant sub-half snap
                        const i32 px = (cx << 16) | fx;
                        const i32 py = (cy << 16) | fy;
                        const i16 exp_h = Area_HeightSample(px, py);
                        const i16 act_h = grid.SampleHeight(px, py, offset_on);
                        diff.ExpectEqualI64("height_sample", std::format("o{}_{}_{}_{}_{}", off_en, cx, cy, fx, fy),
                                            exp_h, act_h);

                        for (u8 dir = 0u; dir < 8u; dir += 2u) {
                            g_ScratchPad.cells.bytes[0] = 0xAAu;
                            const s32 exp_step = Area_HeightGet(px, py, dir);
                            const bool exp_flag = g_ScratchPad.cells.bytes[0] != 0u;
                            bool act_flag = false;
                            const i16 act_step = grid.SampleHeightStep(px, py, dir, offset_on, act_flag);
                            diff.ExpectEqualI64("height_get", std::format("o{}_d{}_{}_{}", off_en, dir, cx, cy),
                                                static_cast<i16>(exp_step), act_step);
                            diff.ExpectEqualBool("height_get_flag", std::format("o{}_d{}_{}_{}", off_en, dir, cx, cy),
                                                 exp_flag, act_flag);
                        }
                    }
                }
            }
        }
    }
    g_AreaHeightOffsetEnabled = 0u;

    // 2. Exhaustive Area_CellIsBlocked across all 256 byte values.
    for (u32 code = 0u; code < 256u; ++code) {
        g_AreaMap.cell_codes[0] = static_cast<u8>(code);
        grid.SetCellCode(0, 0, static_cast<u8>(code));
        diff.ExpectEqualBool("cell_blocked", std::format("code_{:02X}", code), Area_CellIsBlocked(0u, 0u) != 0u,
                             grid.IsCellBlocked(0, 0));
    }
    // Restore tile (0,0).
    g_AreaMap.cell_codes[0] = tiles[0u].code;
    grid.SetCellCode(0, 0, tiles[0u].code);

    // 3. Area_IsStepTooHighAt, Game_TestMapCells, Area_CellTestCorners, and Game_TestPlacement (narrow & wide).
    std::memset(g_Actors, 0, sizeof(g_Actors));
    std::memset(g_Game.members, 0, sizeof(g_Game.members));
    g_Game.current = &g_Game.members[0];
    SetSelf(&g_Game.members[0]);

    for (i32 cy = 1; cy < kH - 2; cy += 2) {
        for (i32 cx = 1; cx < kW - 2; cx += 2) {
            for (u32 half = 0u; half < 4u; ++half) {
                const i32 px = (cx << 16) | ((half & 1u) != 0u ? 0x8000 : 0);
                const i32 py = (cy << 16) | ((half & 2u) != 0u ? 0x8000 : 0);
                for (u8 dir = 0u; dir < 8u; ++dir) {
                    SELF(Actor)->direction = dir;
                    const bool exp_too_high = Area_IsStepTooHighAt(px, py) != 0;
                    const bool act_too_high = grid.IsStepTooHigh(px, py, dir, false);
                    diff.ExpectEqualBool("step_too_high", std::format("c{}_{}_h{}_d{}", cx, cy, half, dir),
                                         exp_too_high, act_too_high);
                }

                for (int wide = 0; wide <= 1; ++wide) {
                    const u8 test_code = static_cast<u8>((cx + cy) & 1 ? 0x10u : 0x80u);
                    const bool exp_mc = Game_TestMapCells(px, py, wide, test_code, 1u) != 0u;
                    const bool act_mc = grid.TestMapCells(px, py, wide != 0, test_code, true);
                    diff.ExpectEqualBool("test_map_cells", std::format("c{}_{}_h{}_w{}", cx, cy, half, wide), exp_mc,
                                         act_mc);

                    const bool exp_cc = Area_CellTestCorners(px, py, wide, test_code, 1u) != 0u;
                    const bool act_cc = grid.CellTestCornersClear(px, py, wide != 0, test_code, true);
                    diff.ExpectEqualBool("cell_corners", std::format("c{}_{}_h{}_w{}", cx, cy, half, wide), exp_cc,
                                         act_cc);

                    const i16 probe_z = Area_HeightSample(px, py);
                    const bool exp_pl = Game_TestPlacement(px, py, wide, probe_z) != 0;
                    const bool act_pl = grid.TestPlacementBlocked(px, py, wide != 0, probe_z, false);
                    diff.ExpectEqualBool("test_placement", std::format("c{}_{}_h{}_w{}", cx, cy, half, wide), exp_pl,
                                         act_pl);
                }
            }
        }
    }

    // 4. Area_SetWalkVelocity + Area_CheckWalkStepHeight parity across all 8 facings and speeds 3 (walk), 4 (dash), 5.
    FieldEngine engine(FieldLimits::Classic1to1());
    (void)engine.LoadArea(0u, grid, 5 << 16, 6 << 16, static_cast<u8>(FieldFacing::Right));

    for (u8 speed : {u8{3u}, u8{4u}, u8{5u}}) {
        for (u8 dir = 0u; dir < 8u; ++dir) {
            std::memset(&g_Game.members[0], 0, sizeof(PartyMember));
            g_Game.current = &g_Game.members[0];
            SetSelf(&g_Game.members[0]);
            g_Game.flags = 0u;
            g_Game.walk_flags = 0u;
            SELF(Actor)->header.mode = 1u;
            SELF(Actor)->direction = dir;
            SELF(Actor)->pos.x.fixed = 5 << 16;
            SELF(Actor)->pos.y.fixed = 6 << 16;
            COORD_INT(SELF(Actor)->pos.z) = Area_HeightSample(5 << 16, 6 << 16);
            g_Game.current->u.field.counter.unsigned_value = speed;

            Area_SetWalkVelocity();
            Area_CheckWalkStepHeight();

            FieldPartyMember m = *engine.Leader();
            m.x_fixed = 5 << 16;
            m.y_fixed = 6 << 16;
            m.SetPosZInt(grid.SampleHeight(5 << 16, 6 << 16, false));
            const WalkVelocityPlan plan = engine.ComputeWalkVelocity(m, dir, speed, false);

            const Str tag = std::format("s{}_d{}", speed, dir);
            diff.ExpectEqualI64("walk_vel", tag + "_timer", SELF(Actor)->timer, plan.timer);
            diff.ExpectEqualI64("walk_vel", tag + "_vx", SELF(Actor)->vel.x, plan.vel_x);
            diff.ExpectEqualI64("walk_vel", tag + "_vy", SELF(Actor)->vel.y, plan.vel_y);
            diff.ExpectEqualI64("walk_vel", tag + "_vz", SELF(Actor)->vel.z, plan.vel_z);
        }
    }

    // 5. Rock collision checks on void cell, solid cell, cliff, and open cell.
    CHECK(grid.TestRockCellBlocked(1, 1, 64)); // grid == 0 void
    CHECK(grid.TestRockCellBlocked(1, 2, 64)); // code == 0x10 solid
    CHECK(grid.TestRockCellBlocked(5, 10, 0)); // high cliff elevation < dist
    CHECK_FALSE(grid.TestRockCellBlocked(4, 1, grid.SampleHeight(4 << 16, 1 << 16)));
    CHECK_FALSE(grid.TestRockPointBlocked(4 << 16, 1 << 16, grid.SampleHeight(4 << 16, 1 << 16), 2048, 0, 3u));

    MESSAGE("Field height/collision/walk oracle assertions: ", diff.AssertionCount(),
            ", divergences: ", diff.DivergenceCount());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    CHECK(diff.AssertionCount() >= 25000u);
}

TEST_CASE("oracle/field_scenario: party gather, jump, ladder climb, floor hazards, personal actions, and FieldAction") {
    DecompOracle oracle;
    SeedDummyAreaScriptTable();
    SeedDummySoundBanks();
    GameStateDiff diff;

    // Flat 16x16 map with a raised ledge at x=4..6 (z=64) dropping to z=0 at x>=7, and a ladder + hazard cells.
    std::vector<FieldTile> tiles(16u * 16u);
    for (u8 y = 0u; y < 16u; ++y) {
        for (u8 x = 0u; x < 16u; ++x) {
            auto& t = tiles[y * 16u + x];
            t.grid = 1u;
            const i8 h = (x <= 6u) ? 4 : 0;
            t.corners = {h, h, h, h};
        }
    }
    tiles[10u * 16u + 2u].code = 0x80u; // HP light hazard
    tiles[10u * 16u + 3u].code = 0x84u; // Poison hazard
    tiles[10u * 16u + 4u].code = 0x85u; // Confusion hazard
    tiles[4u * 16u + 8u].code = 0x11u;  // Garr push-block
    tiles[4u * 16u + 10u].code = 0xF4u; // Debris cell (kickable)
    tiles[4u * 16u + 11u].code = 0xF6u; // Berry tree (0xF6 + 0x0A = 0x00 -> BerryTree)
    const auto raw_bundle = BuildAndLoadMapBundle(16u, 16u, tiles, 0u);
    auto parsed = FieldMapGrid::ParseMapBundleBytes(raw_bundle);
    REQUIRE(parsed.has_value());
    FieldMapGrid grid = std::move(*parsed);

    // 1. Differential Party_JumpStart / Launch / Travel / Fall vs FieldEngine::StepJump.
    PartySimulationState party(PartyLimits::Classic1to1());
    party.roster.resize(3u);
    for (u32 i = 0u; i < 3u; ++i) {
        party.roster[i].record_slot = i;
        party.roster[i].character_id = i;
        party.roster[i].hp = 100;
        party.roster[i].ap = 40;
        party.roster[i].base_stats.max_hp = 100;
        party.roster[i].derived_stats.max_hp = 100;
        party.roster[i].derived_stats.max_ap = 40;
    }
    party.field_order = {0u, 1u, 2u};
    party.zenny = 100;

    FieldEngine engine(FieldLimits::Classic1to1(), FieldEngineServices{.party = &party});
    (void)engine.LoadArea(1u, grid, 6 << 16, 4 << 16, static_cast<u8>(FieldFacing::Right));

    std::memset(g_Game.members, 0, sizeof(g_Game.members));
    g_Game.current = &g_Game.members[0];
    SetSelf(&g_Game.members[0]);
    g_Game.party_size = 3u;
    g_Game.flags = 0u;
    g_Game.walk_flags = 0u;
    SELF(Actor)->direction = FACING_RIGHT;
    SELF(Actor)->pos.x.fixed = 6 << 16;
    SELF(Actor)->pos.y.fixed = 4 << 16;
    COORD_INT(SELF(Actor)->pos.z) = Area_HeightSample(6 << 16, 4 << 16);
    SELF(Actor)->vars[2] = 0u; // leader
    SELF(Actor)->voice_flags.scene_flag = 0u;

    Party_JumpStart();
    FieldEventBatch jump_events{};
    REQUIRE(engine.StepJump(0u, jump_events)); // Start -> Launch
    diff.ExpectEqualI64("jump_start", "speed_index", g_Game.current->u.field.counter.unsigned_value,
                        engine.Leader()->speed_index);

    // Party_JumpStart already selected our 1-step clip (anim_delay=1, script_pc=2 == step_count*2 -> finishes on
    // Launch).
    Party_JumpLaunch();
    REQUIRE(engine.StepJump(0u, jump_events)); // Launch -> Travel
    diff.ExpectEqualI64("jump_launch", "x", SELF(Actor)->pos.x.fixed, engine.Leader()->x_fixed);
    diff.ExpectEqualI64("jump_launch", "y", SELF(Actor)->pos.y.fixed, engine.Leader()->y_fixed);
    diff.ExpectEqualI64("jump_launch", "z", static_cast<i16>(COORD_INT(SELF(Actor)->pos.z)),
                        engine.Leader()->PosZInt());
    diff.ExpectEqualI64("jump_launch", "vz", SELF(Actor)->vel.z, engine.Leader()->vel_z);
    diff.ExpectEqualI64("jump_launch", "gravity", SELF(Actor)->gravity, engine.Leader()->gravity);
    diff.ExpectEqualI64("jump_launch", "timer", SELF(Actor)->timer, engine.Leader()->timer);

    for (u32 frame = 0u; frame < 40u; ++frame) {
        if (SELF(Actor)->vars[0] == 2u) {
            Party_JumpTravel();
        } else if (SELF(Actor)->vars[0] == 3u) {
            Party_JumpFall();
        } else {
            break;
        }
        (void)engine.StepJump(0u, jump_events);
        const Str ftag = std::format("jump_f{}", frame);
        diff.ExpectEqualI64(ftag, "x", SELF(Actor)->pos.x.fixed, engine.Leader()->x_fixed);
        diff.ExpectEqualI64(ftag, "y", SELF(Actor)->pos.y.fixed, engine.Leader()->y_fixed);
        diff.ExpectEqualI64(ftag, "z", static_cast<i16>(COORD_INT(SELF(Actor)->pos.z)), engine.Leader()->PosZInt());
        diff.ExpectEqualI64(ftag, "vz", SELF(Actor)->vel.z, engine.Leader()->vel_z);
        if (SELF(Actor)->vars[0] == 4u) break;
    }

    // 2. Differential Area_ClimbUp / Area_ClimbDown / Area_ClimbJumpOff parity.
    SELF(Actor)->direction = FACING_LEFT;
    SELF(Actor)->pos.x.fixed = 7 << 16;
    SELF(Actor)->pos.y.fixed = 4 << 16;
    COORD_INT(SELF(Actor)->pos.z) = 16;
    SELF(Actor)->header.step = 2u;
    g_Game.current->chr.character_id = 0u;

    engine.Leader()->facing = static_cast<u8>(FieldFacing::Left);
    engine.Leader()->x_fixed = 7 << 16;
    engine.Leader()->y_fixed = 4 << 16;
    engine.Leader()->SetPosZInt(16);
    engine.Leader()->character_id = 0u;

    Area_ClimbUp();
    (void)engine.StepLadderClimb(0u, ClimbOp::ClimbUp, jump_events);
    diff.ExpectEqualI64("climb_up", "z", static_cast<i16>(COORD_INT(SELF(Actor)->pos.z)), engine.Leader()->PosZInt());

    COORD_INT(SELF(Actor)->pos.z) = 48;
    engine.Leader()->SetPosZInt(48);
    Area_ClimbDown();
    (void)engine.StepLadderClimb(0u, ClimbOp::ClimbDown, jump_events);
    diff.ExpectEqualI64("climb_down", "z", static_cast<i16>(COORD_INT(SELF(Actor)->pos.z)), engine.Leader()->PosZInt());

    static std::array<u8, 256u> s_dummy_sprite_section{};
    s_dummy_sprite_section[4u] = 16u; // CharacterSpritesSection::palette_offset = 16
    SELF(Actor)->sprite_section = s_dummy_sprite_section.data();
    Area_ClimbJumpOff();
    (void)engine.StepLadderClimb(0u, ClimbOp::JumpOff, jump_events);
    diff.ExpectEqualI64("climb_jumpoff", "facing", SELF(Actor)->direction, engine.Leader()->facing);
    diff.ExpectEqualI64("climb_jumpoff", "gravity", SELF(Actor)->gravity, engine.Leader()->gravity);

    // 3. Differential Game_GatherStepFollow parity.
    g_Game.party_size = 3u;
    g_Game.flags = 0u;
    g_Game.walk_flags = AREA_WALK_ACCEPT_LOCK;
    g_Game.gather.active = 1u;
    g_Game.gather.mode = 0u;
    g_Game.gather.member_index = 0u;
    g_Game.gather.origin_x.fixed = 5 << 16;
    g_Game.gather.origin_y.fixed = 5 << 16;
    g_Game.members[0].pos.x.fixed = 5 << 16;
    g_Game.members[0].pos.y.fixed = 5 << 16;
    g_Game.members[0].header.flags = ACTOR_FLAG_IN_USE | ACTOR_FLAG_HIDDEN;
    g_Game.members[1].header.flags = ACTOR_FLAG_IN_USE | ACTOR_FLAG_HIDDEN;
    g_Game.members[2].header.flags = ACTOR_FLAG_IN_USE | ACTOR_FLAG_HIDDEN;

    (void)engine.LoadArea(1u, grid, 5 << 16, 5 << 16, static_cast<u8>(FieldFacing::Down));
    Game_GatherStepFollow();
    const auto g1 = engine.StepGather();
    diff.ExpectEqualI64("gather_step0", "member_index", g_Game.gather.member_index, g1.next);
    diff.ExpectEqualBool("gather_step0", "leader_visible", (g_Game.members[0].header.flags & ACTOR_FLAG_HIDDEN) == 0u,
                         !engine.PartyMembers()[0u].hidden);

    // Move leader > 1 cell away so followers release.
    g_Game.members[0].pos.x.fixed = 7 << 16;
    engine.Leader()->x_fixed = 7 << 16;
    Game_GatherStepFollow();
    const auto g2 = engine.StepGather();
    diff.ExpectEqualI64("gather_step1", "member_index", g_Game.gather.member_index, g2.next);
    diff.ExpectEqualBool("gather_step1", "active", g_Game.gather.active != 0u, engine.GatherState().active);
    diff.ExpectEqualBool("gather_step1", "f1_visible", (g_Game.members[1].header.flags & ACTOR_FLAG_HIDDEN) == 0u,
                         !engine.PartyMembers()[1u].hidden);

    // Follower trail catchup step.
    engine.PartyMembers()[1u].x_fixed = 1 << 16;
    engine.PartyMembers()[1u].y_fixed = 5 << 16;
    engine.PartyMembers()[0u].x_fixed = 5 << 16;
    engine.PartyMembers()[0u].y_fixed = 5 << 16;
    CHECK(engine.StepFollowerFollow(1u));
    CHECK(engine.PartyMembers()[1u].x_fixed > (1 << 16));

    // 4. Differential floor damage, confusion countdown, and equipment HP regen parity.
    g_SaveData.characters[0].hp = 100u;
    g_SaveData.characters[0].stats.max_hp = 100u;
    g_SaveData.characters[0].ap = 40u;
    g_SaveData.characters[0].status = 0u;
    g_SaveData.characters[0].equip.accessories[0] = 0u;
    g_SaveData.characters[0].equip.accessories[1] = 0u;
    g_SaveData.characters[0].equip.armor = 0u;
    g_Game.current = &g_Game.members[0];
    g_Game.current->character_index = 0u;
    g_Game.current->chr.character_id = 0u;
    Party_FloorDamageApply(0u); // HP light (-4)
    party.roster[0u].hp = 100;
    party.roster[0u].ap = 40;
    party.roster[0u].status = 0u;
    engine.Leader()->x_fixed = 2 << 16;
    engine.Leader()->y_fixed = 10 << 16;
    FieldEventBatch hazard_events{};
    engine.EvaluateFloorAndStatusStep(0u, hazard_events);
    diff.ExpectEqualI64("floor_dmg_light", "hp", g_SaveData.characters[0].hp, party.roster[0u].hp);

    // Confusion countdown parity.
    g_SaveData.characters[0].status = STATUS_CONFUSED;
    g_Game.current->u.field.countdown = 1u;
    Party_TickConfusion();
    party.roster[0u].status = sim_rules::kStatusConfused;
    engine.Leader()->confusion_countdown = 1u;
    engine.Leader()->x_fixed = 1 << 16;
    engine.Leader()->y_fixed = 1 << 16;
    engine.EvaluateFloorAndStatusStep(0u, hazard_events);
    diff.ExpectEqualBool("confusion_tick", "cleared", (g_SaveData.characters[0].status & STATUS_CONFUSED) == 0u,
                         (party.roster[0u].status & sim_rules::kStatusConfused) == 0u);

    // Equipment HP regen parity (Cupid's Lyre).
    g_SaveData.characters[0].hp = 50u;
    g_SaveData.characters[0].equip.accessories[0] = ACCESSORY_CUPIDS_LYRE;
    Party_RegenHPByEquipment();
    party.roster[0u].hp = 50;
    party.roster[0u].equip.accessories = {sim_party::kAccessoryCupidsLyreId, 0u};
    engine.EvaluateFloorAndStatusStep(0u, hazard_events);
    diff.ExpectEqualI64("equip_regen", "hp", g_SaveData.characters[0].hp, party.roster[0u].hp);

    // 5. Typed FieldAction Query() (read-only!) & Execute() across Walk, PersonalAction, Interact, SwitchLeader.
    engine.Map().AddPickup(SearchPickupSpec{
        .id = 1u,
        .flag_bit = 5u,
        .x_fixed = 3 << 16,
        .y_fixed = 1 << 16,
        .is_chest = true,
        .is_zenny = true,
        .zenny_amount = 200u,
    });
    engine.Leader()->x_fixed = 2 << 16;
    engine.Leader()->y_fixed = 1 << 16;
    engine.Leader()->facing = static_cast<u8>(FieldFacing::Right);

    // Query() must NOT mutate state.
    FieldAction chest_act(&engine, InteractFieldPayload{.search_cell = true});
    const auto q_chest = chest_act.Query();
    CHECK(q_chest.allowed);
    CHECK(party.zenny == 100);
    CHECK_FALSE(engine.Flags().TestChestFlag(5u));
    const auto d_chest = chest_act.Execute();
    CHECK(d_chest.executed);
    CHECK(d_chest.zenny_delta == 200);
    CHECK(party.zenny == 300);
    CHECK(engine.Flags().TestChestFlag(5u));
    CHECK(!d_chest.events.audio_cues.empty());
    CHECK(!d_chest.events.dialogues.empty());

    // Personal actions: Garr pushes 0x11 block, Teepo/Peco kick debris & berry tree, Ryu forage bonus.
    engine.Leader()->x_fixed = 7 << 16;
    engine.Leader()->y_fixed = 4 << 16;
    engine.Leader()->facing = static_cast<u8>(FieldFacing::Right);
    const auto garr_push = FieldAction(&engine, PersonalFieldPayload{.form = CharacterForm::Garr}).Execute();
    CHECK(garr_push.executed);
    CHECK(engine.Map().GetCellCode(8, 4) == 0x00u);
    CHECK(engine.Map().GetCellCode(9, 4) == 0x11u);

    engine.Leader()->x_fixed = 9 << 16;
    const auto teepo_kick =
        FieldAction(&engine, PersonalFieldPayload{.form = CharacterForm::Teepo, .roll_value = 7u}).Execute();
    CHECK(teepo_kick.executed);
    CHECK(teepo_kick.zenny_delta == 10);

    engine.Leader()->x_fixed = 10 << 16;
    const auto peco_berry =
        FieldAction(&engine, PersonalFieldPayload{.form = CharacterForm::Peco, .roll_value = 2u}).Execute();
    CHECK(peco_berry.executed);
    CHECK(peco_berry.acquired_item_id == 1u);

    const auto ryu_forage =
        FieldAction(&engine, PersonalFieldPayload{.form = CharacterForm::RyuChild, .roll_value = 15u}).Execute();
    CHECK(ryu_forage.executed);
    CHECK(ryu_forage.zenny_delta == 5);

    // Walk action & SwitchLeader action.
    engine.Leader()->x_fixed = 1 << 16;
    engine.Leader()->y_fixed = 1 << 16;
    const auto walk_delta =
        FieldAction(&engine, WalkFieldPayload{.facing = static_cast<u8>(FieldFacing::Right), .dash = true}).Execute();
    CHECK(walk_delta.executed);
    CHECK(walk_delta.new_x_fixed > (1 << 16));

    const auto swap_delta = FieldAction(&engine, SwitchLeaderFieldPayload{.target_slot = 1u}).Execute();
    CHECK(swap_delta.executed);
    CHECK(engine.Leader()->character_id == 1u);

    // Blocked walk rejected cleanly by Query() without mutation.
    engine.SetGameFlags(kGameFlagScriptActive);
    const auto locked_q = FieldAction(&engine, WalkFieldPayload{.facing = static_cast<u8>(FieldFacing::Right)}).Query();
    CHECK_FALSE(locked_q.allowed);
    CHECK(locked_q.reason == FieldRejectReason::ScriptLocked);
    engine.SetGameFlags(0u);

    MESSAGE("Party gather/jump/climb/action oracle assertions: ", diff.AssertionCount(),
            ", divergences: ", diff.DivergenceCount());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
}

TEST_CASE("oracle/field_scenario: camera scroll, turn, pan, zoom, orbit/ease, shake, and widescreen projection") {
    DecompOracle oracle;
    GameStateDiff diff;

    FieldCamera cam;
    cam.Reset(10 << 16, 12 << 16, 32);

    // 1. Area_ScrollUpdateWalk + Area_ScrollAdvance parity.
    std::memset(&g_AreaCamera, 0, sizeof(g_AreaCamera));
    std::memset(&g_AreaCameraMotion, 0, sizeof(g_AreaCameraMotion));
    g_AreaTileRemainderX = 0u;
    g_AreaTileRemainderY = 0u;
    g_AreaMapBundle.scroll = 0u;
    g_AreaCamera.height = 32;

    SetSelf(&g_Game.members[0]);
    g_Game.current = &g_Game.members[0];
    g_Game.flags = 0u;
    g_Game.walk_flags = 0u;
    SELF(Actor)->header.mode = 1u;
    SELF(Actor)->direction = FACING_RIGHT;
    SELF(Actor)->pos.x.fixed = 10 << 16;
    SELF(Actor)->pos.y.fixed = 12 << 16;
    SELF(Actor)->vel.x = 2048 * 4;
    SELF(Actor)->vel.y = 0;
    SELF(Actor)->vel.z = 4;
    SELF(Actor)->timer = 4u;
    g_Game.current->u.field.counter.unsigned_value = 3u;

    Area_ScrollUpdateWalk();
    cam.ConfigureWalkScroll(10 << 16, 12 << 16, 2048 * 4, 0, 4, 4u, static_cast<u8>(FieldFacing::Right), 3u);
    diff.ExpectEqualI64("scroll_walk", "speed", g_AreaCameraMotion.speed, cam.State().speed);
    diff.ExpectEqualI64("scroll_walk", "scroll_x", g_AreaCamera.scroll_x.fixed, cam.State().scroll_x_fixed);
    diff.ExpectEqualI64("scroll_walk", "scroll_y", g_AreaCamera.scroll_y.fixed, cam.State().scroll_y_fixed);
    diff.ExpectEqualI64("scroll_walk", "height_delta", g_AreaCameraMotion.height_delta, cam.State().height_delta);

    Area_ScrollAdvance(96);
    cam.AdvanceScrollHeight(96, false);
    diff.ExpectEqualI64("scroll_adv", "height", g_AreaCamera.height, cam.State().height);
    diff.ExpectEqualI64("scroll_adv", "rem_y", static_cast<i16>(g_AreaTileRemainderY), cam.State().tile_rem_y);

    // 2. Camera_StepX/Y/Z and Camera_TurnX/Y/Z parity.
    g_AreaCamera.angle = {-682, 0, 512, 0};
    g_AreaCameraBias = {10, -20, 30, 0};
    cam.State().angle = {-682, 0, 512};
    cam.State().bias = {10, -20, 30};

    for (u32 step = 0u; step < 12u; ++step) {
        const u8 ex = Camera_StepX(-400, 30);
        const u8 ax = cam.StepX(-400, 30);
        diff.ExpectEqualI64(std::format("step_x_{}", step), "ret", ex, ax);
        diff.ExpectEqualI64(std::format("step_x_{}", step), "vx", g_AreaCamera.angle.vx, cam.State().angle.vx);

        const u8 ey = Camera_StepY(180, 20);
        const u8 ay = cam.StepY(180, 20);
        diff.ExpectEqualI64(std::format("step_y_{}", step), "ret", ey, ay);
        diff.ExpectEqualI64(std::format("step_y_{}", step), "vy", g_AreaCamera.angle.vy, cam.State().angle.vy);

        const u8 ez = Camera_StepZ(900, 40);
        const u8 az = cam.StepZ(900, 40);
        diff.ExpectEqualI64(std::format("step_z_{}", step), "ret", ez, az);
        diff.ExpectEqualI64(std::format("step_z_{}", step), "vz", g_AreaCamera.angle.vz, cam.State().angle.vz);
    }

    // Degree-based TurnX/Y/Z.
    diff.ExpectEqualI64("turn_x", "ret", Camera_TurnX(30, 5), cam.TurnX(30, 5));
    diff.ExpectEqualI64("turn_y", "ret", Camera_TurnY(45, 5), cam.TurnY(45, 5));
    diff.ExpectEqualI64("turn_z", "ret", Camera_TurnZ(90, 10), cam.TurnZ(90, 10));

    // 3. Camera_PanAngle + Camera_PanZoom parity.
    std::memset(&g_Actors[0], 0, sizeof(Actor));
    SetSelf(&g_Actors[0]);
    g_AreaCamera.angle = {-682, 0, 512, 0};
    g_AreaCameraMotion.offset_z = 0;
    SELF(Actor)->angle.x = -500;
    SELF(Actor)->angle.y = 120;
    SELF(Actor)->angle.z = 768;
    SELF(Actor)->vel.x = -320;
    SELF(Actor)->timer = 8u;

    cam.State().angle = {-682, 0, 512};
    cam.State().offset_z = 0;

    Camera_PanZoomStart();
    cam.BeginPanZoom(CameraAngle3{-500, 120, 768}, -320, 8u);

    for (u32 f = 0u; f < 9u; ++f) {
        if (SELF(Actor)->header.mode == 1u) {
            Camera_PanZoomStep();
        } else {
            Camera_PanZoomEnd();
        }
        (void)cam.Step(false);
        diff.ExpectEqualI64(std::format("panzoom_f{}", f), "vx", g_AreaCamera.angle.vx, cam.State().angle.vx);
        diff.ExpectEqualI64(std::format("panzoom_f{}", f), "vy", g_AreaCamera.angle.vy, cam.State().angle.vy);
        diff.ExpectEqualI64(std::format("panzoom_f{}", f), "vz", g_AreaCamera.angle.vz, cam.State().angle.vz);
        diff.ExpectEqualI64(std::format("panzoom_f{}", f), "oz", g_AreaCameraMotion.offset_z, cam.State().offset_z);
    }

    // 4. Game_CameraOrbitByPad + Game_EaseCameraToRest parity.
    g_AreaCamera.angle = {-682, 0, 512, 0};
    g_CameraOrbitAngle = {-682, 0, 512, 0};
    cam.State().angle = {-682, 0, 512};
    cam.State().orbit_angle = {-682, 0, 512};
    const u16 view_mask = g_InputMasks[FIELD_INPUT_VIEW] != 0u ? g_InputMasks[FIELD_INPUT_VIEW] : 0x0010u;
    g_InputMasks[FIELD_INPUT_VIEW] = view_mask;

    for (u32 f = 0u; f < 10u; ++f) {
        g_PadStates[0].held = static_cast<u16>(view_mask | PADLup | PADLright);
        Game_CameraOrbitByPad();
        CHECK_FALSE(cam.OrbitByInput(true, true, false, false, true));
        diff.ExpectEqualI64(std::format("orbit_f{}", f), "vx", g_AreaCamera.angle.vx, cam.State().angle.vx);
        diff.ExpectEqualI64(std::format("orbit_f{}", f), "vz", g_AreaCamera.angle.vz, cam.State().angle.vz);
    }
    g_PadStates[0].held = 0u;
    Game_CameraOrbitByPad();
    CHECK(cam.OrbitByInput(false, false, false, false, false));

    for (u32 f = 0u; f < 20u; ++f) {
        Game_EaseCameraToRest();
        const bool rested = cam.EaseToRest();
        diff.ExpectEqualI64(std::format("ease_f{}", f), "vx", g_AreaCamera.angle.vx, cam.State().angle.vx);
        diff.ExpectEqualI64(std::format("ease_f{}", f), "vz", g_AreaCamera.angle.vz, cam.State().angle.vz);
        if (rested) break;
    }
    CHECK(cam.State().angle.vx == kCameraRestPitch);
    CHECK(cam.State().angle.vz == kCameraRestYaw);

    // 5. Screen shake + widescreen projection checks (4:3, 16:9, 21:9).
    cam.TriggerShake(12, 4u);
    const auto s0 = cam.Step(false);
    const auto s1 = cam.Step(false);
    CHECK(s0.translation_x != s1.translation_x);
    (void)cam.Step(false);
    (void)cam.Step(false);
    CHECK(cam.State().shake.remaining_frames == 0u);
    CHECK(cam.State().shake.offset_x == 0);

    const auto proj_43 = cam.ComputeWidescreenProjection(320u, 240u);
    const auto proj_169 = cam.ComputeWidescreenProjection(1920u, 1080u);
    const auto proj_219 = cam.ComputeWidescreenProjection(2560u, 1080u);
    CHECK(proj_43.horizontal_fov_scale == doctest::Approx(1.0));
    CHECK(proj_43.extra_cull_cells_x == 0);
    CHECK(proj_169.horizontal_fov_scale == doctest::Approx(4.0 / 3.0).epsilon(0.01));
    CHECK(proj_169.extra_cull_cells_x > 0);
    CHECK(proj_219.extra_cull_cells_x > proj_169.extra_cull_cells_x);

    MESSAGE("Camera oracle assertions: ", diff.AssertionCount(), ", divergences: ", diff.DivergenceCount());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
}

TEST_CASE(
    "oracle/field_scenario: SlotMap actor pool (Classic 30 vs Unlocked >30), Area Setup VM, and Actor Script VM") {
    DecompOracle oracle;
    SeedDummyAreaScriptTable();
    SeedDummySoundBanks();
    GameStateDiff diff;

    // 1. Exact opcode length table parity (s_ScriptOpcodeLengths[16] & s_ActorScriptLengths[256]).
    for (usize i = 0u; i < 16u; ++i) {
        diff.ExpectEqualI64("setup_op_len", std::format("op_{:X}", i), s_ScriptOpcodeLengths[i],
                            kSetupRecordLengths[i]);
    }
    for (u32 op = 0u; op < 256u; ++op) {
        diff.ExpectEqualI64("actor_op_len", std::format("op_{:02X}", op), s_ActorScriptLengths[op],
                            ActorScriptVm::OpcodeLength(static_cast<u8>(op)));
    }

    // Build flat 20x20 map in both PSX RAM and FieldMapGrid.
    std::vector<FieldTile> tiles(20u * 20u);
    for (auto& t : tiles) {
        t.corners = {2, 2, 2, 2};
        t.grid = 1u;
    }
    const auto raw_bundle = BuildAndLoadMapBundle(20u, 20u, tiles, 0u);
    FieldMapGrid grid = *FieldMapGrid::ParseMapBundleBytes(raw_bundle);

    // 2. Verify all 16 active SCRIPT_TEST_* predicates against g_AreaScriptTests in bof3-decomp.
    WorldFlagStore sim_flags{};
    PartySimulationState sim_party(PartyLimits::Classic1to1());
    sim_party.roster.resize(8u);
    for (u32 i = 0u; i < 8u; ++i) sim_party.roster[i].record_slot = i;
    sim_party.roster[2u].party_flags = kPartyFlagJoined;
    sim_party.inventory.vital_items.push_back(7u);
    sim_party.unlocked_genes_mask = (1ull << 5u);

    sim_flags.SetScenarioFlag(3u, 11u);
    sim_flags.SetEventFlag(42u);
    sim_flags.script_vars = {10u, 20u, 30u, 40u};

    // Mirror identical state to bof3-decomp globals.
    g_ScenarioState.scenario_id = 3;
    g_ScenarioState.step = 5;
    g_ScenarioState.flags_01 = 1u;
    g_ScriptScenarioId = 3u;
    g_GameArea.area_id = 45u;
    g_GameArea.cell_type = 2u;
    g_Game.members[0].chr.character_id = 4u;
    g_SaveData.characters[2].party_flags = 1u;
    g_SaveData.vital_item_ids[0] = 7u;
    g_SaveData.found_genes = (1u << 5u);
    g_ScriptVars[0] = 10u;
    g_ScriptVars[1] = 20u;
    g_ScriptVars[2] = 30u;
    g_ScriptVars[3] = 40u;
    SYS_SetFlag(g_SaveData.scene_flag_rows[3], 11u);
    SYS_SetFlag(g_SaveData.scene_event_flags, 42u);

    ScriptRuntimeContext sctx{
        .map = &grid,
        .flags = &sim_flags,
        .party = &sim_party,
        .area_id = 45u,
        .cell_type = 2u,
        .scenario_id = 3u,
        .scenario_step = 5u,
        .scenario_flags = 1u,
        .script_scenario_id = 3u,
        .leader_character_id = 4u,
    };

    const std::array<u8, 6u> test_args{{0u, 1u, 2u, 3u, 5u, 42u}};
    for (u8 tid = 0u; tid < 17u; ++tid) {
        if (tid == 10u) continue; // SCRIPT_TEST_SCRIPT_PC has NULL handler in g_AreaScriptTests
        for (u8 arg : test_args) {
            if (tid == 15u && arg >= 8u) continue;
            u8 arg_byte = arg;
            u8* ptr = &arg_byte;
            const bool exp_res = g_AreaScriptTests[tid](&ptr) != 0u;
            const bool act_res = AreaSetupVm::EvaluateTest(tid, arg, sctx);
            diff.ExpectEqualBool("script_test", std::format("t{}_a{}", tid, arg), exp_res, act_res);
        }
    }

    // Also test exact matches for scene_flag(11), vital(7), gene(5), area(45), var0..3, leader(4).
    const std::array<std::pair<u8, u8>, 10u> hit_pairs{{
        {0u, 3u},
        {1u, 45u},
        {2u, 11u},
        {3u, 10u},
        {4u, 20u},
        {5u, 30u},
        {6u, 40u},
        {11u, 4u},
        {13u, 7u},
        {16u, 5u},
    }};
    for (const auto& [tid, arg] : hit_pairs) {
        u8 arg_byte = arg;
        u8* ptr = &arg_byte;
        const bool exp_res = g_AreaScriptTests[tid](&ptr) != 0u;
        const bool act_res = AreaSetupVm::EvaluateTest(tid, arg, sctx);
        diff.ExpectEqualBool("script_test_hit", std::format("t{}_a{}", tid, arg), exp_res, act_res);
    }

    // 3. Area Setup Stream execution parity (If/Else, IfNot, IfChain, SetScenarioIdByte, Entity + Blocker records).
    // Note: use type 0x80 (Blocker, 12 bytes) and type 0x00 (Entity, 17 bytes) which don't require EMI scene records.
    auto make_blocker_rec = [](u8 dir, u8 x, u8 xh, u8 y, u8 yh, u8 mode) -> std::array<u8, 12u> {
        return {static_cast<u8>(0x80u | (dir & 0x0Fu)), 0u, 1u, 0x02u, xh, x, yh, y, mode, 3u, 0u, 0u};
    };
    std::vector<u8> setup_stream;
    auto push_bytes = [&](Span<const u8> b) { setup_stream.insert(setup_stream.end(), b.begin(), b.end()); };

    // 0xF0 (If scenario_id == 3): spawn blocker at (4, 5), else spawn at (9, 9)
    setup_stream.insert(setup_stream.end(), {0xF0u, 0x00u, 3u});
    push_bytes(make_blocker_rec(3u, 4u, 0u, 5u, 0u, 1u));
    setup_stream.push_back(0xFDu);
    push_bytes(make_blocker_rec(5u, 9u, 0u, 9u, 0u, 1u));
    setup_stream.push_back(0xFEu);

    // 0xF1 (IfNot event_flag 42): skipped; else branch spawns blocker at (6, 7) with half-x
    setup_stream.insert(setup_stream.end(), {0xF1u, 12u, 42u});
    push_bytes(make_blocker_rec(1u, 2u, 0u, 2u, 0u, 0u));
    setup_stream.push_back(0xFDu);
    push_bytes(make_blocker_rec(7u, 6u, 1u, 7u, 0u, 2u));
    setup_stream.push_back(0xFEu);

    // 0xF4 IfChain on var0 (==10): branch 1 fails (9), branch 2 hits (10) -> spawns at (10, 11)
    setup_stream.insert(setup_stream.end(), {0xF4u, 3u, 0xF6u, 9u});
    push_bytes(make_blocker_rec(0u, 1u, 0u, 1u, 0u, 0u));
    setup_stream.insert(setup_stream.end(), {0xF8u, 0xF6u, 10u});
    push_bytes(make_blocker_rec(4u, 10u, 0u, 11u, 0u, 3u));
    setup_stream.insert(setup_stream.end(), {0xF8u, 0xF7u});
    push_bytes(make_blocker_rec(2u, 15u, 0u, 15u, 0u, 0u));
    setup_stream.insert(setup_stream.end(), {0xF8u, 0xF5u, 0xFFu});

    // Run decomp Area_RunSetupStream with an empty AreaActorDefs table so Area_SceneSelectRecord safely no-ops.
    static AreaActorDefs s_empty_defs{};
    s_empty_defs.count = 0u;
    g_AreaRuntime.scene_records = s_empty_defs.records;
    std::memset(g_Actors, 0, sizeof(g_Actors));
    Area_RunSetupStream(setup_stream.data());

    ActorPool sim_pool(FieldLimits::Classic1to1());
    FieldMapGrid sim_grid = *FieldMapGrid::ParseMapBundleBytes(raw_bundle);
    sctx.map = &sim_grid;
    sctx.actors = &sim_pool;
    const AreaSetupResult setup_res = AreaSetupVm::ExecuteStream(setup_stream, sctx);

    diff.ExpectEqualI64("setup_stream", "spawned_count", 3, static_cast<i64>(setup_res.actors_spawned));
    for (u32 slot = 0u; slot < 3u; ++slot) {
        const auto* sim_a = sim_pool.FindBySlot(slot);
        REQUIRE(sim_a != nullptr);
        const Actor& dec_a = g_Actors[slot];
        diff.ExpectEqualBool("setup_actor", std::format("s{}_in_use", slot), ACTOR_IN_USE(dec_a), sim_a->InUse());
        diff.ExpectEqualI64("setup_actor", std::format("s{}_x", slot), dec_a.pos.x.fixed, sim_a->x_fixed);
        diff.ExpectEqualI64("setup_actor", std::format("s{}_y", slot), dec_a.pos.y.fixed, sim_a->y_fixed);
        diff.ExpectEqualI64("setup_actor", std::format("s{}_z", slot), static_cast<i16>(COORD_INT(dec_a.pos.z)),
                            sim_a->PosZInt());
        diff.ExpectEqualI64("setup_actor", std::format("s{}_dir", slot), dec_a.direction, sim_a->direction);
        diff.ExpectEqualI64("setup_actor", std::format("s{}_mode", slot), dec_a.header.mode, sim_a->mode);
    }
    // Blocker cells marked solid in both maps!
    diff.ExpectEqualI64("blocker_cell", "4_5", g_AreaMap.cell_codes[5 * 20 + 4], sim_grid.GetCellCode(4, 5));
    diff.ExpectEqualI64("blocker_cell", "6_7", g_AreaMap.cell_codes[7 * 20 + 6], sim_grid.GetCellCode(6, 7));
    diff.ExpectEqualI64("blocker_cell", "7_7", g_AreaMap.cell_codes[7 * 20 + 7], sim_grid.GetCellCode(7, 7));

    // 4. Actor_IsInRange & Actor_FindInRange parity.
    for (i32 qx = 3; qx <= 12; qx += 2) {
        for (i32 qy = 4; qy <= 12; qy += 2) {
            const i32 fx = qx << 16;
            const i32 fy = qy << 16;
            const i16 fz = sim_grid.SampleHeight(fx, fy);
            SetSelf(&g_Actors[29]); // non-colliding self
            const s8 exp_slot = Actor_FindInRange(fx, fy, 0);
            const auto act_slot = sim_pool.FindActorSlotInRange(fx, fy, fz, 0);
            diff.ExpectEqualI64("actor_in_range", std::format("q{}_{}", qx, qy), exp_slot,
                                act_slot.has_value() ? static_cast<i64>(*act_slot) : -1);
        }
    }

    // 5. Differential Actor Bytecode VM (Script_ReadValue, Script_FindLabel, Script_Run) parity.
    std::vector<u8> actor_bc = {
        // 0x00: set var0 = 7 (0xA0, 7)
        0xA0u,
        7u,
        // 0x02: inc var0 -> 8 (0xA2)
        0xA2u,
        // 0x03: if var0 (id=3) == 8 -> jump label 0x4001, else label 0x4002
        0x04u,
        8u,
        3u,
        0x40u,
        0x01u,
        0x40u,
        0x02u,
        // 0x0A: label 2 (skipped)
        0x0Au,
        0x02u,
        0xA0u,
        99u,
        // 0x0E: label 1 (hit!)
        0x0Au,
        0x01u,
        // 0x10: SET_POSITION (8, 0, 9, 1)
        0x0Du,
        8u,
        0u,
        9u,
        1u,
        // 0x15: PLAY_SE 0x12 (0xB0, 0x12)
        0xB0u,
        0x12u,
        // 0x17: WALK_FACING dir=3, steps=2 -> 0x10 + (3<<3) + 2 = 0x2A
        0x2Au,
        // 0x18: ROUTE_WAIT 5 -> 0x55
        0x55u,
        // 0x19: ADD_SCALE flag=1, dx=0x0100, dy=0x0200
        0xC3u,
        1u,
        0x01u,
        0x00u,
        0x02u,
        0x00u,
        // 0x1F: ADD_TINT r=4, g=8, b=12
        0xC6u,
        4u,
        8u,
        12u,
        // 0x23: TOGGLE_HIDDEN
        0xEBu,
        // 0x24: SET_SCENARIO_STATE 9
        0xF6u,
        9u,
        // 0x26: WAIT hold
        0xFFu,
    };

    // Check Script_FindLabel parity for both labels.
    ScriptState dec_st{};
    dec_st.cursor = 0x4001u;
    diff.ExpectEqualI64("find_label", "lbl1", Script_FindLabel(&dec_st, 1u, actor_bc.data()),
                        ActorScriptVm::FindLabel(0x4001u, 1u, actor_bc));
    dec_st.cursor = 0x4002u;
    diff.ExpectEqualI64("find_label", "lbl2", Script_FindLabel(&dec_st, 2u, actor_bc.data()),
                        ActorScriptVm::FindLabel(0x4002u, 2u, actor_bc));

    // Check Script_ReadValue across all 15 value IDs.
    std::memset(&g_Actors[0], 0, sizeof(Actor));
    g_Actors[0].script_pc = 17u;
    SetSelf(&g_Actors[0]);
    g_CurrentActor = &g_Actors[0];
    FieldActorRecord sim_actor{};
    sim_actor.anim_pc = 17u;
    sim_actor.move_mode = 3u;
    g_Actors[0].move_mode = 3u;
    g_Actors[0].scale.x = 0x10000;
    g_Actors[0].scale.y = 0x10000;
    g_Actors[0].header.flags = ACTOR_FLAG_IN_USE;

    for (u8 vid = 0u; vid <= 14u; ++vid) {
        if (vid == 2u || vid == 12u) continue; // full 32-bit word covered below
        diff.ExpectEqualI64("read_value", std::format("v{}", vid), Script_ReadValue(vid),
                            ActorScriptVm::ReadValue(vid, sim_actor, sctx));
    }

    // Step bytecode 7 ticks in BOTH compiled Script_Run and ActorScriptVm::Step and compare EVERY field!
    std::memset(&dec_st, 0, sizeof(dec_st));
    dec_st.move_mode = 3u;
    FieldEventBatch vm_events{};
    sctx.events = &vm_events;

    for (u32 tick = 0u; tick < 7u; ++tick) {
        const u8 exp_dir = Script_Run(&dec_st, actor_bc.data());
        g_Actors[0].direction = exp_dir;
        const u8 act_dir = ActorScriptVm::Step(sim_actor, actor_bc, sctx);
        const Str tt = std::format("vm_t{}", tick);
        diff.ExpectEqualI64(tt, "dir", exp_dir, act_dir);
        diff.ExpectEqualI64(tt, "cursor", dec_st.cursor, sim_actor.script_cursor);
        diff.ExpectEqualI64(tt, "x", g_Actors[0].pos.x.fixed, sim_actor.x_fixed);
        diff.ExpectEqualI64(tt, "y", g_Actors[0].pos.y.fixed, sim_actor.y_fixed);
        diff.ExpectEqualI64(tt, "z", static_cast<i16>(COORD_INT(g_Actors[0].pos.z)), sim_actor.PosZInt());
        diff.ExpectEqualI64(tt, "vel_x", g_Actors[0].vel.x, sim_actor.vel_x);
        diff.ExpectEqualI64(tt, "vel_y", g_Actors[0].vel.y, sim_actor.vel_y);
        diff.ExpectEqualI64(tt, "wait_timer", dec_st.wait_timer, sim_actor.wait_timer);
        diff.ExpectEqualI64(tt, "scale_x", g_Actors[0].scale.x, sim_actor.scale_x);
        diff.ExpectEqualI64(tt, "scale_y", g_Actors[0].scale.y, sim_actor.scale_y);
        diff.ExpectEqualI64(tt, "tint_r", static_cast<i8>(g_Actors[0].tint.rgb.r), sim_actor.tint_r);
        diff.ExpectEqualI64(tt, "hidden", (g_Actors[0].header.flags & ACTOR_FLAG_HIDDEN) != 0u ? 1 : 0,
                            sim_actor.IsHidden() ? 1 : 0);
        diff.ExpectEqualI64(tt, "var0", g_ScriptVars[0], sim_flags.script_vars[0u]);
        diff.ExpectEqualI64(tt, "scenario_step", g_ScenarioState.step, static_cast<i8>(sctx.scenario_step));
    }
    // Verify declarative AudioCue was emitted for 0xB0 0x12!
    REQUIRE(vm_events.audio_cues.size() == 1u);
    CHECK(vm_events.audio_cues[0u].kind == AudioCueKind::PlaySe);
    CHECK(vm_events.audio_cues[0u].cue_id == 0x12u);

    // 6. Classic1to1 (30-actor ceiling) vs UnlockedModern uncapped (> 30 actors) over typed SlotMap!
    std::vector<u8> big_setup;
    for (u32 i = 0u; i < 45u; ++i) {
        const auto rec = make_blocker_rec(static_cast<u8>(i & 7u), static_cast<u8>(i % 18u + 1u), 0u,
                                          static_cast<u8>(i / 18u + 1u), 0u, 0u);
        big_setup.insert(big_setup.end(), rec.begin(), rec.end());
    }
    big_setup.push_back(0xFFu);

    FieldEngine classic_eng(FieldLimits::Classic1to1());
    const auto c_res = classic_eng.LoadArea(1u, grid, 1 << 16, 1 << 16, 3u, big_setup);
    CHECK(c_res.actors_spawned == 30u);
    CHECK(c_res.actors_dropped_by_cap == 15u);
    CHECK(classic_eng.Actors().ActiveCount() == 30u);
    const auto cap_q = FieldAction(&classic_eng, SpawnActorFieldPayload{}).Query();
    CHECK_FALSE(cap_q.allowed);
    CHECK(cap_q.reason == FieldRejectReason::ActorCapReached);

    FieldEngine modern_eng(FieldLimits::UnlockedModern());
    const auto m_res = modern_eng.LoadArea(1u, grid, 1 << 16, 1 << 16, 3u, big_setup);
    CHECK(m_res.actors_spawned == 45u);
    CHECK(m_res.actors_dropped_by_cap == 0u);
    CHECK(modern_eng.Actors().ActiveCount() == 45u);

    // Spawn 75 MORE actors via FieldAction -> 120 live actors, then verify ABA-safe SlotMap Despawn.
    std::vector<ActorHandle> extra_handles;
    for (u32 i = 0u; i < 75u; ++i) {
        const auto d =
            FieldAction(&modern_eng, SpawnActorFieldPayload{.actor =
                                                                FieldActorRecord{
                                                                    .x_fixed = static_cast<i32>((i % 16u) << 16),
                                                                    .y_fixed = static_cast<i32>((i / 16u) << 16),
                                                                }})
                .Execute();
        REQUIRE(d.executed);
        REQUIRE(d.spawned_actor.has_value());
        extra_handles.push_back(*d.spawned_actor);
    }
    CHECK(modern_eng.Actors().ActiveCount() == 120u);
    const ActorHandle victim = extra_handles[10u];
    CHECK(FieldAction(&modern_eng, DespawnActorFieldPayload{.handle = victim}).Execute().executed);
    CHECK(modern_eng.Actors().ActiveCount() == 119u);
    CHECK(modern_eng.Actors().Find(victim) == nullptr); // stale handle rejected by generation!
    CHECK_FALSE(FieldAction(&modern_eng, DespawnActorFieldPayload{.handle = victim}).Query().allowed);

    MESSAGE("Actor/Setup VM oracle assertions: ", diff.AssertionCount(), ", divergences: ", diff.DivergenceCount());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
}

TEST_CASE("oracle/field_scenario: portals across compiled AreaLoads, SCENA00..SCENA19 progression, cutscenes, and Luau "
          "overrides") {
    DecompOracle oracle;
    GameStateDiff diff;

    // 1. Differential Area_RequestLinkAtCell across ALL real compiled g_AreaLoads[0..199] in bof3_code!
    u32 verified_portals = 0u;
    for (u16 area_id = 0u; area_id < AREA_COUNT; ++area_id) {
        const AreaLoad* load = g_AreaLoads[area_id];
        if (load == nullptr || load->exits == nullptr) continue;

        FieldMapGrid pgrid(255u, 255u);
        const auto* exits = reinterpret_cast<const OracleGameLocale*>(load->exits);
        const usize exit_count = static_cast<usize>(load->last_exit) + 1u;
        if (exit_count > 64u) continue;

        std::vector<std::vector<PortalConditionalChoice>> cond_lists;
        usize max_cond_idx = 0u;
        bool has_cond = false;
        for (usize i = 0u; i < exit_count; ++i) {
            if (exits[i].key == 0xFFFFu) {
                has_cond = true;
                max_cond_idx = std::max<usize>(max_cond_idx, exits[i].index);
            }
        }
        if (has_cond && load->exit_lists != nullptr && load->exit_counts != nullptr) {
            cond_lists.resize(max_cond_idx + 1u);
            auto* const* lists = reinterpret_cast<OracleGameLocaleChoice* const*>(load->exit_lists);
            for (usize cidx = 0u; cidx <= max_cond_idx; ++cidx) {
                if (lists[cidx] == nullptr) continue;
                const u8 cnt = load->exit_counts[cidx];
                // Retail loop stops on match or falls through to entry `cnt` (the default row after `cnt` guarded
                // rows).
                for (usize k = 0u; k <= cnt; ++k) {
                    const OracleGameLocaleChoice& src = lists[cidx][k];
                    cond_lists[cidx].push_back(PortalConditionalChoice{
                        .flag_row = src.flag_row,
                        .flag_bit = src.flag_bit,
                        .area_id = src.area_id,
                        .x_raw = src.x,
                        .y_raw = src.y,
                        .facing = src.facing,
                    });
                }
            }
            pgrid.SetConditionalExitLists(std::move(cond_lists));
        }

        for (usize i = 0u; i < exit_count; ++i) {
            pgrid.AddPortal(PortalExitSpec{
                .cx = exits[i].cx,
                .cy = exits[i].cy,
                .span = exits[i].span,
                .vertical_mode = exits[i].mode,
                .target_area_id = exits[i].key,
                .dest_x_raw = exits[i].index,
                .dest_y_raw = exits[i].alt,
                .dest_facing = exits[i].type,
                .choice_list_index = exits[i].index,
            });
        }

        WorldFlagStore pflags{};
        std::memset(g_SaveData.scene_flag_rows, 0, sizeof(g_SaveData.scene_flag_rows));
        g_GameArea.area_id = area_id;
        g_Game.flags = 0x80u; // skip music table lookup side effects

        for (usize i = 0u; i < exit_count; ++i) {
            const i32 cx = exits[i].cx;
            const i32 cy = exits[i].cy;
            const bool dec_none = Area_RequestLinkAtCell(cx, cy);
            const auto sim_portal = pgrid.ResolvePortalAtCell(cx, cy, pflags);
            diff.ExpectEqualBool("portal_found", std::format("a{}_e{}", area_id, i), !dec_none, sim_portal.has_value());
            if (!dec_none && sim_portal.has_value()) {
                ++verified_portals;
                const Str tag = std::format("a{}_e{}", area_id, i);
                diff.ExpectEqualI64(tag, "target_area", g_GameEntryAreaId, sim_portal->target_area_id);
                diff.ExpectEqualI64(tag, "dest_x", static_cast<i32>(g_GameEntryPosX), sim_portal->dest_x_fixed);
                diff.ExpectEqualI64(tag, "dest_y", static_cast<i32>(g_GameEntryPosY), sim_portal->dest_y_fixed);
                diff.ExpectEqualI64(tag, "facing", g_GameEntryFacing, sim_portal->dest_facing);
                diff.ExpectEqualBool(tag, "is_world_map", g_GameRequestType == 11u, sim_portal->is_world_map);
            }
        }
    }
    CHECK(verified_portals >= 100u);

    // 2. Differential Game_FindAreaTrigger parity across horizontal/vertical spans & all facing rules.
    std::array<u8, 15u> raw_triggers{{
        24u,
        20u,
        10u,
        0x08u,
        3u, // area 24, horiz (20..22, 10), any facing (8)
        24u,
        5u,
        8u,
        0x83u,
        4u, // area 24, vert (5, 8..11), facing 3 (Right)
        32u,
        12u,
        14u,
        0x05u,
        2u, // area 32, horiz (12..13, 14), facing 5 (Down)
    }};
    const std::vector<AreaStepTrigger> sim_triggers{{
        {.area_id = 24u,
         .cell_x = 20u,
         .cell_y = 10u,
         .required_facing = 8u,
         .vertical = false,
         .span = 3u,
         .target_step = 6u,
         .hook_tag = "mine_whelp"},
        {.area_id = 24u,
         .cell_x = 5u,
         .cell_y = 8u,
         .required_facing = 3u,
         .vertical = true,
         .span = 4u,
         .target_step = 9u,
         .hook_tag = "mine_gate"},
        {.area_id = 32u,
         .cell_x = 12u,
         .cell_y = 14u,
         .required_facing = 5u,
         .vertical = false,
         .span = 2u,
         .target_step = 4u,
         .hook_tag = "adult_dauna"},
    }};

    for (u16 aid : {u16{24u}, u16{32u}, u16{99u}}) {
        g_GameArea.area_id = aid;
        for (u8 facing = 0u; facing < 8u; ++facing) {
            g_Game.members[0].facing = facing;
            for (const auto& [tx, ty] : std::array<std::pair<u16, u16>, 6u>{{
                     {20u, 10u},
                     {22u, 10u},
                     {5u, 10u},
                     {5u, 12u},
                     {13u, 14u},
                     {0u, 0u},
                 }}) {
                const s8 exp_idx = Game_FindAreaTrigger(raw_triggers.data(), 3u, tx, ty);
                const i32 act_idx = MatchAreaTriggerTable(sim_triggers, aid, tx, ty, facing);
                diff.ExpectEqualI64("area_trigger", std::format("a{}_f{}_{}_{}", aid, facing, tx, ty), exp_idx,
                                    act_idx);
            }
        }
    }

    // 3. Multi-act scenario progression across SCENA00..SCENA19 (Act 1 Childhood -> Act 2 Adult -> Boat -> Myria ->
    // Ending).
    REQUIRE(AllChapterSpecs().size() == 20u);
    WorldNavigator world_nav;
    PhaseStack phases(GamePhase::Field, 4u);
    FieldEngine campaign(FieldLimits::UnlockedModern(), FieldEngineServices{.world = &world_nav, .phases = &phases});
    campaign.Sequencer().StartChapter(static_cast<u8>(ChapterId::NewGame), campaign.Flags());

    // Walk SCENA00 -> SCENA01 -> ... -> SCENA15 -> (skips SCENA16 Title!) -> SCENA17 Ending!
    std::vector<u8> visited_chapters{campaign.Sequencer().State().scenario_id};
    while (campaign.Sequencer().State().scenario_id < static_cast<u8>(ChapterId::Ending)) {
        const u8 cur = campaign.Sequencer().State().scenario_id;
        const auto* spec = FindChapterSpec(cur);
        REQUIRE(spec != nullptr);
        // Set pre-existing low-word flags to verify Scene_Start clears low 4 bytes on chapter entry.
        campaign.Flags().SetScenarioFlag(spec->next_chapter_id, 3u);

        // Compare chapter-advance rule against decomp Scene_RequestChapterAdvance + Game_EnterArea skip-16 rule.
        g_ScenarioState.scenario_id = static_cast<s8>(cur);
        g_ScenarioState.flags_01 = 0u;
        Scene_RequestChapterAdvance();
        u8 exp_next = static_cast<u8>(g_ScenarioState.scenario_id + 1);
        if (exp_next == SCENARIO_TITLE) exp_next = SCENARIO_ENDING;

        campaign.Sequencer().RequestChapterAdvance();
        REQUIRE(campaign.Sequencer().ApplyPendingChapterAdvance(campaign.Flags(), &phases));
        const u8 act_next = campaign.Sequencer().State().scenario_id;

        diff.ExpectEqualI64("chapter_advance", std::format("from_{:02}", cur), exp_next, act_next);
        diff.ExpectEqualBool("chapter_flag_clear", std::format("ch_{:02}", act_next), false,
                             campaign.Flags().TestScenarioFlag(act_next, 3u));
        visited_chapters.push_back(act_next);
    }
    CHECK(visited_chapters.size() == 17u); // 0..15 + 17 (16 skipped!)
    CHECK(std::ranges::find(visited_chapters, static_cast<u8>(ChapterId::Title)) == visited_chapters.end());
    CHECK(phases.Current() == GamePhase::Ending);

    // Verify all 20 chapter specs SCENA00..SCENA19 exist with canonical names.
    for (u8 id = 0u; id < 20u; ++id) {
        const auto* spec = FindChapterSpec(id);
        REQUIRE(spec != nullptr);
        CHECK(spec->code_name == std::format("SCENA{:02}", id));
    }

    // 4. Data-driven Cutscene Sequencer emitting all 5 declarative output types + PhaseStack push/pop.
    phases.Reset(GamePhase::Field, 167u);
    campaign.Sequencer().StartChapter(static_cast<u8>(ChapterId::MyriaStation), campaign.Flags());
    CutsceneSequence myria_seq{
        .id = "myria_finale",
        .chapter = ChapterId::MyriaStation,
        .steps =
            {
                {.kind = CutsceneOpKind::EmitCamera,
                 .id_a = 0u,
                 .id_b = 12u,
                 .arg_u8 = static_cast<u8>(CameraCueKind::PanAngle),
                 .camera_angle = CameraAngle3{-520, 0, 640}},
                {.kind = CutsceneOpKind::EmitAudio, .id_a = 0x2Au, .arg_u8 = static_cast<u8>(AudioCueKind::PlayBgm)},
                {.kind = CutsceneOpKind::ShowDialogue, .id_a = 42u, .id_b = 0u, .text_key = "myria.confrontation"},
                {.kind = CutsceneOpKind::TriggerBattle, .id_a = 198u, .id_b = 1u, .arg_u8 = 0x2Bu, .flag_bool = true},
                {.kind = CutsceneOpKind::RequestAreaChange,
                 .id_a = 199u,
                 .x_fixed = 16 << 16,
                 .y_fixed = 16 << 16,
                 .arg_u8 = 5u,
                 .flag_bool = true},
            },
    };
    campaign.Sequencer().StartCutscene(std::move(myria_seq), &phases);
    CHECK(phases.Current() == GamePhase::Cutscene);
    FieldEventBatch cs_events{};
    while (campaign.Sequencer().StepCutscene(campaign.Flags(), cs_events, &phases)) {
    }
    CHECK_FALSE(campaign.Sequencer().CutsceneActive());
    CHECK(phases.Current() == GamePhase::Field);
    CHECK(cs_events.camera_cues.size() == 1u);
    CHECK(cs_events.audio_cues.size() == 1u);
    CHECK(cs_events.dialogues.size() == 1u);
    CHECK(cs_events.battles.size() == 1u);
    CHECK(cs_events.battles[0u].is_boss);
    CHECK(cs_events.transitions.size() == 1u);
    CHECK(cs_events.transitions[0u].advance_chapter);
    CHECK(campaign.Sequencer().State().ChapterAdvancePending());

    // 5. Live Luau Field Trigger Overrides (trigger redirect, trigger cancel, portal redirect, walk speed override).
    ::sim::SimRuntime runtime;
    ::sim::LuauHost luau{runtime};
    REQUIRE(luau.EvalModChunk("field_mod", "control.luau", R"luau(
        game_hooks.on("field.trigger_override", function(step, tag, cancelled)
            if tag == "mine_whelp" then
                return 42, false
            end
            if tag == "mine_gate" then
                return step, true
            end
            return step, cancelled
        end, 10)
        game_hooks.on("field.portal_override", function(area_id, tag, cancelled)
            if area_id == 9 then
                return 175, false
            end
            return area_id, cancelled
        end, 10)
        game_hooks.on("field.walk_speed", function(speed, _tag, cancelled)
            return 5, cancelled
        end, 10)
    )luau")
                .has_value());

    FieldMapGrid luau_map(16u, 16u, 0, 0u);
    luau_map.AddPortal(PortalExitSpec{.cx = 8u,
                                      .cy = 8u,
                                      .span = 1u,
                                      .target_area_id = 9u,
                                      .dest_x_raw = 0x1000u,
                                      .dest_y_raw = 0x1000u,
                                      .dest_facing = 5u});

    FieldEngine luau_eng(FieldLimits::UnlockedModern(), FieldEngineServices{.luau = &luau});
    (void)luau_eng.LoadArea(24u, luau_map, 4 << 16, 4 << 16, 3u);
    luau_eng.SetAreaTriggers(sim_triggers);

    // Redirected trigger -> step 42!
    const auto trig_redirect =
        FieldAction(&luau_eng, AdvanceScenarioFieldPayload{.area_id = 24u, .cell_x = 20u, .cell_y = 10u}).Execute();
    CHECK(trig_redirect.executed);
    CHECK(luau_eng.Sequencer().State().step == 42);

    // Cancelled trigger -> rejected with TriggerCancelled!
    const auto trig_cancel =
        FieldAction(&luau_eng, AdvanceScenarioFieldPayload{.area_id = 24u, .cell_x = 5u, .cell_y = 8u}).Execute();
    CHECK_FALSE(trig_cancel.executed);
    CHECK(trig_cancel.reject_reason == FieldRejectReason::TriggerCancelled);

    // Portal override -> redirected from area 9 to area 175!
    const auto portal_ov = FieldAction(&luau_eng, PortalFieldPayload{.cell_x = 8, .cell_y = 8}).Execute();
    CHECK(portal_ov.executed);
    REQUIRE(portal_ov.events.transitions.size() == 1u);
    CHECK(portal_ov.events.transitions[0u].target_area_id == 175u);

    // Walk speed override -> speed index boosted to 5!
    const auto walk_ov =
        luau_eng.ComputeWalkVelocity(*luau_eng.Leader(), static_cast<u8>(FieldFacing::Right), 3u, false);
    CHECK(walk_ov.final_speed_index == 5u);

    MESSAGE("Portals/SCENA00..19/Luau oracle assertions: ", diff.AssertionCount(),
            ", divergences: ", diff.DivergenceCount());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    CHECK(diff.AssertionCount() >= 400u);
}

TEST_CASE("oracle/field_scenario: real retail disc (BOF3_DISC) area maps & catalog differential verification") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (disc_env == nullptr || disc_env[0] == '\0') {
        MESSAGE("BOF3_DISC not set; skipping real-disc field/area differential pass");
        return;
    }

    auto disc = psx::OpenExtractedTree(disc_env, "SLUS_004.22", psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    if (!disc) disc = psx::OpenDiscImage(disc_env, psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    REQUIRE(disc != nullptr);

    const auto compiled = DiscContentCompiler::CompileFromDisc(*disc);
    REQUIRE(compiled.has_value());
    const PrototypeCatalog& catalog = *compiled;
    REQUIRE(catalog.Areas().ActiveCount() >= 100u);

    DecompOracle oracle;
    GameStateDiff diff;

    // Sample representative retail areas spanning Act 1 Childhood, World Maps, Act 2 Adult, Boat, Desert, and Myria
    // Station.
    const std::array<StrView, 16u> retail_areas{{
        "BIN/WORLD00/AREA000.EMI",
        "BIN/WORLD00/AREA004.EMI",
        "BIN/WORLD00/AREA005.EMI",
        "BIN/WORLD00/AREA009.EMI",
        "BIN/WORLD00/AREA015.EMI",
        "BIN/WORLD00/AREA016.EMI",
        "BIN/WORLD00/AREA024.EMI",
        "BIN/WORLD01/AREA037.EMI",
        "BIN/WORLD01/AREA045.EMI",
        "BIN/WORLD01/AREA058.EMI",
        "BIN/WORLD02/AREA074.EMI",
        "BIN/WORLD02/AREA082.EMI",
        "BIN/WORLD03/AREA126.EMI",
        "BIN/WORLD03/AREA150.EMI",
        "BIN/WORLD04/AREA167.EMI",
        "BIN/WORLD04/AREA188.EMI",
    }};

    std::memset(g_Actors, 0, sizeof(g_Actors));
    std::memset(g_Game.members, 0, sizeof(g_Game.members));
    g_Game.current = &g_Game.members[0];
    SetSelf(&g_Game.members[0]);

    u32 loaded_areas = 0u;
    for (StrView emi_path : retail_areas) {
        auto raw_emi = disc->ReadFile(emi_path);
        if (!raw_emi.has_value() || raw_emi->empty()) continue;

        const auto emi_bytes = std::as_bytes(std::span{*raw_emi});
        const auto toc = bof3::assets::formats::ParseEmiToc(emi_bytes, emi_bytes.size());

        Span<const byte> map_span{};
        for (const auto& entry : toc.entries) {
            if (entry.file_type == 0u && entry.ram_ptr == bof3::assets::formats::kUsaAddresses.map) {
                if (entry.offset + entry.size <= emi_bytes.size()) {
                    map_span = emi_bytes.subspan(entry.offset, entry.size);
                    break;
                }
            }
        }
        if (map_span.size() < 48u || map_span.size() > 0x28000u) continue;

        auto parsed_grid = FieldMapGrid::ParseMapBundleBytes(map_span);
        REQUIRE(parsed_grid.has_value());
        const FieldMapGrid& grid = *parsed_grid;
        LoadRawMapBundleToDecomp(map_span);
        ++loaded_areas;

        const i32 step_x = std::max<i32>(1, grid.Width() / 8);
        const i32 step_y = std::max<i32>(1, grid.Height() / 8);
        for (i32 cy = 0; cy < static_cast<i32>(grid.Height()); cy += step_y) {
            for (i32 cx = 0; cx < static_cast<i32>(grid.Width()); cx += step_x) {
                for (u32 half = 0u; half < 4u; ++half) {
                    const i32 px = (cx << 16) | ((half & 1u) != 0u ? 0x8000 : 0);
                    const i32 py = (cy << 16) | ((half & 2u) != 0u ? 0x8000 : 0);
                    const Str ctx_tag = std::format("{}_{}_{}_h{}", emi_path, cx, cy, half);

                    const i16 exp_h = Area_HeightSample(px, py);
                    const i16 act_h = grid.SampleHeight(px, py, false);
                    diff.ExpectEqualI64(ctx_tag, "height", exp_h, act_h);

                    g_ScratchPad.cells.bytes[0] = 0u;
                    const s32 exp_step = Area_HeightGet(px, py, static_cast<u8>((cx + cy) & 7));
                    const bool exp_sf = g_ScratchPad.cells.bytes[0] != 0u;
                    bool act_sf = false;
                    const i16 act_step = grid.SampleHeightStep(px, py, static_cast<u8>((cx + cy) & 7), false, act_sf);
                    diff.ExpectEqualI64(ctx_tag, "step_h", static_cast<i16>(exp_step), act_step);
                    diff.ExpectEqualBool(ctx_tag, "step_flag", exp_sf, act_sf);

                    diff.ExpectEqualBool(ctx_tag, "cell_blocked",
                                         Area_CellIsBlocked(static_cast<u16>(cx), static_cast<u16>(cy)) != 0u,
                                         grid.IsCellBlocked(cx, cy));

                    if (cx > 0 && cy > 0 && cx + 1 < static_cast<i32>(grid.Width()) &&
                        cy + 1 < static_cast<i32>(grid.Height())) {
                        const bool exp_pl = Game_TestPlacement(px, py, 0, exp_h) != 0;
                        const bool act_pl = grid.TestPlacementBlocked(px, py, false, exp_h, false);
                        diff.ExpectEqualBool(ctx_tag, "placement", exp_pl, act_pl);
                    }
                }
            }
        }
    }

    CHECK(loaded_areas >= 12u);

    MESSAGE("Real-Disc BOF3_DISC field/area oracle assertions: ", diff.AssertionCount(),
            ", divergences: ", diff.DivergenceCount(), " across ", loaded_areas, " retail areas");
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    CHECK(diff.AssertionCount() >= 8000u);
}

} // namespace
