#pragma once

// [bof3:boss.gary_mogu] Source: BOSS001 (emi/boss/boss001/13 :: Boss001_OnBattleEvent, Boss001_StepGaryCollapse,
// Boss001_StepMoguCollapse) Retail boss001 overlay (Gary & Mogu Dauna Mine prologue encounter). Ported 1:1 from
// bof3-decomp/src/overlays/boss/boss001/13/boss001_13.c:
// - Whelp Breath scripted trigger & HP=1 drop
// - Area_CellSetPalette(99, 20) & Area_CellSetPalette(100, 20) floor charring
// - Gary & Mogu charred body drop + scene record 0x5F restoration on Battle_EndBattle.

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/data/bmagic_prim_emitter.hpp>

#include <array>

namespace bof3::story::boss {

using ::core::i32;
using ::core::u16;
using ::core::u32;
using ::core::u8;
inline constexpr u16 kBoss001AbilityWhelpBreath = 0x51u;
inline constexpr u16 kBoss001CharSceneRecord = 0x5Fu;
inline constexpr u16 kBoss001CharCellGary = 99u;
inline constexpr u16 kBoss001CharCellFloor = 100u;
#ifndef BOF3_BOSS001_CHAR_PALETTE_DECLARED
  #define BOF3_BOSS001_CHAR_PALETTE_DECLARED
inline constexpr u16 kBoss001CharPalette = 20u;
#endif
inline constexpr u16 kBoss001MoguCharTimer = 0x3Cu; // 60 ticks
inline constexpr i32 kBoss001CoordHalf = 0x8000;
inline constexpr u8 kBoss001BattleResultCharredBit = 4u;
inline constexpr u8 kBoss001DefeatScenarioStep = 6u;
inline constexpr u8 kBoss001DefeatScenarioSubStep = 0x32u;

inline constexpr std::array<u8, 12> kBossGaryScripts = {0x19u, 0x99u, 0x1Au, 0x9Au, 0x1Bu, 0x9Bu,
                                                        0x1Au, 0x9Au, 0x19u, 0x99u, 0x00u, 0x00u};
inline constexpr std::array<u8, 12> kBossGaryCharredScripts = {0x01u, 0x81u, 0x01u, 0x81u, 0x01u, 0x81u,
                                                               0x01u, 0x81u, 0x01u, 0x81u, 0x00u, 0x00u};
inline constexpr std::array<u8, 12> kBossMoguScripts = {0x14u, 0x94u, 0x15u, 0x95u, 0x16u, 0x96u,
                                                        0x15u, 0x95u, 0x14u, 0x94u, 0x00u, 0x00u};
inline constexpr std::array<u8, 12> kBossMoguCharredScripts = {0x00u, 0x80u, 0x00u, 0x80u, 0x00u, 0x80u,
                                                               0x00u, 0x80u, 0x00u, 0x80u, 0x00u, 0x00u};

enum class BossEventMode : u8 {
    ActionStart = 0,
    RestartBegin = 1,
    TurnEnd = 2,
    Tick = 3,
    EffectsLoaded = 4,
    RestartEnd = 5,
    BattleReset = 6,
};

struct GaryMoguActorState {
    u8 collapse_step = 0u;
    i32 pos_y_fixed = 0;
    i32 pos_z_int = 0;
    u16 scene_record = 0u;
    u8 script_id = 0u;
    bool mirror = true;
    bool charred = false;
    bool visible_in_area = false;
    std::array<u8, 12> active_scripts{};
};

struct GaryMoguEncounterState {
    u16 work_timer = 0u;
    u32 boss_flags = 0u;
    u8 battle_result = 0u;
    bool ryu_dragon_form = false;
    bool force_whelp_breath = false;
    i32 gary_hp = 100;
    i32 gary_max_hp = 100;
    i32 mogu_hp = 100;
    i32 mogu_max_hp = 100;
    GaryMoguActorState gary{};
    GaryMoguActorState mogu{};
};

struct GaryMoguEndingResult {
    u8 scenario_step = 0u;
    u8 scenario_sub_step = 0u;
    bool end_to_area = true;
};

class GaryMoguBoss {
public:
    static void Reset(GaryMoguEncounterState& state) noexcept;

    static void OnBattleEvent(GaryMoguEncounterState& state, BossEventMode mode, u8 active_battler, u16 ability_id,
                              bool reprisal_pending, u8 target_selector) noexcept;

    // Steps Gary's charred collapse: step 0 emits Area_CellSetPalette(99, 20);
    // step 1 drops charred body when work_timer == 0 & emits Area_CellSetPalette(100, 20).
    static void StepGaryCollapse(GaryMoguEncounterState& state, i32 sampled_height,
                                 spells::PsxPrimEmitter* emitter = nullptr);

    // Steps Mogu's charred collapse: step 0 arms work_timer = 0x3C;
    // step 1 decrements timer and drops charred body on zero.
    static void StepMoguCollapse(GaryMoguEncounterState& state, i32 sampled_height) noexcept;

    [[nodiscard]] static GaryMoguEndingResult ChooseBattleEnding(const GaryMoguEncounterState& state, u8 current_step,
                                                                 u8 current_sub_step, bool defeat) noexcept;

    static void EndBattleRestoreCharredActors(GaryMoguEncounterState& state) noexcept;
};

// Temporary compatibility aliases for render/scene callers (remove once render/scene migrates).
using Boss001EncounterState = GaryMoguEncounterState;
using Boss001Overlay = GaryMoguBoss;

} // namespace bof3::story::boss
