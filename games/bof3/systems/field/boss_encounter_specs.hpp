#pragma once

#include <bof3/systems/battle/boss_rules.hpp>
#include <bof3/assets/schema/types.hpp>

#include <array>

namespace bof3::detail {

inline constexpr u8 kSampleVictorySubStep = 5;

constexpr BossEncounterSpec MakeSampleEnc() noexcept {
    BossEncounterSpec s{};
    s.parameterized_hooks = true;
    s.ending_kind = BossEndingKind::StandardVictory;
    s.end_battle_kind = BossEndBattleKind::None;
    s.set_sub_step = true;
    s.victory_sub_step = kSampleVictorySubStep;
    return s;
}

struct EncounterEntry {
    u32 encounter_id = 0u;
    BossEncounterSpec spec{};
};

inline constexpr std::array<EncounterEntry, 20> kEncounterTable{{
    {14, // boss014 Rocky
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::ClearActors,
      .victory_script_var0 = 0x0C,
      .set_script_var0 = true,
      .actor_mask = 1U << 0}},
    {15, // boss015 Pooch
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::ClearActors,
      .victory_script_var0 = 0x4B,
      .set_script_var0 = true,
      .actor_mask = 1U << 1}},
    {17, // boss017 Mutant
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::ShowActors,
      .victory_script_var0 = 0x14,
      .set_script_var0 = true,
      .actor_mask = 1U << 0}},
    {22, // boss022 Contest Garr
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::ContestGarrAlwaysArea,
      .end_battle_kind = BossEndBattleKind::ShowAndSelectScript,
      .victory_script_var0 = 0x0C,
      .victory_bgm_id = 0x6A,
      .set_script_var0 = true,
      .set_bgm = true,
      .bgm_before_exit = true,
      .set_no_bgm = true,
      .actor_mask = 1U << 0,
      .end_scene_record = 0xAA,
      .end_script_id = 6,
      .end_set_scene_record = true,
      .end_set_mirror = true,
      .end_mirror_value = false,
      .end_clear_scale = true}},
    {23, // boss023 Bully
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::ClearActors,
      .victory_script_var0 = 0x0A,
      .set_script_var0 = true,
      .actor_mask = (1U << 0) | (1U << 1) | (1U << 2)}},
    {24, // boss024 Stallion
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::ClearActors,
      .victory_script_var0 = 5,
      .victory_bgm_id = 0x44,
      .set_script_var0 = true,
      .set_bgm = true,
      .bgm_before_exit = true,
      .set_no_bgm = true,
      .actor_mask = 1U << 3}},
    {29, // boss029 Dolphin
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::ClearActors,
      .victory_sub_step = 0x1C,
      .victory_bgm_id = 0x62,
      .set_sub_step = true,
      .set_bgm = true,
      .actor_mask = 1U << 0}},
    {30, // boss030 Gisshan
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::ClearActors,
      .victory_sub_step = 0x0C,
      .victory_bgm_id = 0x5A,
      .set_sub_step = true,
      .inc_script_var0 = true,
      .set_bgm = true,
      .actor_mask = (1U << 0) | (1U << 1) | (1U << 2)}},
    {31, // boss031 Garr Angel Tower
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::ShowAndSelectScript,
      .victory_sub_step = 0x14,
      .set_sub_step = true,
      .clear_keep_bgm_on_defeat = true,
      .actor_mask = 1U << 0,
      .end_script_id = 1,
      .end_set_current_actor = true,
      .end_set_mirror = true,
      .end_mirror_value = true}},
    {32, // boss032 Dragon Zombie
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::ShowAndSelectScript,
      .victory_sub_step = 0x0E,
      .victory_bgm_id = 0x6B,
      .set_sub_step = true,
      .set_bgm = true,
      .bgm_before_exit = true,
      .set_result_bit8 = true,
      .send_party_pose = true,
      .actor_mask = 1U << 0,
      .end_script_id = 0,
      .end_set_current_actor = true}},
    {37, // boss037 Elder
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::None,
      .victory_sub_step = 28,
      .set_sub_step = true}},
    {38, // boss038 Ammonite
     {.parameterized_hooks = true,
      .center_camera_on_enemy7 = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::None,
      .victory_sub_step = 0x20,
      .victory_script_var0 = 5,
      .victory_bgm_id = 0x77,
      .set_sub_step = true,
      .set_script_var0 = true,
      .set_bgm = true,
      .bgm_before_exit = true}},
    {40, MakeSampleEnc()}, // boss040 Sample 2
    {42, MakeSampleEnc()}, // boss042 Sample 4
    {44, MakeSampleEnc()}, // boss038 Sample 6
    {45, MakeSampleEnc()}, // boss049 Sample 7
    {46, MakeSampleEnc()}, // boss014 Sample 8 (BOSS046 copy)
    {48, MakeSampleEnc()}, // boss024 Sample 10
    {49,                   // boss049 Manmo
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::None,
      .victory_sub_step = 10,
      .set_sub_step = true}},
    {53, // boss040 Huge Slug
     {.parameterized_hooks = true,
      .ending_kind = BossEndingKind::StandardVictory,
      .end_battle_kind = BossEndBattleKind::None,
      .victory_sub_step = 38,
      .set_sub_step = true}},
}};

constexpr BossEncounterSpec LookupEncounterSpec(u32 encounter_id) noexcept {
    for (const auto& entry : kEncounterTable) {
        if (entry.encounter_id == encounter_id) return entry.spec;
    }
    return {};
}

} // namespace bof3::detail
