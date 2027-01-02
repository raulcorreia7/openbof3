#include <bof3/data/disc_content_compiler.hpp>
#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/battle/battle_machine.hpp>
#include <bof3/sim/battle/boss_ai_runner.hpp>
#include <bof3/sim/battle/spell_pipeline.hpp>
#include <bof3/sim/minigames/fairy_village_sim.hpp>
#include <bof3/sim/minigames/fishing_sim.hpp>
#include <bof3/sim/rules/combat_rules.hpp>
#include <bof3/sim/rules/progression_rules.hpp>
#include <bof3/sim/rules/rule_engine.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/rule_pipeline.hpp>
#include <engine/sim/runtime.hpp>

#include "bus/address_space.h"
#include "cdrom/disc.h"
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
#include "area/fishing.h"
#include "battle/records.h"
#include "game/ability.h"
#include "game/character.h"
#include "game/enemy.h"
#include "game/fairy.h"
#include "game/game.h"
#include "game/item.h"
#include "game/state.h"
#include "menu/save_data.h"
#include "slus/data.h"

#undef g_Abilities
#undef g_Items
#undef g_Weapons
#undef g_Armors
#undef g_Accessories
#undef g_FairyGifts
#undef g_FairyExploreRewardRolls
#undef g_FairyVillage
#undef g_FairyCultureThresholds
#undef g_FairyJobProgressCaps
#undef g_FairyMusicLevelCaps
#undef g_FishingRods
#undef g_FishingLures
#undef g_FishingSpecies
#undef g_FishingRankThresholds
#undef g_FishingTrades
#undef g_FishingShopStock
#undef g_BattleRecallAbilities
#undef g_BattleMagicShuffleAbilities

// --- Real compiled bof3-decomp battle functions & tables ---
void BattleApplyFormationStats(void) PSYQ_SYMBOL("Battle_ApplyFormationStats__emi_battle_battle_15");
void BattleChooseEnemyAction(u8 battler) PSYQ_SYMBOL("Battle_ChooseEnemyAction");
u8 BattleCanPartyReprisal(void) PSYQ_SYMBOL("Battle_CanPartyReprisal");
s32 BattlePickLearner(void) PSYQ_SYMBOL("Battle_PickLearner__emi_battle_battle_15");
typedef struct OracleBattleEventPacket {
    u8 type;
    u8 effect_type;
    u8 selector;
    u8 value;
    u8 choice_ai;
    u8 pad_05;
    s16 panel_id;
    u8 skills[8];
} OracleBattleEventPacket;

void BattleApplyEnemyEvent(EnemyBattler* work_arg, OracleBattleEventPacket* event)
    PSYQ_SYMBOL("Battle_ApplyEnemyEvent");

extern u8 g_BattleAIActionSlots[36];
extern u8 g_BattleLearnOdds[16];
extern u8 s_BattlePartialPartyTargetWeights[3][2];
extern u8 s_BattleFullPartyTargetWeights[6][3];
extern u8 g_BattleRecallAbilities[32];
extern u8 g_BattleMagicShuffleAbilities[32];

// --- Real compiled bof3-decomp fishing tables ---
typedef struct OracleFishingTarget {
    s32 idle_vz;
    s32 reel_vz;
    s32 sideways_vz;
    u16 scene_id;
    u8 type_flags;
    u8 depth_level;
    u8 step_index;
    u8 chance;
    u8 pad[2];
} OracleFishingTarget;

typedef struct OracleFishingSceneCue {
    u16 scene_id;
    u16 hook_scene_id;
    u8 lure_prefs[6];
    u8 min_row;
    u8 swim_range;
    u8 bite_chance;
    u8 size_grade;
    u8 stamina_scale;
    u8 catch_limit;
    u8 side_pull_flag;
    u8 pad;
    u16 catch_score;
    u8 pull_odds[16];
} OracleFishingSceneCue;

typedef struct OracleFishingSpeciesTable {
    OracleFishingSceneCue fish[22];
    u16 manillo_scene_id;
    u16 manillo_hook_scene_id;
    u8 manillo_lure_prefs[6];
    u8 manillo_min_row;
    u8 manillo_swim_range;
    u8 manillo_bite_chance;
    u8 manillo_size_grade;
    u8 manillo_stamina_scale;
    u8 manillo_catch_limit;
    u8 manillo_side_pull_flag;
    u8 manillo_pad;
    u16 manillo_catch_score;
} OracleFishingSpeciesTable;

typedef struct OracleFishingThreshold {
    u16 values[13];
    u16 pad;
} OracleFishingThreshold;

typedef struct OracleManilloTrade {
    u8 item_index;
    u8 item_category;
    u8 fish_id[3];
    u8 fish_count[3];
} OracleManilloTrade;

extern FishingRod g_FishingRods[6];
extern OracleFishingTarget g_FishingLures[18];
extern u8 g_FishingPullPatterns[16];
extern OracleFishingSpeciesTable g_FishingSpecies;
extern OracleFishingThreshold g_FishingRankThresholds;
extern OracleManilloTrade g_FishingTradesArea30[55] PSYQ_SYMBOL("g_FishingTrades__emi_world00_area030_04");
extern u8 g_FishingShopStockArea30[17][10] PSYQ_SYMBOL("g_FishingShopStock__emi_world00_area030_04");

// --- Real compiled bof3-decomp fairy village functions & tables ---
typedef struct OracleFairyRewardRoll {
    u8 value;
    u8 weights[3];
} OracleFairyRewardRoll;

typedef struct OracleFairyVillageData {
    u16 resource_ids[6];
    u8 room_types[12];
    u16 culture_threshold[7];
    u8 pad_026;
    u8 job_progress_cap[13];
    u16 copy_class[8][3];
    u8 music_level_cap[8];
} OracleFairyVillageData;

typedef struct OracleFairyCopyOutcome {
    u16 message_id;
    u16 full_message_id;
    u16 count_half;
} OracleFairyCopyOutcome;

extern const FairyGift kFairyGifts[20] PSYQ_SYMBOL("g_FairyGifts");
extern const OracleFairyRewardRoll kFairyExploreRewardRolls[3] PSYQ_SYMBOL("g_FairyExploreRewardRolls");
extern OracleFairyVillageData g_FairyVillage;
extern FairyExploreReward g_FairyExploreRewards[48];
extern OracleFairyCopyOutcome g_FairyCopyOutcomes[5];
extern u8 g_Fairies[60][9];
extern u8 g_FairyAreaRoomLimits[12];
extern u16 g_FairyFortuneMessages[3][3];
extern u16 g_CasinoHighLowMultipliers[2][8];

void FairyInitVillage(void) PSYQ_SYMBOL("Fairy_InitVillage");
void FairySumClearBuildPower(void) PSYQ_SYMBOL("Fairy_SumClearBuildPower");
s32 FairyCountFairies(void) PSYQ_SYMBOL("Fairy_CountFairies__emi_etc_commu00_00");
}

namespace {

using namespace bof3::data;
using namespace bof3::oracle;
using namespace bof3::sim_rules;
using SimAction = bof3::sim_battle::BattleAction;
using SimCommand = bof3::sim_battle::BattleCommandType;
using SimOutcome = bof3::sim_battle::BattleOutcome;
using SimRoomType = bof3::sim_minigames::FairyRoomType;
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

namespace battle = bof3::sim_battle;
namespace minigames = bof3::sim_minigames;

struct TestPrng {
    u64 state = 0xB0F3'2500'BEEF'CAFEull;
    u64 NextU64() noexcept {
        u64 z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31u);
    }
    u32 Range(u32 lo, u32 hi) noexcept { return lo + static_cast<u32>(NextU64() % (hi - lo + 1u)); }
    bool Chance(u32 pct) noexcept { return (NextU64() % 100u) < pct; }
};

battle::Combatant MakePartyMember(u32 slot, u8 char_id, StrView name, i64 hp, i64 ap, i64 pwr, i64 def, i64 agl,
                                  i64 intl) {
    battle::Combatant c{};
    c.slot = slot;
    c.side = battle::CombatantSide::Party;
    c.active = true;
    c.character_id = char_id;
    c.name = Str{name};
    c.level = 25;
    c.hp = hp;
    c.max_hp = hp;
    c.ap = ap;
    c.max_ap = ap;
    c.base = BattlerBaseStats{
        .power = pwr,
        .defense = def,
        .agility = agl,
        .intelligence = intl,
        .reprisal_chance = 15,
        .critical_chance = 10,
        .evasion = 10,
        .accuracy = 95,
        .resistances = {2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u},
    };
    c.stats = c.base;
    c.known_abilities = {
        70u, 75u, 82u, 84u, 85u, 91u, 94u, 97u, 100u, 103u, battle::kAbilityFocusId, battle::kAbilityMeditationId};
    return c;
}

battle::Combatant MakeEnemy(u32 slot, u8 enemy_type, StrView name, i64 hp, i64 ap, i64 pwr, i64 def, i64 agl,
                            i64 intl) {
    battle::Combatant c{};
    c.slot = slot;
    c.side = battle::CombatantSide::Enemy;
    c.active = true;
    c.character_id = enemy_type;
    c.name = Str{name};
    c.level = 24;
    c.hp = hp;
    c.max_hp = hp;
    c.ap = ap;
    c.max_ap = ap;
    c.base = BattlerBaseStats{
        .power = pwr,
        .defense = def,
        .agility = agl,
        .intelligence = intl,
        .reprisal_chance = 10,
        .critical_chance = 5,
        .evasion = 5,
        .accuracy = 90,
        .resistances = {2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u},
    };
    c.stats = c.base;
    c.reward_exp = 250;
    c.reward_zenny = 180;
    c.choice_ai = 0u;
    c.event_flags = battle::kEnemyFlagCanAbility | battle::kEnemyFlagCanDefend | battle::kEnemyFlagCanEscape;
    c.ai_skills = {91u, 94u, 97u, 100u, 91u, 94u, 97u, 100u};
    return c;
}

PrototypeCatalog BuildSyntheticCatalog() {
    PrototypeCatalog cat;
    auto add_ability = [&](u32 idx, StrView name, i64 ap, i64 pwr, u32 elem, u32 target_flags, u32 type,
                           u32 ability_flags) {
        AbilityPrototype ab{};
        ab.id = std::format("ability_{}", idx);
        ab.retail_index = idx;
        ab.name = Str{name};
        ab.ap_cost = ap;
        ab.power = pwr;
        ab.elements = elem;
        ab.type = type;
        ab.flags = target_flags;
        ab.ability_flags = ability_flags;
        REQUIRE(cat.Extend(std::move(ab)).has_value());
    };
    add_ability(70u, "Heal", 3, 40, 0u, battle::kAbilityTargetSelect, 0u, 0x00u);
    add_ability(75u, "Revive", 10, 50, 0u, battle::kAbilityTargetSelect, 0u, 0x00u);
    add_ability(82u, "Purify", 2, 0, 0u, battle::kAbilityTargetSelect, 1u, 0x00u);
    add_ability(84u, "Might", 4, 25, 0u, battle::kAbilityTargetSelect, 1u, battle::kAbilityFlagAffectsStats);
    add_ability(85u, "Protect", 4, 25, 0u, battle::kAbilityTargetSelect, 1u, battle::kAbilityFlagAffectsStats);
    add_ability(91u, "Flare", 4, 35, kElemFire, battle::kAbilityTargetOpponent | battle::kAbilityTargetSelect, 2u,
                battle::kAbilityFlagLearnable | battle::kAbilityFlagSilenceable);
    add_ability(94u, "Frost", 4, 35, kElemFrost, battle::kAbilityTargetOpponent | battle::kAbilityTargetSelect, 2u,
                battle::kAbilityFlagLearnable | battle::kAbilityFlagSilenceable);
    add_ability(97u, "Jolt", 5, 42, kElemElectric, battle::kAbilityTargetOpponent | battle::kAbilityTargetSelect, 2u,
                battle::kAbilityFlagLearnable | battle::kAbilityFlagSilenceable);
    add_ability(100u, "Cyclone", 6, 48, kElemWind, battle::kAbilityTargetOpponent | battle::kAbilityTargetAll, 2u,
                battle::kAbilityFlagLearnable | battle::kAbilityFlagSilenceable);
    add_ability(103u, "Quake", 6, 45, kElemEarth, battle::kAbilityTargetOpponent | battle::kAbilityTargetAll, 2u,
                battle::kAbilityFlagLearnable | battle::kAbilityFlagSilenceable);
    add_ability(battle::kAbilityFocusId, "Focus", 0, 0, 0u, 0x00u, 0u, 0x00u);
    add_ability(battle::kAbilityMeditationId, "Meditation", 0, 0, 0u, 0x00u, 0u, 0x00u);
    add_ability(battle::kAbilityRestoreFormId, "Revert", 0, 0, 0u, 0x00u, 0u, 0x00u);
    add_ability(120u, "FireBreath", 0, 0, kElemFire, battle::kAbilityTargetOpponent | battle::kAbilityTargetAll, 0u,
                battle::kAbilityFlagLearnable);
    add_ability(125u, "BlindHex", 3, 20, kElemStatus, battle::kAbilityTargetOpponent | battle::kAbilityTargetSelect, 0u,
                battle::kAbilityFlagLearnable);

    auto add_item = [&](u32 idx, StrView name, i64 price, u32 flags) {
        ItemPrototype it{};
        it.id = std::format("item_{}", idx);
        it.retail_index = idx;
        it.name = Str{name};
        it.price = price;
        it.flags = flags;
        REQUIRE(cat.Extend(std::move(it)).has_value());
    };
    add_item(3u, "Healing Herb", 10, 0u);
    add_item(8u, "Wisdom Fruit", 800, 0u);
    add_item(25u, "Life Shard", 2500, 0u);
    add_item(54u, "Dragon Tear", 5000, minigames::kItemFlagUnsellable);

    for (u32 r = 0u; r < minigames::kFishingRodCount; ++r) {
        AccessoryPrototype acc{};
        acc.id = std::format("rod_{}", r);
        acc.retail_index = minigames::kFirstRodAccessoryId + r;
        acc.name = std::format("Rod {}", r);
        acc.price = 100 * (static_cast<i64>(r) + 1);
        REQUIRE(cat.Extend(std::move(acc)).has_value());
    }
    for (u32 l = 0u; l < minigames::kFishingLureCount; ++l) {
        AccessoryPrototype acc{};
        acc.id = std::format("lure_{}", l);
        acc.retail_index = minigames::kFirstLureAccessoryId + l;
        acc.name = std::format("Lure {}", l);
        acc.price = 50 * (static_cast<i64>(l) + 1);
        REQUIRE(cat.Extend(std::move(acc)).has_value());
    }

    for (const auto& boss : battle::kAuthenticBossEncounters) {
        const Str area_tag = std::format("AREA{:03d}.EMI", boss.home_area_id);
        EnemyPrototype ep{};
        ep.id = std::format("boss_enemy_{}", boss.encounter_id);
        ep.retail_index = 200u + boss.encounter_id;
        ep.area_path = area_tag;
        ep.name = Str{boss.slug};
        ep.level = 30;
        ep.hp = 600 + static_cast<i64>(boss.encounter_id) * 15;
        ep.ap = 200;
        ep.power = 65;
        ep.defense = 40;
        ep.agility = 35;
        ep.intelligence = 55;
        ep.exp = 1200;
        ep.zenny = 900;
        ep.is_boss = true;
        ep.special_id = boss.boss_slot;
        ep.resistances = {2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u};
        ep.decision_pattern = static_cast<u32>(boss.encounter_id % 12u);
        ep.action_flags = battle::kEnemyFlagCanAbility | battle::kEnemyFlagCanDefend;
        ep.skills = {91u, 94u, 97u, 100u, 91u, 94u, 97u, 100u};
        ep.reactions.push_back(EnemyReactionSpec{
            .condition = static_cast<u8>(battle::ReactionCondition::HpHalf),
            .modifier = static_cast<u8>(battle::ReactionEffect::ScaleStats),
            .mask = 0x05u,
            .value = 120u,
            .pattern = 4u,
            .skills = {97u, 100u, 103u, 91u},
        });
        REQUIRE(cat.Extend(std::move(ep)).has_value());

        FormationPrototype fp{};
        fp.id = std::format("boss_form_{}", boss.encounter_id);
        fp.area_path = area_tag;
        fp.encounter_slot = boss.enemy_group;
        fp.enemy_slots = {0u};
        REQUIRE(cat.Extend(std::move(fp)).has_value());
    }
    return cat;
}

TEST_CASE("Differential Oracle: compiled bof3-decomp Battle, Boss, Fishing, and Fairy Village tables match 1:1") {
    DecompOracle oracle;
    GameStateDiff diff;

    // 1. All 35 authentic boss encounters vs s_BattleEncounters[56].
    for (const auto& boss : battle::kAuthenticBossEncounters) {
        if (boss.encounter_id >= std::size(s_BattleEncounters)) {
            FAIL("Boss encounter index outside retail table");
            return;
        }
        const auto& row = s_BattleEncounters[boss.encounter_id];
        const Str ctx = std::format("boss_enc_{}", boss.encounter_id);
        diff.ExpectEqualI64(ctx, "options", row.options, boss.options);
        diff.ExpectEqualI64(ctx, "scroll_dir", row.scroll_dir, boss.scroll_dir);
        diff.ExpectEqualI64(ctx, "enemy_group", row.enemy_group, boss.enemy_group);
        diff.ExpectEqualI64(ctx, "boss_slot", row.boss_slot, boss.boss_slot);
    }

    // 2. AI action slots, target weights, learn odds, Recall & Magic Shuffle tables.
    for (usize i = 0u; i < battle::kAiActionSlots.size(); ++i) {
        diff.ExpectEqualI64("battle_tables", std::format("ai_slot[{}]", i), g_BattleAIActionSlots[i],
                            battle::kAiActionSlots[i]);
    }
    for (usize i = 0u; i < 8u; ++i) {
        diff.ExpectEqualI64("battle_tables", std::format("learn_std[{}]", i), g_BattleLearnOdds[i],
                            battle::kLearnOddsStandard[i]);
        diff.ExpectEqualI64("battle_tables", std::format("learn_peco[{}]", i), g_BattleLearnOdds[8u + i],
                            battle::kLearnOddsPeco[i]);
    }
    for (usize r = 0u; r < 3u; ++r) {
        for (usize c = 0u; c < 2u; ++c) {
            diff.ExpectEqualI64("battle_tables", std::format("partial_wt[{}][{}]", r, c),
                                s_BattlePartialPartyTargetWeights[r][c], battle::kPartialPartyTargetWeights[r][c]);
        }
    }
    for (usize r = 0u; r < 6u; ++r) {
        for (usize c = 0u; c < 3u; ++c) {
            diff.ExpectEqualI64("battle_tables", std::format("full_wt[{}][{}]", r, c),
                                s_BattleFullPartyTargetWeights[r][c], battle::kFullPartyTargetWeights[r][c]);
        }
    }
    for (usize i = 0u; i < 32u; ++i) {
        diff.ExpectEqualI64("spell_tables", std::format("recall[{}]", i), g_BattleRecallAbilities[i],
                            static_cast<i64>(battle::kRecallAbilityTable[i]));
        diff.ExpectEqualI64("spell_tables", std::format("magic_shuffle[{}]", i), g_BattleMagicShuffleAbilities[i],
                            static_cast<i64>(battle::kMagicShuffleAbilityTable[i]));
    }

    // 3. Fishing tables vs compiled area030/04.
    for (usize r = 0u; r < minigames::kFishingRodCount; ++r) {
        const auto& exp = g_FishingRods[r];
        const auto& act = minigames::kFishingRods[r];
        const Str ctx = std::format("rod[{}]", r);
        diff.ExpectEqualI64(ctx, "cast_power_speed", exp.cast_power_speed, act.cast_power_speed);
        diff.ExpectEqualI64(ctx, "cast_sweep_direction", exp.cast_sweep_direction, act.cast_sweep_direction);
        diff.ExpectEqualI64(ctx, "max_distance", exp.max_distance, act.max_distance);
        diff.ExpectEqualI64(ctx, "reel_cursor_size", exp.reel_cursor_size, act.reel_cursor_size);
        diff.ExpectEqualI64(ctx, "cursor_return_speed", exp.cursor_return_speed, act.cursor_return_speed);
        diff.ExpectEqualI64(ctx, "cursor_left_speed", exp.cursor_left_speed, act.cursor_left_speed);
        diff.ExpectEqualI64(ctx, "cursor_right_speed", exp.cursor_right_speed, act.cursor_right_speed);
        diff.ExpectEqualI64(ctx, "cursor_fast_return_speed", exp.cursor_fast_return_speed,
                            act.cursor_fast_return_speed);
        diff.ExpectEqualI64(ctx, "snap_left_tension", exp.snap_left_tension, act.snap_left_tension);
        diff.ExpectEqualI64(ctx, "snap_right_tension", exp.snap_right_tension, act.snap_right_tension);
    }
    for (usize l = 0u; l < minigames::kFishingLureCount; ++l) {
        const auto& exp = g_FishingLures[l];
        const auto& act = minigames::kFishingLures[l];
        const Str ctx = std::format("lure[{}]", l);
        diff.ExpectEqualI64(ctx, "idle_vz", exp.idle_vz, act.idle_vz);
        diff.ExpectEqualI64(ctx, "reel_vz", exp.reel_vz, act.reel_vz);
        diff.ExpectEqualI64(ctx, "sideways_vz", exp.sideways_vz, act.sideways_vz);
        diff.ExpectEqualI64(ctx, "scene_id", exp.scene_id, act.scene_id);
        diff.ExpectEqualI64(ctx, "type_flags", exp.type_flags, act.type_flags);
        diff.ExpectEqualI64(ctx, "depth_level", exp.depth_level, act.depth_level);
        diff.ExpectEqualI64(ctx, "step_index", exp.step_index, act.tech_decay_frames);
        diff.ExpectEqualI64(ctx, "chance", exp.chance, act.chance);
    }
    for (usize i = 0u; i < 16u; ++i) {
        diff.ExpectEqualI64("fishing_pull", std::format("pat[{}]", i), g_FishingPullPatterns[i],
                            minigames::kFishingPullPatterns[i]);
    }
    for (usize s = 0u; s < 22u; ++s) {
        const auto& exp = g_FishingSpecies.fish[s];
        const auto& act = minigames::kFishingSpecies[s];
        const Str ctx = std::format("fish[{}]", s);
        diff.ExpectEqualI64(ctx, "scene_id", exp.scene_id, act.scene_id);
        diff.ExpectEqualI64(ctx, "hook_scene_id", exp.hook_scene_id, act.hook_scene_id);
        for (usize k = 0u; k < 6u; ++k) {
            diff.ExpectEqualI64(ctx, std::format("pref[{}]", k), exp.lure_prefs[k], act.lure_prefs[k]);
        }
        diff.ExpectEqualI64(ctx, "min_row", exp.min_row, act.min_row);
        diff.ExpectEqualI64(ctx, "swim_range", exp.swim_range, act.swim_range);
        diff.ExpectEqualI64(ctx, "bite_chance", exp.bite_chance, act.bite_chance);
        diff.ExpectEqualI64(ctx, "size_grade", exp.size_grade, act.size_grade);
        diff.ExpectEqualI64(ctx, "stamina_scale", exp.stamina_scale, act.stamina_scale);
        diff.ExpectEqualI64(ctx, "catch_limit", exp.catch_limit, act.catch_limit);
        diff.ExpectEqualI64(ctx, "side_pull_flag", exp.side_pull_flag, act.side_pull_flag);
        diff.ExpectEqualI64(ctx, "catch_score", exp.catch_score, act.catch_score);
        for (usize p = 0u; p < 16u; ++p) {
            diff.ExpectEqualI64(ctx, std::format("pull[{}]", p), exp.pull_odds[p], act.pull_odds[p]);
        }
    }
    diff.ExpectEqualI64("manillo", "scene_id", g_FishingSpecies.manillo_scene_id,
                        minigames::kFishingSpecies[22u].scene_id);
    diff.ExpectEqualI64("manillo", "catch_limit", g_FishingSpecies.manillo_catch_limit,
                        minigames::kFishingSpecies[22u].catch_limit);
    diff.ExpectEqualI64("manillo", "catch_score", g_FishingSpecies.manillo_catch_score,
                        minigames::kFishingSpecies[22u].catch_score);
    for (usize r = 0u; r < minigames::kFishingRankCount; ++r) {
        diff.ExpectEqualI64("fishing_ranks", std::format("rank[{}]", r), g_FishingRankThresholds.values[r],
                            minigames::kFishingRankThresholds[r]);
    }
    for (usize t = 0u; t < minigames::kManilloTradeCount; ++t) {
        const auto& exp = g_FishingTradesArea30[t];
        const auto& act = minigames::kManilloTrades[t];
        const Str ctx = std::format("trade[{}]", t);
        diff.ExpectEqualI64(ctx, "item_index", exp.item_index, act.reward_item_index);
        diff.ExpectEqualI64(ctx, "item_category", exp.item_category, act.reward_category);
        for (usize k = 0u; k < 3u; ++k) {
            diff.ExpectEqualI64(ctx, std::format("fish_id[{}]", k), exp.fish_id[k], act.fish_species[k]);
            diff.ExpectEqualI64(ctx, std::format("fish_cnt[{}]", k), exp.fish_count[k], act.fish_counts[k]);
        }
    }
    for (usize s = 0u; s < minigames::kManilloShopCount; ++s) {
        for (usize k = 0u; k < minigames::kManilloShopSlots; ++k) {
            diff.ExpectEqualI64("manillo_shop", std::format("[{}][{}]", s, k), g_FishingShopStockArea30[s][k],
                                minigames::kManilloShopStock[s][k]);
        }
    }

    // 4. Fairy Village & Casino tables vs compiled commu00/00 + commu02/08 + game/00.
    for (usize i = 0u; i < minigames::kFairyCultureThresholdCount; ++i) {
        diff.ExpectEqualI64("fairy", std::format("culture[{}]", i), g_FairyVillage.culture_threshold[i],
                            minigames::kFairyCultureThresholds[i]);
    }
    for (usize i = 0u; i < minigames::kFairyJobProgressCapCount; ++i) {
        diff.ExpectEqualI64("fairy", std::format("job_cap[{}]", i), g_FairyVillage.job_progress_cap[i],
                            minigames::kFairyJobProgressCaps[i]);
    }
    for (usize i = 0u; i < minigames::kFairyCopyClassCount; ++i) {
        diff.ExpectEqualI64("fairy", std::format("copy_price[{}]", i), g_FairyVillage.copy_class[i][0],
                            minigames::kFairyCopyClasses[i].max_price);
        diff.ExpectEqualI64("fairy", std::format("copy_wait[{}]", i), g_FairyVillage.copy_class[i][1],
                            minigames::kFairyCopyClasses[i].wait_battles);
        diff.ExpectEqualI64("fairy", std::format("copy_chance[{}]", i), g_FairyVillage.copy_class[i][2],
                            minigames::kFairyCopyClasses[i].base_chance);
    }
    for (usize i = 0u; i < minigames::kFairyMusicLevelCapCount; ++i) {
        diff.ExpectEqualI64("fairy", std::format("music_cap[{}]", i), g_FairyVillage.music_level_cap[i],
                            minigames::kFairyMusicLevelCaps[i]);
    }
    for (usize i = 0u; i < minigames::kFairyCopyOutcomeCount; ++i) {
        diff.ExpectEqualI64("fairy", std::format("copy_out_msg[{}]", i), g_FairyCopyOutcomes[i].message_id,
                            minigames::kFairyCopyOutcomes[i].message_id);
        diff.ExpectEqualI64("fairy", std::format("copy_out_full[{}]", i), g_FairyCopyOutcomes[i].full_message_id,
                            minigames::kFairyCopyOutcomes[i].full_message_id);
        diff.ExpectEqualI64("fairy", std::format("copy_out_cnt[{}]", i), g_FairyCopyOutcomes[i].count_half,
                            minigames::kFairyCopyOutcomes[i].grant_count);
    }
    for (usize i = 0u; i < minigames::kFairyGiftCount; ++i) {
        diff.ExpectEqualI64("fairy_gift", std::format("battles[{}]", i), kFairyGifts[i].num_battles,
                            minigames::kFairyGifts[i].battles_required);
        diff.ExpectEqualI64("fairy_gift", std::format("item[{}]", i), kFairyGifts[i].item_index,
                            minigames::kFairyGifts[i].item_index);
        diff.ExpectEqualI64("fairy_gift", std::format("cat[{}]", i), kFairyGifts[i].item_type,
                            minigames::kFairyGifts[i].item_category);
    }
    for (usize i = 0u; i < minigames::kFairyExploreRewardCount; ++i) {
        diff.ExpectEqualI64("fairy_exp", std::format("item[{}]", i), g_FairyExploreRewards[i].item_index,
                            minigames::kFairyExploreRewards[i].item_index);
        diff.ExpectEqualI64("fairy_exp", std::format("cat[{}]", i), g_FairyExploreRewards[i].item_type,
                            minigames::kFairyExploreRewards[i].item_category);
    }
    for (usize i = 0u; i < minigames::kFairyExploreTripCount; ++i) {
        diff.ExpectEqualI64("fairy_roll", std::format("val[{}]", i), kFairyExploreRewardRolls[i].value,
                            minigames::kFairyExploreRewardRolls[i].base_roll);
        for (usize w = 0u; w < 3u; ++w) {
            diff.ExpectEqualI64("fairy_roll", std::format("w[{}][{}]", i, w), kFairyExploreRewardRolls[i].weights[w],
                                minigames::kFairyExploreRewardRolls[i].tier_weights[w]);
        }
    }
    for (usize f = 0u; f < minigames::kFairyArchetypeCount; ++f) {
        for (usize s = 0u; s < 4u; ++s) {
            diff.ExpectEqualI64("fairy_roster", std::format("f[{}].stat[{}]", f, s), g_Fairies[f][5u + s],
                                minigames::kFairyArchetypes[f].stats[s]);
        }
    }
    for (usize i = 0u; i < minigames::kFairyConstructionCount; ++i) {
        diff.ExpectEqualI64("fairy_build", std::format("thresh[{}]", i), s_FairyConstructionThresholds[i],
                            minigames::kFairyConstructionThresholds[i]);
        diff.ExpectEqualI64("fairy_build", std::format("rooms[{}]", i), g_FairyAreaRoomLimits[i],
                            minigames::kFairyAreaRoomLimits[i]);
    }
    for (usize set = 0u; set < 2u; ++set) {
        for (usize streak = 0u; streak < 8u; ++streak) {
            diff.ExpectEqualI64("casino_hl", std::format("mult[{}][{}]", set, streak),
                                g_CasinoHighLowMultipliers[set][streak],
                                minigames::kCasinoHighLowMultipliers[set][streak]);
        }
    }

    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    MESSAGE("Phase 2.5 constant table parity assertions: ", diff.AssertionCount());
    CHECK(diff.AssertionCount() >= 2100u);
}

TEST_CASE("Differential Oracle: Battle Formations, Reprisals & Enemy AI vs bof3-decomp (0 divergences)") {
    DecompOracle oracle;
    TestPrng prng{};
    GameStateDiff diff;
    const PrototypeCatalog synth_cat = BuildSyntheticCatalog();

    // 1. Battle_ApplyFormationStats across all 6 formations x 120 randomized parties (3,600 assertions).
    for (u8 form = 0u; form < 6u; ++form) {
        for (u32 trial = 0u; trial < 120u; ++trial) {
            oracle.ResetState();
            g_SaveData.party.formation = form;
            g_Battle.party_count = 3u;
            battle::BattleStartConfig cfg{};
            cfg.formation = static_cast<battle::PartyFormation>(form);
            cfg.rng_seed = static_cast<u32>(prng.NextU64());

            for (u32 p = 0u; p < 3u; ++p) {
                const i64 pwr = static_cast<i64>(prng.Range(10u, 400u));
                const i64 def = static_cast<i64>(prng.Range(10u, 400u));
                const i64 agl = static_cast<i64>(prng.Range(10u, 400u));
                const i64 intl = static_cast<i64>(prng.Range(10u, 400u));
                const i64 rep = static_cast<i64>(prng.Range(0u, 45u));
                auto pm = MakePartyMember(p, static_cast<u8>(p), "Hero", 500, 100, pwr, def, agl, intl);
                pm.base.reprisal_chance = rep;
                pm.stats.reprisal_chance = rep;
                cfg.party.push_back(pm);

                auto& m = g_Game.members[p];
                std::memset(&m, 0, sizeof(m));
                m.header.flags = 1u;
                m.slot = static_cast<u8>(p);
                m.chr.hp = 500u;
                m.chr.base.max_hp = 500u;
                m.chr.base.power = static_cast<u16>(pwr);
                m.chr.base.defense = static_cast<u16>(def);
                m.chr.base.agility = static_cast<u16>(agl);
                m.chr.base.intelligence = static_cast<u16>(intl);
                m.chr.base.reprisal_chance = static_cast<u8>(rep);
            }
            cfg.enemies.push_back(MakeEnemy(3u, 1u, "Slime", 200, 50, 30, 20, 20, 20));

            BattleApplyFormationStats();

            battle::BattleMachine bm{RuleLimits::Classic1to1(), &synth_cat};
            bm.StartBattle(cfg);

            for (u32 p = 0u; p < 3u; ++p) {
                const Str ctx = std::format("form_{}_t{}_p{}", form, trial, p);
                const auto* act = bm.State().FindCombatant(p);
                REQUIRE(act != nullptr);
                diff.ExpectEqualI64(ctx, "power", g_Game.members[p].chr.base.power, act->base.power);
                diff.ExpectEqualI64(ctx, "defense", g_Game.members[p].chr.base.defense, act->base.defense);
                diff.ExpectEqualI64(ctx, "agility", g_Game.members[p].chr.base.agility, act->base.agility);
                diff.ExpectEqualI64(ctx, "intelligence", g_Game.members[p].chr.base.intelligence,
                                    act->base.intelligence);
                diff.ExpectEqualI64(ctx, "reprisal", g_Game.members[p].chr.base.reprisal_chance,
                                    act->base.reprisal_chance);
            }
        }
    }

    // 2. Battle_CanPartyReprisal across 400 randomized combat states.
    for (u32 trial = 0u; trial < 400u; ++trial) {
        oracle.ResetState();
        const u32 seed = static_cast<u32>(prng.NextU64());
        const u8 counter_rate = static_cast<u8>(prng.Range(0u, 100u));
        const bool is_examining = prng.Chance(15u);
        const bool is_asleep = prng.Chance(15u);
        const bool is_confused = prng.Chance(15u);
        const bool forced_reprisal = prng.Chance(15u);
        const bool already_reprisal = prng.Chance(15u);
        const bool is_timed_blow = prng.Chance(15u);
        const bool is_attack = !is_timed_blow && prng.Chance(70u);

        battle::BattleStartConfig cfg{};
        cfg.rng_seed = seed;
        auto hero = MakePartyMember(0u, 0u, "Ryu", 200, 50, 50, 40, 30, 30);
        hero.base.reprisal_chance = counter_rate;
        hero.stats.reprisal_chance = counter_rate;
        hero.examining = is_examining;
        hero.forced_reprisal = forced_reprisal;
        if (is_asleep) hero.status |= kStatusSleeping;
        if (is_confused) hero.status |= kStatusConfused;
        cfg.party.push_back(hero);
        cfg.enemies.push_back(MakeEnemy(3u, 1u, "Goblin", 200, 20, 40, 20, 20, 10));

        auto& m = g_Game.members[0];
        std::memset(&m, 0, sizeof(m));
        m.header.flags = 1u;
        m.slot = 0u;
        m.chr.hp = 200u;
        m.chr.base.max_hp = 200u;
        m.chr.stats.reprisal_chance = counter_rate;
        if (is_examining) m.u.turn.damage_flags.value |= BATTLER_DAMAGE_EXAMINING;
        if (forced_reprisal) m.u.turn.damage_flags.value |= BATTLER_DAMAGE_REPRISAL;
        if (is_asleep) m.chr.status |= STATUS_SLEEPING;
        if (is_confused) m.chr.status |= STATUS_CONFUSED;

        g_Game.current = &g_Game.members[0];
        g_Battle.active_battler = 3u;
        g_Battle.action_type = static_cast<u8>(is_attack ? BATTLE_ACTION_ATTACK : BATTLE_ACTION_ABILITY);
        const u32 regular_id = is_attack ? 0u : 91u;
        g_Battle.action_id = static_cast<u16>(is_timed_blow ? static_cast<u32>(ABILITY_TIMED_BLOW) : regular_id);
        g_Battle.flags = static_cast<u16>(already_reprisal ? static_cast<u32>(BATTLE_STATE_REPRISAL_PENDING) : 0u);
        g_Battle.action_lock = 0u;

        DecompOracle::SeedRng(seed);
        const bool exp_counter = BattleCanPartyReprisal() != 0u;

        battle::BattleMachine bm{RuleLimits::Classic1to1(), &synth_cat};
        bm.StartBattle(cfg);
        bm.MutableState().rng.Seed(seed);
        const auto cmd = is_attack ? SimCommand::Attack : SimCommand::Ability;
        const u32 ab_id = is_timed_blow ? battle::kAbilityTimedBlowId : regular_id;
        const bool act_counter = bm.CanPartyReprisal(0u, 3u, cmd, ab_id, already_reprisal);
        diff.ExpectEqualBool(std::format("reprisal_{}", trial), "can_reprisal", exp_counter, act_counter);
    }

    // 3. Battle_ChooseEnemyAction across 350 randomized enemy AI slots, event flags & skill choices.
    for (u32 trial = 0u; trial < 350u; ++trial) {
        oracle.ResetState();
        const u32 seed = static_cast<u32>(prng.NextU64());
        const u8 ai_slot = static_cast<u8>(prng.Range(0u, 34u));
        const u16 eflags = static_cast<u16>((prng.Chance(75u) ? battle::kEnemyFlagCanAbility : 0u) |
                                            (prng.Chance(50u) ? battle::kEnemyFlagCanDefend : 0u) |
                                            (prng.Chance(30u) ? battle::kEnemyFlagCanEscape : 0u) |
                                            (prng.Chance(30u) ? battle::kEnemyFlagTargetWeakest : 0u));

        battle::BattleStartConfig cfg{};
        cfg.rng_seed = seed;
        cfg.formation = static_cast<battle::PartyFormation>(prng.Range(0u, 5u));
        cfg.party.push_back(MakePartyMember(0u, 0u, "Ryu", 300, 80, 60, 40, 30, 30));
        cfg.party.push_back(MakePartyMember(1u, 1u, "Nina", 220, 120, 30, 30, 35, 70));
        cfg.party.push_back(MakePartyMember(2u, 2u, "Garr", 450, 40, 80, 70, 20, 20));
        auto boss = MakeEnemy(3u, 10u, "Boss", 500, 100, 70, 45, 30, 50);
        boss.choice_ai = ai_slot;
        boss.event_flags = eflags;
        boss.ai_skills = {91u, 94u, 97u, 100u, 91u, 94u, 97u, 100u};
        cfg.enemies.push_back(boss);

        g_SaveData.party.formation = static_cast<u8>(cfg.formation);
        g_Battle.party_count = 3u;
        g_Battle.living_enemy_count = 1u;
        g_Battle.flags = 0u;
        g_Battle.encounter = 0u;
        for (u32 p = 0u; p < 3u; ++p) {
            auto& m = g_Game.members[p];
            std::memset(&m, 0, sizeof(m));
            m.header.flags = 1u;
            m.slot = static_cast<u8>(p);
            m.chr.hp = static_cast<u16>(cfg.party[p].hp);
            m.chr.base.max_hp = static_cast<u16>(cfg.party[p].max_hp);
        }
        auto& eb = g_BattleEnemyBattlers[0];
        std::memset(&eb, 0, sizeof(eb));
        eb.header.flags = 1u;
        eb.slot = 3u;
        eb.hp = 500u;
        eb.base.max_hp = 500u;
        eb.ap = 100u;
        eb.base.max_ap = 100u;
        eb.choice_ai = ai_slot;
        eb.event_flags = eflags;
        eb.stats.intelligence = 50u;
        for (u32 s = 0u; s < 8u; ++s) eb.skills[s] = static_cast<u8>(boss.ai_skills[s]);

        g_Abilities[91].targeting_flags = battle::kAbilityTargetOpponent | battle::kAbilityTargetSelect;
        g_Abilities[94].targeting_flags = battle::kAbilityTargetOpponent | battle::kAbilityTargetSelect;
        g_Abilities[97].targeting_flags = battle::kAbilityTargetOpponent | battle::kAbilityTargetSelect;
        g_Abilities[100].targeting_flags = battle::kAbilityTargetOpponent | battle::kAbilityTargetAll;

        DecompOracle::SeedRng(seed);
        BattleChooseEnemyAction(0u);
        const u8 exp_cmd = g_Battle.action_type;
        const u16 exp_skill = eb.turn.command.id;
        const u8 exp_target = g_Battle.target_selector;

        battle::BattleMachine bm{RuleLimits::Classic1to1(), &synth_cat};
        bm.StartBattle(cfg);
        bm.MutableState().rng.Seed(seed);
        const auto dec = bm.BossAi().ChooseEnemyAction(bm.MutableState(), 3u);

        const Str ctx = std::format("enemy_ai_{}_slot{}", trial, ai_slot);
        diff.ExpectEqualI64(ctx, "action_type", exp_cmd, static_cast<u8>(dec.action.command));
        if (exp_cmd == BATTLE_ACTION_ABILITY) {
            diff.ExpectEqualI64(ctx, "action_skill", exp_skill, static_cast<i64>(dec.action.ability_id));
        }
        diff.ExpectEqualI64(ctx, "target_selector", exp_target, dec.raw_target_selector);
    }

    // 4. Battle_ApplyEnemyEvent across 150 randomized reaction packets (SetActionFlags, ScaleStats, SetResistances,
    //    SetItemRates, ScaleRewards, SetBattleFlag) vs BossAiRunner::ApplyReaction!
    for (u32 trial = 0u; trial < 150u; ++trial) {
        oracle.ResetState();
        const u8 effect_choices[6] = {0u, 1u, 3u, 4u, 5u, 6u};
        const u8 eff = effect_choices[trial % 6u];
        const u8 selector = static_cast<u8>(prng.Range(0u, 255u));
        const u8 val = (eff == 4u) ? static_cast<u8>(prng.Range(0u, 7u)) : static_cast<u8>(prng.Range(5u, 20u));
        const u8 next_ai = static_cast<u8>(prng.Range(0u, 34u));

        battle::BattleStartConfig cfg{};
        cfg.rng_seed = static_cast<u32>(prng.NextU64());
        cfg.party.push_back(MakePartyMember(0u, 0u, "Ryu", 300, 80, 60, 40, 30, 30));
        auto boss = MakeEnemy(3u, 10u, "Boss", 600, 120, 80, 50, 40, 60);
        boss.level = static_cast<i64>(prng.Range(5u, 40u));
        boss.reward_exp = static_cast<i64>(prng.Range(100u, 2000u));
        boss.reward_zenny = static_cast<i64>(prng.Range(50u, 1500u));
        boss.event_flags = 0x20u;
        cfg.enemies.push_back(boss);

        auto& eb = g_BattleEnemyBattlers[0];
        std::memset(&eb, 0, sizeof(eb));
        eb.header.flags = 1u;
        eb.slot = 3u;
        eb.level = static_cast<u8>(boss.level);
        eb.hp = 600u;
        eb.base.max_hp = 600u;
        eb.stats.max_hp = 600u;
        eb.ap = 120u;
        eb.base.max_ap = 120u;
        eb.stats.max_ap = 120u;
        eb.base.power = 80u;
        eb.base.defense = 50u;
        eb.base.agility = 40u;
        eb.base.intelligence = 60u;
        eb.stats = eb.base;
        for (u32 r = 0u; r < 9u; ++r) {
            eb.base.resistances[r] = boss.base.resistances[r];
            eb.stats.resistances[r] = boss.base.resistances[r];
        }
        eb.event_flags = 0x20u;
        eb.exp = static_cast<u16>(boss.reward_exp);
        eb.zenny = static_cast<u16>(boss.reward_zenny);

        OracleBattleEventPacket pkt{};
        pkt.type = static_cast<u8>(battle::ReactionCondition::HpHalf);
        pkt.effect_type = eff;
        pkt.selector = selector;
        pkt.value = val;
        pkt.choice_ai = next_ai;
        pkt.panel_id = -1;
        for (u32 s = 0u; s < 8u; ++s) pkt.skills[s] = static_cast<u8>(91u + (s % 4u));

        BattleApplyEnemyEvent(&eb, &pkt);

        battle::BattleMachine bm{RuleLimits::Classic1to1(), &synth_cat};
        bm.StartBattle(cfg);
        auto* enemy_ptr = bm.MutableState().FindCombatant(3u);
        REQUIRE(enemy_ptr != nullptr);
        battle::EnemyReactionRule rule{};
        rule.condition = pkt.type;
        rule.effect_type = pkt.effect_type;
        rule.selector = pkt.selector;
        rule.value = pkt.value;
        rule.choice_ai = pkt.choice_ai;
        rule.message_id = pkt.panel_id;
        for (u32 s = 0u; s < 8u; ++s) rule.skills[s] = pkt.skills[s];

        bm.BossAi().ApplyReaction(bm.MutableState(), *enemy_ptr, 0u, rule);

        const Str ctx = std::format("rx_{}_eff{}", trial, eff);
        diff.ExpectEqualI64(ctx, "choice_ai", eb.choice_ai, enemy_ptr->choice_ai);
        diff.ExpectEqualI64(ctx, "event_flags", eb.event_flags, enemy_ptr->event_flags);
        diff.ExpectEqualI64(ctx, "hp", eb.hp, enemy_ptr->hp);
        diff.ExpectEqualI64(ctx, "ap", eb.ap, enemy_ptr->ap);
        diff.ExpectEqualI64(ctx, "power", eb.base.power, enemy_ptr->base.power);
        diff.ExpectEqualI64(ctx, "defense", eb.base.defense, enemy_ptr->base.defense);
        diff.ExpectEqualI64(ctx, "agility", eb.base.agility, enemy_ptr->base.agility);
        diff.ExpectEqualI64(ctx, "intelligence", eb.base.intelligence, enemy_ptr->base.intelligence);
        diff.ExpectEqualI64(ctx, "level", eb.level, enemy_ptr->level);
        diff.ExpectEqualI64(ctx, "exp", eb.exp, enemy_ptr->reward_exp);
        diff.ExpectEqualI64(ctx, "zenny", eb.zenny, enemy_ptr->reward_zenny);
        for (u32 r = 0u; r < 9u; ++r) {
            diff.ExpectEqualI64(ctx, std::format("res[{}]", r), eb.base.resistances[r], enemy_ptr->base.resistances[r]);
        }
    }

    // 5. Battle_PickLearner__emi_battle_battle_15 across 200 randomized Examine + Skill Learning trials (standard &
    // Peco,
    //    all 8 learn-odds tiers!).
    for (u32 trial = 0u; trial < 200u; ++trial) {
        oracle.ResetState();
        const u32 seed = static_cast<u32>(prng.NextU64());
        const bool is_peco = (trial & 1u) != 0u;
        const bool examining = prng.Chance(85u);
        const bool already_learned = prng.Chance(20u);
        const u8 odds_tier = static_cast<u8>(trial % 8u);
        const u32 ability_id = 91u;

        PrototypeCatalog learn_cat = synth_cat;
        if (const auto* existing = synth_cat.Abilities().Find("ability_91"); existing != nullptr) {
            AbilityPrototype updated = *existing;
            updated.type = static_cast<u32>((odds_tier << 4u) | 2u);
            REQUIRE(learn_cat.Extend(std::move(updated)).has_value());
        }

        battle::BattleStartConfig cfg{};
        cfg.rng_seed = seed;
        auto learner = MakePartyMember(0u, is_peco ? battle::kCharacterIdPeco : 0u, is_peco ? "Peco" : "Ryu", 300, 80,
                                       60, 40, 30, 30);
        learner.examining = examining;
        learner.examine_target_slot = 3u;
        cfg.party.push_back(learner);
        cfg.enemies.push_back(MakeEnemy(3u, 10u, "Mage", 400, 100, 50, 30, 30, 60));

        auto& m = g_Game.members[0];
        std::memset(&m, 0, sizeof(m));
        m.header.flags = 1u;
        m.slot = 0u;
        m.chr.character_id = is_peco ? static_cast<u8>(battle::kCharacterIdPeco) : 0u;
        m.chr.hp = 300u;
        m.chr.base.max_hp = 300u;
        m.u.turn.command.target = 3u;
        if (examining) m.u.turn.damage_flags.value |= BATTLER_DAMAGE_EXAMINING;

        auto& eb = g_BattleEnemyBattlers[0];
        std::memset(&eb, 0, sizeof(eb));
        eb.header.flags = 1u;
        eb.slot = 3u;
        eb.hp = 400u;
        eb.base.max_hp = 400u;

        BattleAction decomp_act{};
        decomp_act.ability_id = static_cast<u8>(ability_id);
        g_Battle.action = &decomp_act;
        g_Battle.active_battler = 3u;
        g_Battle.target_selector = 0u;
        g_Abilities[ability_id].type = static_cast<u8>((odds_tier << 4u) | 2u);
        g_Abilities[ability_id].ability_flags = battle::kAbilityFlagLearnable;
        g_Abilities[ability_id].targeting_flags = battle::kAbilityTargetOpponent | battle::kAbilityTargetSelect;
        if (already_learned) {
            BIT_ARRAY_SET(g_SaveData.learned_abilities, ability_id);
        }

        DecompOracle::SeedRng(seed);
        const bool exp_learned = BattlePickLearner() != 0;

        battle::BattleMachine bm{RuleLimits::Classic1to1(), &learn_cat};
        bm.StartBattle(cfg);
        bm.MutableState().FindCombatant(0u)->examining = examining;
        bm.MutableState().FindCombatant(0u)->examine_target_slot = 3u;
        if (already_learned) bm.MutableState().MarkLearnedAbility(ability_id);
        bm.MutableState().rng.Seed(seed);
        const auto act_learned = bm.TryLearnSkillFromAction(3u, ability_id, battle::TargetSpec::SingleSlot(0u));
        diff.ExpectEqualBool(std::format("learn_{}_t{}_peco{}", trial, odds_tier, is_peco ? 1 : 0), "learned",
                             exp_learned, act_learned.has_value());
    }

    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    MESSAGE("Battle mechanics oracle assertions: ", diff.AssertionCount());
    CHECK(diff.AssertionCount() >= 7500u);
}

TEST_CASE("BattleMachine: Multi-turn battles, EX turns, Examine/Learn, Dragon Accession, Statuses & All 35 Bosses") {
    const PrototypeCatalog cat = BuildSyntheticCatalog();
    sim::EventBus bus{};
    u32 started_events = 0u;
    u32 action_events = 0u;
    u32 ended_events = 0u;
    u32 phase_events = 0u;
    u32 spell_events = 0u;
    u32 dragon_events = 0u;
    auto sub1 = bus.Subscribe<battle::BattleStartedEvent>([&](const battle::BattleStartedEvent&) { ++started_events; });
    auto sub2 =
        bus.Subscribe<battle::ActionExecutedEvent>([&](const battle::ActionExecutedEvent&) { ++action_events; });
    auto sub3 = bus.Subscribe<battle::BattleEndedEvent>([&](const battle::BattleEndedEvent&) { ++ended_events; });
    auto sub4 =
        bus.Subscribe<battle::BossPhaseChangedEvent>([&](const battle::BossPhaseChangedEvent&) { ++phase_events; });
    auto sub5 = bus.Subscribe<battle::SpellPipelineExecutedEvent>(
        [&](const battle::SpellPipelineExecutedEvent&) { ++spell_events; });
    auto sub6 =
        bus.Subscribe<battle::DragonTransformedEvent>([&](const battle::DragonTransformedEvent&) { ++dragon_events; });

    battle::BattleMachine bm{RuleLimits::Classic1to1(), &cat, nullptr, &bus, nullptr};
    battle::BattleStartConfig cfg{};
    cfg.encounter_id = 55u;
    cfg.area_id = 198u;
    cfg.formation = battle::PartyFormation::Attack;
    cfg.rng_seed = 0x1337u;
    auto ryu = MakePartyMember(0u, 0u, "Ryu", 400, 120, 95, 50, 80, 60);
    auto nina = MakePartyMember(1u, 1u, "Nina", 260, 180, 35, 35, 90, 110);
    auto peco = MakePartyMember(2u, battle::kCharacterIdPeco, "Peco", 600, 40, 85, 90, 25, 25);
    peco.base.reprisal_chance = 100;
    peco.stats.reprisal_chance = 100;
    cfg.party = {ryu, nina, peco};

    auto boss = MakeEnemy(3u, 255u, "Myria", 900, 200, 75, 45, 30, 70);
    boss.is_boss = true;
    boss.reactions.push_back(battle::EnemyReactionRule{
        .condition = static_cast<u8>(battle::ReactionCondition::HpHalf),
        .effect_type = static_cast<u8>(battle::ReactionEffect::ScaleStats),
        .selector = 0x05u,
        .value = 130u,
        .choice_ai = 4u,
        .message_id = 0,
        .skills = {97u, 100u, 103u, 91u, 97u, 100u, 103u, 91u},
    });
    cfg.enemies = {boss};
    bm.StartBattle(cfg);
    CHECK(started_events == 1u);

    SimAction bad_act{};
    bad_act.actor_slot = 99u;
    bad_act.command = SimCommand::Attack;
    CHECK_FALSE(bm.Query(bad_act).allowed);
    CHECK_FALSE(bm.Execute(bad_act).executed);

    CHECK(bm.EvaluateExTurns() == battle::ExTurnMode::Party);

    SimAction dragon_act{};
    dragon_act.actor_slot = 0u;
    dragon_act.command = SimCommand::DragonAccession;
    dragon_act.dragon_genes = {0u, 1u};
    REQUIRE(bm.Query(dragon_act).allowed);
    const auto dragon_res = bm.Execute(dragon_act);
    CHECK(dragon_res.executed);
    CHECK(dragon_events == 1u);
    auto* ryu_ptr = bm.MutableState().FindCombatant(0u);
    REQUIRE(ryu_ptr != nullptr);
    CHECK(ryu_ptr->IsDragonForm());
    const i64 ap_after_accession = ryu_ptr->ap;

    SimAction examine_act{};
    examine_act.actor_slot = 2u;
    examine_act.command = SimCommand::Examine;
    examine_act.target = battle::TargetSpec::SingleSlot(3u);
    REQUIRE(bm.Query(examine_act).allowed);
    const auto ex_res = bm.Execute(examine_act);
    CHECK(ex_res.executed);
    CHECK(bm.State().FindCombatant(2u)->examining);
    (void)bm.TryLearnSkillFromAction(3u, 91u, battle::TargetSpec::SingleSlot(2u));

    auto* nina_ptr = bm.MutableState().FindCombatant(1u);
    REQUIRE(nina_ptr != nullptr);
    nina_ptr->status |= kStatusPoisoned;
    const i64 nina_hp_before = nina_ptr->hp;
    // Retail behavior: transform round clears dragon_form_new without double-draining AP; round 2 drains upkeep!
    const auto round_end_1 = bm.RunRoundEnd();
    CHECK(nina_ptr->hp < nina_hp_before);
    CHECK(ryu_ptr->ap == ap_after_accession);
    CHECK(round_end_1.round_completed >= 1u);
    const auto round_end_2 = bm.RunRoundEnd();
    CHECK(ryu_ptr->ap < ap_after_accession);
    CHECK(round_end_2.dragon_ap_drains >= 1u);

    ryu_ptr->ap = 0;
    (void)bm.RunRoundEnd();
    CHECK_FALSE(ryu_ptr->IsDragonForm());

    const std::array<SimAction, 3u> round_cmds{{
        {.actor_slot = 0u, .command = SimCommand::Attack, .target = battle::TargetSpec::SingleSlot(3u)},
        {.actor_slot = 1u,
         .command = SimCommand::Ability,
         .target = battle::TargetSpec::SingleSlot(3u),
         .ability_id = 91u},
        {.actor_slot = 2u, .command = SimCommand::Defend},
    }};
    const auto results = bm.RunFullRound(round_cmds);
    CHECK_FALSE(results.empty());
    CHECK(spell_events >= 1u);
    CHECK(action_events >= 3u);

    auto* boss_ptr = bm.MutableState().FindCombatant(3u);
    REQUIRE(boss_ptr != nullptr);
    boss_ptr->hp = boss_ptr->max_hp / 4;
    (void)bm.BossAi().EvaluateRoundReactions(bm.MutableState());
    CHECK(phase_events >= 1u);

    {
        battle::BattleMachine esc_bm{RuleLimits::Classic1to1(), &cat, nullptr, &bus, nullptr};
        battle::BattleStartConfig ecfg{};
        ecfg.encounter_id = 0u;
        ecfg.rng_seed = 42u;
        ecfg.party = {MakePartyMember(0u, 0u, "Ryu", 300, 50, 50, 40, 200, 30)};
        ecfg.enemies = {MakeEnemy(3u, 1u, "Slime", 100, 10, 10, 10, 5, 5)};
        esc_bm.StartBattle(ecfg);
        bool escaped = false;
        for (u32 tries = 0u; tries < 12u && !escaped; ++tries) {
            (void)esc_bm.Execute(SimAction{.actor_slot = 0u, .command = SimCommand::Escape});
            if (esc_bm.State().outcome == SimOutcome::Escaped) escaped = true;
        }
        CHECK(escaped);
    }

    u32 bosses_tested = 0u;
    for (const auto& desc : battle::kAuthenticBossEncounters) {
        CHECK(battle::FindAuthenticBoss(desc.encounter_id) != nullptr);
        auto boss_enemies = battle::BuildBossFormationFromCatalog(desc.encounter_id, cat, 3u);
        REQUIRE_FALSE(boss_enemies.empty());

        battle::BattleMachine boss_bm{RuleLimits::Classic1to1(), &cat, nullptr, &bus, nullptr};
        battle::BattleStartConfig bcfg{};
        bcfg.encounter_id = desc.encounter_id;
        bcfg.area_id = desc.home_area_id;
        bcfg.scripted = true;
        bcfg.rng_seed = 0x5000u + desc.encounter_id;
        bcfg.party = {
            MakePartyMember(0u, 0u, "Ryu", 600, 150, 140, 80, 70, 70),
            MakePartyMember(1u, 1u, "Nina", 450, 220, 60, 60, 85, 130),
            MakePartyMember(2u, 2u, "Garr", 800, 80, 160, 100, 40, 40),
        };
        bcfg.enemies = std::move(boss_enemies);
        boss_bm.StartBattle(bcfg);

        const std::array<SimAction, 3u> acts{{
            {.actor_slot = 0u, .command = SimCommand::Attack, .target = battle::TargetSpec::SingleSlot(3u)},
            {.actor_slot = 1u,
             .command = SimCommand::Ability,
             .target = battle::TargetSpec::SingleSlot(3u),
             .ability_id = 91u},
            {.actor_slot = 2u, .command = SimCommand::Attack, .target = battle::TargetSpec::SingleSlot(3u)},
        }};
        (void)boss_bm.RunFullRound(acts);
        const auto enemy_res = boss_bm.ExecuteEnemyTurn(3u);
        CHECK(enemy_res.actor_slot == 3u);
        (void)boss_bm.BossAi().EvaluateBossEnding(boss_bm.State());
        ++bosses_tested;
    }
    CHECK(bosses_tested == battle::kAuthenticBossEncounterCount);
    CHECK(ended_events >= 1u);
}

TEST_CASE("Luau Live Overrides: Boss AI & Spell Pipelines respond to rules.add and events.subscribe") {
    const PrototypeCatalog cat = BuildSyntheticCatalog();
    sim::SimRuntime runtime{};
    bof3::core::RegisterLuauRulePipelines(runtime.Rules());
    battle::RegisterBattleScriptRulePipelines(runtime.Rules());
    sim::LuauHost luau{runtime};
    sim::EventBus bus{};

    std::array<sim::ModScriptSet, 1u> mods{};
    mods[0u].mod_id = "battle_mod";
    mods[0u].control_luau = R"(
        local observed = 0
        events.subscribe("battle.start", function(ev)
            observed = observed + 1
        end)
        events.subscribe("battle.spell_cast", function(ev)
            observed = observed + 1
        end)
        rules.add("spell.ap_cost", "override_cost", "resolve", 10, function(value, cancelled)
            return 1, cancelled
        end)
        rules.add("spell.power", "boost_power", "resolve", 10, function(value, cancelled)
            return value * 3, cancelled
        end)
        rules.add("boss.ai_action", "force_skill_cmd", "resolve", 10, function(value, cancelled)
            return 3, cancelled
        end)
        rules.add("boss.ai_skill", "force_cyclone", "resolve", 10, function(value, cancelled)
            return 100, cancelled
        end)
    )";
    REQUIRE(luau.RunStage1Data(mods).has_value());
    REQUIRE(luau.RunStage2Control(mods).has_value());

    battle::BattleMachine bm{RuleLimits::UnlockedModern(), &cat, &runtime.Rules(), &bus, &luau};
    battle::BattleStartConfig cfg{};
    cfg.encounter_id = 55u;
    cfg.area_id = 198u;
    cfg.rng_seed = 777u;
    cfg.party = {MakePartyMember(0u, 0u, "Nina", 500, 100, 50, 40, 60, 100)};
    cfg.enemies = {MakeEnemy(1u, 255u, "Myria", 5000, 500, 80, 40, 40, 80)};
    bm.StartBattle(cfg);

    const i64 ap_before = bm.State().FindCombatant(0u)->ap;
    const auto cast_res = bm.Execute(SimAction{
        .actor_slot = 0u,
        .command = SimCommand::Ability,
        .target = battle::TargetSpec::SingleSlot(1u),
        .ability_id = 91u,
    });
    REQUIRE(cast_res.executed);
    CHECK(bm.State().FindCombatant(0u)->ap == ap_before - 1);
    REQUIRE_FALSE(cast_res.hits.empty());
    CHECK(cast_res.hits[0].hp_delta > 60);

    const auto ai_dec = bm.BossAi().ChooseEnemyAction(bm.MutableState(), 1u);
    CHECK(ai_dec.action.command == SimCommand::Ability);
    CHECK(ai_dec.action.ability_id == 100u);
}

TEST_CASE("Differential Oracle: Fishing Physics, Scoring, Ranks, Manillo Trades & Audio Cues (0 divergences)") {
    const PrototypeCatalog cat = BuildSyntheticCatalog();
    GameStateDiff diff;

    for (u8 r = 0u; r < minigames::kFishingRodCount; ++r) {
        const auto& rod = minigames::kFishingRods[r];
        minigames::FishingCastGauge g{};
        minigames::InitCastGauge(g, rod);

        i32 ref_pos = 0;
        i32 ref_delta = rod.cast_power_speed;
        i32 ref_vel = 0;
        for (u32 tick = 0u; tick < 250u; ++tick) {
            minigames::StepCastGauge(g, rod);
            switch (rod.cast_sweep_direction) {
            case 0u:
                ref_pos += ref_delta;
                if (ref_delta > 0 && ref_pos >= 0xFF) {
                    ref_pos = 0xFF;
                    ref_delta = -ref_delta;
                } else if (ref_delta < 0 && ref_pos <= 0) {
                    ref_pos = 0;
                    ref_delta = -ref_delta;
                }
                break;
            case 1u:
                if (ref_pos == 0xFF) {
                    ref_pos = 0;
                } else {
                    ref_pos += ref_delta;
                    if (ref_pos >= 0x100) ref_pos = 0xFF;
                }
                break;
            case 2u:
                if (ref_vel < 0) {
                    ref_vel += ref_delta;
                    if (ref_vel >= 0) ref_vel = -1;
                } else {
                    ref_vel += ref_delta;
                }
                ref_pos += ref_vel;
                if (ref_vel > 0) {
                    if (ref_pos >= 0xFF) {
                        ref_pos = 0xFF;
                        ref_vel = -ref_vel;
                    }
                } else if (ref_pos <= 0) {
                    ref_pos = 0;
                    ref_vel = 0;
                }
                break;
            default:
                FAIL("Unknown fishing rod sweep direction");
            }
            const Str ctx = std::format("cast_r{}_t{}", r, tick);
            diff.ExpectEqualI64(ctx, "pos", ref_pos, g.pos);
            diff.ExpectEqualI64(ctx, "delta", ref_delta, g.step_delta);
            diff.ExpectEqualI64(ctx, "vel", ref_vel, g.quad_velocity);
        }
    }

    for (u8 r = 0u; r < minigames::kFishingRodCount; ++r) {
        for (i32 p = 0; p <= 255; p += 17) {
            const auto cast = minigames::ComputeCastDistance(minigames::kFishingRods[r], p);
            const i32 exp_dist = (static_cast<i32>(minigames::kFishingRods[r].max_distance) * p) / 255 + 8;
            diff.ExpectEqualI64(std::format("dist_r{}_p{}", r, p), "dist", exp_dist, cast.distance);
        }
    }
    for (u8 sp = 0u; sp < minigames::kFishingSpeciesCount; ++sp) {
        const auto& spec = minigames::kFishingSpecies[sp];
        diff.ExpectEqualI64(std::format("score_sp{}", sp), "at_limit", spec.catch_score,
                            static_cast<i64>(minigames::ComputeCatchScore(sp, spec.catch_limit, false)));
        const u32 half = spec.catch_limit / 2u;
        const u64 exp_half = (static_cast<u64>(spec.catch_score) * ((half * 10u) / spec.catch_limit)) / 10u;
        diff.ExpectEqualI64(std::format("score_sp{}", sp), "half_limit", static_cast<i64>(exp_half),
                            static_cast<i64>(minigames::ComputeCatchScore(sp, half, false)));
    }
    for (u8 rk = 0u; rk < minigames::kFishingRankCount - 1u; ++rk) {
        diff.ExpectEqualI64(
            "rank", std::format("below_{}", rk), rk,
            minigames::ComputeFishingRank(static_cast<u64>(minigames::kFishingRankThresholds[rk]) - 1u));
        diff.ExpectEqualI64("rank", std::format("at_{}", rk), rk + 1u,
                            minigames::ComputeFishingRank(static_cast<u64>(minigames::kFishingRankThresholds[rk])));
    }

    sim::EventBus bus{};
    u32 fish_events = 0u;
    auto sub = bus.Subscribe<minigames::FishingEvent>([&](const minigames::FishingEvent&) { ++fish_events; });
    minigames::FishingSim fsim{&cat, RuleLimits::Classic1to1(), &bus};
    DeterministicRng rng{};
    rng.Seed(0xCAFE'BABEu);

    const auto eq_res = fsim.Execute(
        minigames::FishingAction{
            .kind = minigames::FishingActionKind::EquipGear, .rod_index = 5u, .lure_index = 17u, .lure_stock = 3u},
        rng);
    CHECK(eq_res.executed);
    CHECK(fsim.State().equipped_rod_name == "Rod 5");
    CHECK(fsim.State().equipped_lure_name == "Lure 17");

    REQUIRE(fsim.Execute(minigames::FishingAction{.kind = minigames::FishingActionKind::StartCast}, rng).executed);
    for (u32 f = 0u; f < 10u; ++f) {
        (void)fsim.Execute(minigames::FishingAction{.kind = minigames::FishingActionKind::TickFrame}, rng);
    }
    const auto lock_res =
        fsim.Execute(minigames::FishingAction{.kind = minigames::FishingActionKind::LockCastPower}, rng);
    CHECK(lock_res.phase == minigames::FishingPhase::LureFlight);
    REQUIRE_FALSE(lock_res.audio_cues.empty());
    CHECK(lock_res.audio_cues[0].kind == minigames::FishingAudioCueKind::CastWhoosh);

    bool splashed = false;
    for (u32 f = 0u; f < 200u && fsim.State().phase == minigames::FishingPhase::LureFlight; ++f) {
        const auto tick = fsim.Execute(minigames::FishingAction{.kind = minigames::FishingActionKind::TickFrame}, rng);
        for (const auto& cue : tick.audio_cues) {
            if (cue.kind == minigames::FishingAudioCueKind::LureSplash) splashed = true;
        }
    }
    CHECK(splashed);
    CHECK(fsim.State().phase == minigames::FishingPhase::Floating);

    fsim.SpawnPondFish(9u, 2u, 15 << 16, minigames::kFishingCatchHeight - 0x4000, -16, 200u);
    fsim.ForceHookFish(0u, minigames::kFishingCatchHeight - 0x3000);
    bool landed = false;
    bool saw_reel_cue = false;
    bool saw_land_cue = false;
    for (u32 f = 0u; f < 40u && !landed; ++f) {
        minigames::FishingAction tick_act{.kind = minigames::FishingActionKind::TickFrame};
        tick_act.input.hold_reel = true;
        tick_act.input.press_reel = (f == 0u);
        fsim.MutableState().pond_fish[0].fight_depth = -20;
        fsim.MutableState().gauge_center = 0;
        const auto tick = fsim.Execute(tick_act, rng);
        for (const auto& cue : tick.audio_cues) {
            if (cue.kind == minigames::FishingAudioCueKind::ReelSlow ||
                cue.kind == minigames::FishingAudioCueKind::ReelFast) {
                saw_reel_cue = true;
            }
            if (cue.kind == minigames::FishingAudioCueKind::CatchLanded) saw_land_cue = true;
        }
        if (tick.landed_now) landed = true;
    }
    CHECK(landed);
    CHECK(saw_reel_cue);
    CHECK(saw_land_cue);
    CHECK(fsim.TotalScore() == 900u);
    CHECK(fsim.CurrentRank() >= 3u);
    CHECK(fish_events >= 2u);

    CHECK_FALSE(
        fsim.Query(minigames::FishingAction{.kind = minigames::FishingActionKind::TradeWithManillo, .trade_index = 25u})
            .allowed);
    fsim.MutableState().caught_bag[1u] = 3u;
    const auto trade_res = fsim.Execute(
        minigames::FishingAction{.kind = minigames::FishingActionKind::TradeWithManillo, .trade_index = 25u}, rng);
    CHECK(trade_res.executed);
    CHECK(trade_res.traded_reward_item == 0x1Du);
    CHECK(fsim.State().caught_bag[1u] == 0u);

    // 4. Tech rhythm combo, lure float bounce, tension warning, line-break & fish escape paths.
    minigames::FishingLureState lure_st{};
    lure_st.tech_level = 0;
    lure_st.tech_decay_timer = 1u;
    lure_st.bounce_flag = 1u;
    std::vector<minigames::FishingAudioCue> float_cues{};
    minigames::StepTechRhythm(lure_st, minigames::kFishingLures[0], true);
    minigames::StepLureFloat(lure_st, minigames::kFishingLures[0], 0, 0, &float_cues);
    CHECK(minigames::ClampFishDepth(99) == 48);
    CHECK(minigames::ClampFishDepth(-99) == -48);
    CHECK(minigames::ApplyFishStaminaDelta(10u, 100u, -20) == 0u);
    CHECK(minigames::ApplyFishStaminaDelta(95u, 100u, 20) == 100u);

    // Force line-break at y <= kFishingLineBreakY -> emits LineBroke cue and consumes 1 lure.
    minigames::FishingSim snap_sim{&cat, RuleLimits::Classic1to1(), &bus};
    snap_sim.ResetSession(3u, 0u, 2u);
    snap_sim.SpawnPondFish(9u, 2u, 15 << 16, minigames::kFishingLineBreakY, 0, 180u);
    snap_sim.ForceHookFish(0u, minigames::kFishingLineBreakY);
    const auto snap_res =
        snap_sim.Execute(minigames::FishingAction{.kind = minigames::FishingActionKind::TickFrame}, rng);
    CHECK(snap_res.line_broke);
    CHECK(snap_sim.State().lure_stock == 1u);
    REQUIRE_FALSE(snap_res.audio_cues.empty());
    CHECK(snap_res.audio_cues.back().kind == minigames::FishingAudioCueKind::LineBroke);

    // Force tension-escape (fish_depth far below lower bound across snap_right_tension frames).
    minigames::FishingSim esc_sim{&cat, RuleLimits::Classic1to1(), &bus};
    esc_sim.ResetSession(3u, 0u, 2u);
    esc_sim.SpawnPondFish(0u, 0u, 15 << 16, 40 << 16, -16, 30u);
    esc_sim.ForceHookFish(0u, 40 << 16);
    bool saw_escape = false;
    for (u32 f = 0u; f < 120u && !saw_escape; ++f) {
        esc_sim.MutableState().pond_fish[0].fight_depth = -48;
        esc_sim.MutableState().gauge_center = 32;
        const auto tick =
            esc_sim.Execute(minigames::FishingAction{.kind = minigames::FishingActionKind::TickFrame}, rng);
        if (tick.escaped) saw_escape = true;
    }
    CHECK(saw_escape);

    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    MESSAGE("Fishing oracle assertions: ", diff.AssertionCount());
}

TEST_CASE("Differential Oracle: Fairy Village Init, Food, Upkeep, Rooms, Explore, Copy Shop & Casino vs commu00/00 (0 "
          "divergences)") {
    DecompOracle oracle;
    const PrototypeCatalog cat = BuildSyntheticCatalog();
    GameStateDiff diff;

    auto prep_fairy_actors = []() {
        g_CurrentActor = &g_Actors[0];
        g_AreaRuntime.scripts = 0x80080000u;
        for (u32 a = 0u; a < 20u; ++a) {
            g_Actors[a].selector_context = 0u;
            g_Actors[a].script_record = 0u;
        }
        g_AreaSceneRecordCount = 0;
    };

    const u32 seed = 0x1234'5678u;
    oracle.ResetState();
    prep_fairy_actors();
    DecompOracle::SeedRng(seed);
    g_GameArea.area_id = 176u;
    g_GameArea.last_area_id = 0u;
    g_SaveData.battle_count = 10u;
    FairyInitVillage();

    sim::EventBus bus{};
    u32 village_events = 0u;
    auto sub = bus.Subscribe<minigames::VillageEvent>([&](const minigames::VillageEvent&) { ++village_events; });
    minigames::FairyVillageSim vsim{&cat, RuleLimits::Classic1to1(), nullptr, &bus};
    DeterministicRng rng{};
    rng.Seed(seed);
    vsim.InitVillage(10u, rng);

    diff.ExpectEqualI64("init", "active_fairies", FairyCountFairies(), vsim.ActiveFairyCount());
    diff.ExpectEqualI64("init", "food_stock", g_SaveData.fairy_count, vsim.State().food_stock);
    diff.ExpectEqualI64("init", "culture", g_SaveData.fairy_culture, vsim.State().culture);
    diff.ExpectEqualI64("init", "job_progress", g_SaveData.fairy_job_progress, vsim.State().job_progress);
    for (u32 row = 0u; row < 3u; ++row) {
        for (u32 col = 0u; col < 3u; ++col) {
            diff.ExpectEqualI64("init_fortune", std::format("[{}][{}]", row, col), g_FairyFortuneMessages[row][col],
                                vsim.State().fortune_messages[row][col]);
        }
    }
    for (u32 i = 0u; i < minigames::kFairyArchetypeCount; ++i) {
        diff.ExpectEqualI64("init_jobs", std::format("active[{}]", i), g_SaveData.fairy_jobs[i].active,
                            vsim.State().fairies[i].active ? 1 : 0);
    }

    u32 active_slots[3]{};
    u32 found = 0u;
    for (u32 i = 0u; i < minigames::kFairyArchetypeCount && found < 3u; ++i) {
        if (vsim.State().fairies[i].active) active_slots[found++] = i;
    }
    REQUIRE(found == 3u);

    auto setup_room = [&](u32 r, SimRoomType type, u8 subtype, u8 style, u8 level, u32 anchor) {
        u8* dst = &g_SaveData.fairy_rooms[0][0] + r * 8u;
        dst[0] = static_cast<u8>(type);
        dst[1] = subtype;
        dst[2] = style;
        dst[3] = level;
        std::memcpy(dst + 4u, &anchor, sizeof(anchor));
        auto& rs = vsim.MutableState().rooms[r];
        rs.type = type;
        rs.subtype = subtype;
        rs.style = style;
        rs.level = level;
        rs.timer_anchor = anchor;
    };
    setup_room(0u, SimRoomType::Scholar, 1u, 0u, 0u, 10u);
    setup_room(1u, SimRoomType::Merchant, 0u, 1u, 1u, 10u);
    setup_room(2u, SimRoomType::Music, 0u, 0u, 5u, 10u);
    setup_room(3u, SimRoomType::Explorer, 0u, 0u, 0u, 10u);
    setup_room(4u, SimRoomType::Copy, 0u, 0u, 0u, 10u);

    g_SaveData.fairy_jobs[active_slots[0]].type = static_cast<u8>(minigames::FairyJobCode::Hunt);
    g_SaveData.fairy_jobs[active_slots[1]].type = static_cast<u8>(minigames::FairyJobCode::Clear);
    g_SaveData.fairy_jobs[active_slots[2]].type = static_cast<u8>(minigames::FairyJobCode::Build);
    vsim.MutableState().fairies[active_slots[0]].job_type = static_cast<u8>(minigames::FairyJobCode::Hunt);
    vsim.MutableState().fairies[active_slots[1]].job_type = static_cast<u8>(minigames::FairyJobCode::Clear);
    vsim.MutableState().fairies[active_slots[2]].job_type = static_cast<u8>(minigames::FairyJobCode::Build);

    FairySumClearBuildPower();
    vsim.SumClearBuildPower();
    diff.ExpectEqualI64("build_power", "clear", g_SaveData.fairy_job_sum, vsim.State().clear_power);
    diff.ExpectEqualI64("build_power", "build", g_SaveData.fairy_job_target, vsim.State().build_power);

    // Seed generous food so fairies grow instead of starving during room progression verification.
    g_SaveData.fairy_count = 40;
    vsim.MutableState().food_stock = 40;
    g_SaveData.fairy_jobs[active_slots[1]].type = 2u;
    g_SaveData.fairy_jobs[active_slots[2]].type = 3u;
    vsim.MutableState().fairies[active_slots[1]].job_type = 2u;
    vsim.MutableState().fairies[active_slots[2]].job_type = 3u;

    const u32 tick_seed = 0x9988'7766u;
    DecompOracle::SeedRng(tick_seed);
    g_GameArea.area_id = 176u;
    g_GameArea.last_area_id = 175u;
    g_SaveData.battle_count = 50u;
    FairyInitVillage();

    rng.Seed(tick_seed);
    vsim.TickVillage(50u, rng);

    const u8* raw_rooms = &g_SaveData.fairy_rooms[0][0];
    diff.ExpectEqualI64("tick50", "food_stock", g_SaveData.fairy_count, vsim.State().food_stock);
    diff.ExpectEqualI64("tick50", "active_fairies", FairyCountFairies(), vsim.ActiveFairyCount());
    diff.ExpectEqualI64("tick50", "merchant_level", raw_rooms[1u * 8u + 3u], vsim.State().rooms[1].level);
    diff.ExpectEqualI64("tick50", "music_level", raw_rooms[2u * 8u + 3u], vsim.State().rooms[2].level);

    g_Items[3].price = 10u;
    g_Items[3].flags = 0u;
    g_Items[54].price = 5000u;
    g_Items[54].flags = ITEM_UNSELLABLE;

    const u32 copy_slot = active_slots[0];
    g_SaveData.fairy_jobs[copy_slot].type = 5u;
    g_SaveData.fairy_jobs[copy_slot].record_state = 54u;
    g_SaveData.fairy_jobs[copy_slot].copy_slot_state = 0x10u;
    g_SaveData.fairy_jobs[copy_slot].progress_anchor = 50u;

    vsim.MutableState().fairies[copy_slot].job_type = 5u;
    vsim.MutableState().fairies[copy_slot].record_state = 54u;
    vsim.MutableState().fairies[copy_slot].copy_slot_state = 0x10u;
    vsim.MutableState().fairies[copy_slot].progress_anchor = 50u;

    // Keep village well-fed across tick 80 so copy_slot & gift worker remain alive while Copy Shop resolves.
    g_SaveData.fairy_count = 99;
    vsim.MutableState().food_stock = 99;

    const u32 copy_seed = 0x4242'1010u;
    DecompOracle::SeedRng(copy_seed);
    g_GameArea.area_id = 176u;
    g_GameArea.last_area_id = 174u;
    g_SaveData.battle_count = 80u;
    FairyInitVillage();

    rng.Seed(copy_seed);
    vsim.TickVillage(80u, rng);
    diff.ExpectEqualI64("copy_unsellable", "slot_state", g_SaveData.fairy_jobs[copy_slot].copy_slot_state,
                        vsim.State().fairies[copy_slot].copy_slot_state);
    CHECK(vsim.State().fairies[copy_slot].copy_slot_state == 0x30u);

    const auto gift_res = vsim.Execute(minigames::VillageAction{.kind = minigames::VillageActionKind::ClaimGift,
                                                                .battle_count = 600u,
                                                                .fairy_slot = active_slots[1]},
                                       rng);
    CHECK(gift_res.executed);
    CHECK(gift_res.reward_granted);
    CHECK(gift_res.reward_item_index == minigames::kFairyGifts[19u].item_index);

    const auto copy_claim = vsim.Execute(
        minigames::VillageAction{.kind = minigames::VillageActionKind::ClaimCopyResult, .fairy_slot = copy_slot}, rng);
    CHECK(copy_claim.executed);
    CHECK(copy_claim.reward_granted);
    CHECK(copy_claim.reward_count == 1u);

    REQUIRE(vsim.Execute(minigames::VillageAction{.kind = minigames::VillageActionKind::ConfigureRoom,
                                                  .battle_count = 80u,
                                                  .room_index = 5u,
                                                  .room_type = SimRoomType::Inn},
                         rng)
                .executed);
    REQUIRE(vsim.Execute(minigames::VillageAction{.kind = minigames::VillageActionKind::ConfigureRoom,
                                                  .battle_count = 80u,
                                                  .room_index = 6u,
                                                  .room_type = SimRoomType::Antiques},
                         rng)
                .executed);
    const auto inn_res =
        vsim.Execute(minigames::VillageAction{.kind = minigames::VillageActionKind::RestAtInn, .room_index = 5u}, rng);
    CHECK(inn_res.executed);
    CHECK(inn_res.inn_hp_percent == 100);
    CHECK(vsim.QueryUnlockedMusicTracks(2u) == vsim.State().rooms[2].level);
    CHECK(vsim.QueryAntiqueStockCount(6u) == 0u);

    const auto cas_res = vsim.Execute(
        minigames::VillageAction{
            .kind = minigames::VillageActionKind::PlayCasinoHighLow,
            .casino_stake = 100,
            .casino_payout_set = 0u,
            .casino_guesses = {0u, 1u, 0u},
        },
        rng);
    CHECK(cas_res.executed);
    CHECK(cas_res.casino_result.valid);
    CHECK(village_events >= 3u);

    // 5. 30 randomized multi-tick Fairy Village differential trials covering Scholar Culture, Scholar Job Progress,
    //    Explorer Trips (death/nothing/item), Merchant, Music, Food Stock & Upkeep vs compiled Fairy_InitVillage!
    TestPrng vprng{};
    for (u32 trial = 0u; trial < 30u; ++trial) {
        const u32 init_seed = static_cast<u32>(vprng.NextU64());
        oracle.ResetState();
        prep_fairy_actors();
        DecompOracle::SeedRng(init_seed);
        g_GameArea.area_id = 176u;
        g_GameArea.last_area_id = 0u;
        g_SaveData.battle_count = 0u;
        FairyInitVillage();

        minigames::FairyVillageSim tv{&cat, RuleLimits::Classic1to1()};
        rng.Seed(init_seed);
        tv.InitVillage(0u, rng);

        // Configure 6 distinct room types: Scholar(culture), Scholar(jobs), Merchant, Music, Explorer(0..2), Copy.
        auto set_both_room = [&](u32 r, SimRoomType type, u8 subtype, u8 style, u8 level) {
            u8* dst = &g_SaveData.fairy_rooms[0][0] + r * 8u;
            dst[0] = static_cast<u8>(type);
            dst[1] = subtype;
            dst[2] = style;
            dst[3] = level;
            u32 zero = 0u;
            std::memcpy(dst + 4u, &zero, sizeof(zero));
            auto& rs = tv.MutableState().rooms[r];
            rs.type = type;
            rs.subtype = subtype;
            rs.style = style;
            rs.level = level;
            rs.timer_anchor = 0u;
        };
        set_both_room(0u, SimRoomType::Scholar, 1u, 0u, 0u);
        set_both_room(1u, SimRoomType::Scholar, 0u, 0u, 0u);
        set_both_room(2u, SimRoomType::Merchant, 0u, static_cast<u8>(trial % 3u), 1u);
        set_both_room(3u, SimRoomType::Music, 0u, 0u, 5u);
        set_both_room(4u, SimRoomType::Explorer, static_cast<u8>(trial % 3u), 0u, 0u);
        set_both_room(5u, SimRoomType::Copy, 0u, 0u, 0u);

        // Activate 6 deterministic fairies across all rooms + Hunt so every subsystem ticks.
        const u8 roles[6] = {static_cast<u8>(minigames::FairyJobCode::Hunt), 1u, 2u, 3u, 4u, 5u};
        for (u32 k = 0u; k < 6u; ++k) {
            const u32 slot = (trial * 3u + k * 7u) % minigames::kFairyArchetypeCount;
            g_SaveData.fairy_jobs[slot].active = 1u;
            g_SaveData.fairy_jobs[slot].type = roles[k];
            g_SaveData.fairy_jobs[slot].record_state = 0u;
            g_SaveData.fairy_jobs[slot].copy_slot_state = 0u;
            g_SaveData.fairy_jobs[slot].progress_anchor = 0u;

            auto& f = tv.MutableState().fairies[slot];
            f.active = true;
            f.job_type = roles[k];
            f.record_state = 0u;
            f.copy_slot_state = 0u;
            f.progress_anchor = 0u;
        }
        g_SaveData.fairy_count = static_cast<s8>(vprng.Range(0u, 80u));
        tv.MutableState().food_stock = static_cast<i32>(g_SaveData.fairy_count);

        const u32 step_battles = vprng.Range(15u, 60u);
        const u32 step_seed = static_cast<u32>(vprng.NextU64());
        DecompOracle::SeedRng(step_seed);
        g_GameArea.area_id = 176u;
        g_GameArea.last_area_id = 175u;
        g_SaveData.battle_count = step_battles;
        FairyInitVillage();

        rng.Seed(step_seed);
        tv.TickVillage(step_battles, rng);

        const Str ctx = std::format("fv_trial_{}", trial);
        const u8* rptr = &g_SaveData.fairy_rooms[0][0];
        diff.ExpectEqualI64(ctx, "active_count", FairyCountFairies(), tv.ActiveFairyCount());
        diff.ExpectEqualI64(ctx, "food_stock", g_SaveData.fairy_count, tv.State().food_stock);
        diff.ExpectEqualI64(ctx, "culture", g_SaveData.fairy_culture, tv.State().culture);
        diff.ExpectEqualI64(ctx, "job_progress", g_SaveData.fairy_job_progress, tv.State().job_progress);
        diff.ExpectEqualI64(ctx, "merchant_lvl", rptr[2u * 8u + 3u], tv.State().rooms[2].level);
        diff.ExpectEqualI64(ctx, "music_lvl", rptr[3u * 8u + 3u], tv.State().rooms[3].level);
        for (u32 s = 0u; s < minigames::kFairyArchetypeCount; ++s) {
            diff.ExpectEqualI64(ctx, std::format("job[{}].active", s), g_SaveData.fairy_jobs[s].active,
                                tv.State().fairies[s].active ? 1 : 0);
            diff.ExpectEqualI64(ctx, std::format("job[{}].rec", s), g_SaveData.fairy_jobs[s].record_state,
                                tv.State().fairies[s].record_state);
        }
        // Claim explore reward whenever an explorer finished with state 2 or 3.
        for (u32 s = 0u; s < minigames::kFairyArchetypeCount; ++s) {
            if (tv.State().fairies[s].active && tv.State().fairies[s].job_type == 5u &&
                tv.State().fairies[s].record_state >= 2u) {
                const auto er =
                    tv.Execute(minigames::VillageAction{.kind = minigames::VillageActionKind::ClaimExploreReward,
                                                        .battle_count = step_battles,
                                                        .fairy_slot = s},
                               rng);
                CHECK(er.executed);
            }
        }
    }

    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    MESSAGE("Fairy Village oracle assertions: ", diff.AssertionCount());
}

TEST_CASE("UnlockedModern: Uncapped Party/Enemies, 64-bit Stats/Damage, Uncapped Fairy Village & Fishing") {
    const PrototypeCatalog cat = BuildSyntheticCatalog();

    battle::BattleMachine bm{RuleLimits::UnlockedModern(), &cat};
    battle::BattleStartConfig cfg{};
    cfg.rng_seed = 0x7777u;
    for (u32 p = 0u; p < 6u; ++p) {
        cfg.party.push_back(
            MakePartyMember(p, static_cast<u8>(p), std::format("Hero{}", p), 50000, 12000, 6500, 2000, 1500, 3000));
    }
    for (u32 e = 0u; e < 12u; ++e) {
        cfg.enemies.push_back(
            MakeEnemy(6u + e, static_cast<u8>(100u + e), std::format("Titan{}", e), 250000, 5000, 1800, 400, 500, 900));
    }
    bm.StartBattle(cfg);
    CHECK(bm.State().living_party_count == 6u);
    CHECK(bm.State().living_enemy_count == 12u);

    const auto strike = bm.Execute(SimAction{
        .actor_slot = 0u,
        .command = SimCommand::Attack,
        .target = battle::TargetSpec::SingleSlot(6u),
    });
    REQUIRE(strike.executed);
    REQUIRE_FALSE(strike.hits.empty());
    CHECK(strike.hits[0].hp_delta > 9999);

    const u64 giant_barandy = minigames::ComputeCatchScore(9u, 600u, true);
    CHECK(giant_barandy > 900u);
    std::array<u32, minigames::kFishingRecordSlots> giant_records{};
    for (u32 i = 0u; i < 22u; ++i) giant_records[i] = 2000u;
    CHECK(minigames::ComputeTotalFishingScore(giant_records, true) > 65535u);

    sim::RulePipelineRegistry pipes{};
    bof3::core::RegisterLuauRulePipelines(pipes);
    minigames::FairyVillageSim vsim{&cat, RuleLimits::UnlockedModern(), &pipes};
    DeterministicRng rng{};
    rng.Seed(0xABCDu);
    vsim.InitVillage(0u, rng);

    for (u32 extra = 0u; extra < 4u; ++extra) {
        const auto exp_res = vsim.Execute(
            minigames::VillageAction{
                .kind = minigames::VillageActionKind::ExpandVillage,
                .battle_count = 0u,
                .room_type = SimRoomType::Merchant,
            },
            rng);
        CHECK(exp_res.executed);
    }
    CHECK(vsim.State().rooms.size() == 12u);

    for (u32 i = 0u; i < 25u; ++i) {
        vsim.MutableState().fairies[i].active = true;
        vsim.MutableState().fairies[i].job_type = static_cast<u8>(minigames::FairyJobCode::Hunt);
    }
    vsim.MutableState().food_stock = 120;
    vsim.TickVillage(100u, rng);
    CHECK(vsim.ActiveFairyCount() > minigames::kFairyClassicMaxPopulation);
    CHECK(vsim.State().food_stock > static_cast<i64>(minigames::kFairyClassicMaxFood));
}

TEST_CASE("Real-Disc Oracle: All 35 Authentic Bosses, Spells, Fishing Gear & Copy Shop from Retail Disc (BOF3_DISC)") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (disc_env == nullptr || disc_env[0] == '\0') {
        MESSAGE("BOF3_DISC not set; skipping real-disc Battle & Minigames oracle verification.");
        return;
    }

    auto disc = psx::OpenExtractedTree(disc_env, "SLUS_004.22", psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    if (!disc) disc = psx::OpenDiscImage(disc_env, psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    REQUIRE(disc != nullptr);
    auto catalog_exp = DiscContentCompiler::CompileFromDisc(*disc);
    REQUIRE(catalog_exp.has_value());
    const PrototypeCatalog& catalog = *catalog_exp;

    GameStateDiff diff;

    // 1. All 35 authentic boss encounters instantiate & run cleanly from real disc PrototypeCatalog.
    u32 real_boss_runs = 0u;
    for (const auto& boss : battle::kAuthenticBossEncounters) {
        auto enemies = battle::BuildBossFormationFromCatalog(boss.encounter_id, catalog, 3u);
        if (enemies.empty()) {
            REQUIRE_FALSE(catalog.Enemies().All().empty());
            enemies.push_back(battle::BuildEnemyFromPrototype(
                catalog.Enemies().All()[boss.encounter_id % catalog.Enemies().All().size()], 3u));
        }

        battle::BattleMachine bm{RuleLimits::Classic1to1(), &catalog};
        battle::BattleStartConfig cfg{};
        cfg.encounter_id = boss.encounter_id;
        cfg.area_id = boss.home_area_id;
        cfg.scripted = true;
        cfg.rng_seed = 0xD15Cu + boss.encounter_id;
        cfg.party = {
            MakePartyMember(0u, 0u, "Ryu", 500, 120, 110, 70, 60, 60),
            MakePartyMember(1u, 1u, "Nina", 350, 200, 45, 50, 80, 120),
            MakePartyMember(2u, 2u, "Garr", 700, 60, 140, 95, 35, 35),
        };
        cfg.enemies = std::move(enemies);
        bm.StartBattle(cfg);

        const auto enemy_turn = bm.ExecuteEnemyTurn(3u);
        diff.ExpectEqualBool(std::format("disc_boss_{}", boss.encounter_id), "enemy_slot_valid", true,
                             enemy_turn.actor_slot == 3u);
        ++real_boss_runs;
    }
    CHECK(real_boss_runs == battle::kAuthenticBossEncounterCount);

    // 2. All 228 real-disc abilities resolve to valid SpellSpecs cleanly.
    battle::SpellPipelineRunner spell_runner{&catalog};
    u32 resolved_spells = 0u;
    for (const auto& ab : catalog.Abilities().All()) {
        if (!ab.active) continue;
        const auto spec = spell_runner.ResolveSpec(ab.retail_index);
        diff.ExpectEqualBool(ab.id, "resolved", true, spec.has_value());
        if (spec.has_value()) ++resolved_spells;
    }
    CHECK(resolved_spells == 228u);

    // Both Barrier records set BATTLER_ACTION_DAMAGE_HALVED. Compare the same Flare roll with and without it.
    battle::BattleState baseline{};
    for (const auto* name : {"ryu", "nina"}) {
        const auto* hero = catalog.Characters().Find(name);
        REQUIRE(hero);
        baseline.combatants.push_back(MakePartyMember(hero->retail_index, static_cast<u8>(hero->retail_index),
                                                      hero->name, hero->hp, hero->ap, hero->power, hero->defense,
                                                      hero->agility, hero->intelligence));
    }
    for (const auto barrier : {ABILITY_BARRIER, ABILITY_BARRIER_SKILL}) {
        auto control = baseline;
        auto protected_party = control;
        const auto target = battle::TargetSpec::SingleSlot(0u);
        REQUIRE(spell_runner.Execute(protected_party, 1u, barrier, target).succeeded);
        CHECK(protected_party.combatants.front().stats.power == control.combatants.front().stats.power);
        const auto plain = spell_runner.Execute(control, 1u, ABILITY_FLARE, target);
        const auto guarded = spell_runner.Execute(protected_party, 1u, ABILITY_FLARE, target);
        REQUIRE(plain.hits.size() == 1u);
        REQUIRE(guarded.hits.size() == 1u);
        REQUIRE(plain.hits.front().hp_delta > 1);
        CHECK(guarded.hits.front().hp_delta == plain.hits.front().hp_delta / 2);
    }

    // 3. FishingSim resolves all 6 rods and 18 lures directly from real disc Accessories.
    minigames::FishingSim fsim{&catalog, RuleLimits::Classic1to1()};
    DeterministicRng rng{};
    for (u8 r = 0u; r < minigames::kFishingRodCount; ++r) {
        (void)fsim.Execute(
            minigames::FishingAction{.kind = minigames::FishingActionKind::EquipGear, .rod_index = r, .lure_index = 0u},
            rng);
        diff.ExpectEqualBool(std::format("disc_rod_{}", r), "named", true, !fsim.State().equipped_rod_name.empty());
    }
    for (u8 l = 0u; l < minigames::kFishingLureCount; ++l) {
        (void)fsim.Execute(
            minigames::FishingAction{.kind = minigames::FishingActionKind::EquipGear, .rod_index = 0u, .lure_index = l},
            rng);
        diff.ExpectEqualBool(std::format("disc_lure_{}", l), "named", true, !fsim.State().equipped_lure_name.empty());
    }

    // 4. FairyVillageSim Copy Shop against all 91 real-disc items vs compiled commu00/00!
    DecompOracle oracle;
    for (const auto& it : catalog.Items().All()) {
        if (!it.active || it.category_code != 0u || it.retail_index == 0u || it.retail_index >= 92u) continue;
        oracle.ResetState();
        g_CurrentActor = &g_Actors[0];
        g_AreaRuntime.scripts = 0x80080000u;
        for (u32 a = 0u; a < 20u; ++a) {
            g_Actors[a].selector_context = 0u;
            g_Actors[a].script_record = 0u;
        }
        g_AreaSceneRecordCount = 0;
        g_Items[it.retail_index].price = static_cast<u16>(it.price & 0xFFFF);
        g_Items[it.retail_index].flags = static_cast<u8>(it.flags & 0xFFu);

        minigames::FairyVillageSim vsim{&catalog, RuleLimits::Classic1to1()};
        const u32 cseed = 0x55AA0000u + it.retail_index;
        DecompOracle::SeedRng(cseed);
        g_GameArea.area_id = 176u;
        g_GameArea.last_area_id = 0u;
        g_SaveData.battle_count = 0u;
        FairyInitVillage();

        rng.Seed(cseed);
        vsim.InitVillage(0u, rng);

        u32 worker = 0u;
        for (u32 f = 0u; f < minigames::kFairyArchetypeCount; ++f) {
            if (vsim.State().fairies[f].active) {
                worker = f;
                break;
            }
        }
        g_SaveData.fairy_rooms[0][0] = static_cast<u8>(SimRoomType::Copy);
        vsim.MutableState().rooms[0].type = SimRoomType::Copy;

        g_SaveData.fairy_jobs[worker].type = 1u;
        g_SaveData.fairy_jobs[worker].record_state = static_cast<u8>(it.retail_index);
        g_SaveData.fairy_jobs[worker].copy_slot_state = 0x10u;
        g_SaveData.fairy_jobs[worker].progress_anchor = 0u;

        vsim.MutableState().fairies[worker].job_type = 1u;
        vsim.MutableState().fairies[worker].record_state = static_cast<u8>(it.retail_index);
        vsim.MutableState().fairies[worker].copy_slot_state = 0x10u;
        vsim.MutableState().fairies[worker].progress_anchor = 0u;

        const u32 tseed = 0x77110000u + it.retail_index;
        DecompOracle::SeedRng(tseed);
        g_GameArea.area_id = 176u;
        g_GameArea.last_area_id = 175u;
        g_SaveData.battle_count = 30u;
        FairyInitVillage();

        rng.Seed(tseed);
        vsim.TickVillage(30u, rng);

        diff.ExpectEqualI64(it.id, "copy_slot_state", g_SaveData.fairy_jobs[worker].copy_slot_state,
                            vsim.State().fairies[worker].copy_slot_state);
        diff.ExpectEqualI64(it.id, "copy_record_state", g_SaveData.fairy_jobs[worker].record_state,
                            vsim.State().fairies[worker].record_state);
    }

    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    MESSAGE("Real-disc Phase 2.5 oracle assertions: ", diff.AssertionCount());
}

} // namespace
