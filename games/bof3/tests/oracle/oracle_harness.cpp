#include "games/bof3/tests/oracle/oracle_harness.hpp"

#include "bus/address_space.h"
#include "bus/arena.h"
#include "bus/console.h"
#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/ext/mod_hook_bridge.hpp"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/state/native_runtime.hpp"
#include "kernel/psyq_ext.h"

#include <algorithm>
#include <cstring>
#include <format>

extern "C" {
#include "battle/records.h"
#include "game/ability.h"
#include "game/character.h"
#include "game/enemy.h"
#include "game/game.h"
#include "game/gene.h"
#include "game/item.h"
#include "game/state.h"
#include "menu/save_data.h"
#include "slus/data.h"

#undef g_GeneAPCosts
#undef g_DragonFormRecipes
#undef g_GeneAffinityRows
#undef g_DragonFormStats
#undef g_BattleFormAbilityIds
#undef g_DragonBaseAbilities
#undef g_DragonComboAbilities
#undef g_Abilities
#undef g_Items
#undef g_Weapons
#undef g_LevelGrowth

// Real compiled bof3-decomp functions in bof3_code.
s16 BattleCalcDamage(u8 attacker_slot, u8 target_slot, u16 element_id) PSYQ_SYMBOL("Battle_CalcDamage");
s16 BattleRollActionDamage(u8 unused, u8 battler_index, u16 base_value, u8 element_flag)
    PSYQ_SYMBOL("Battle_RollActionDamage");
s16 BattleSumElementDamage(u8 battler_index, u16 element_mask) PSYQ_SYMBOL("Battle_SumElementDamage");
s16 BattleRollHpDamage(s32 divisor) PSYQ_SYMBOL("Battle_RollHPDamage");
s32 BattleCalcHeal(u8 unused, u8 battler_index) PSYQ_SYMBOL("Battle_CalcHeal");
s16 BattleScaleStat(s32 stat, s32 percent) PSYQ_SYMBOL("Battle_ScaleStat");
s16 BattleScaleByPercent(s32 base, s32 percent) PSYQ_SYMBOL("Battle_ScaleByPercent__emi_battle_battle_03");
s16 BattleScaleRate(s32 base, s32 percent) PSYQ_SYMBOL("Battle_ScaleRate");
void BattleRescaleStats(u8 slot) PSYQ_SYMBOL("Battle_RescaleStats__emi_battle_battle_15");
u8 BattleFlagPreemptiveTurns(void) PSYQ_SYMBOL("Battle_FlagPreemptiveTurns");
void BattleBuildTurnOrder(void) PSYQ_SYMBOL("Battle_BuildTurnOrder__emi_battle_battle_03");
void BattleSetPoisonDamage(u32 battler_index) PSYQ_SYMBOL("Battle_SetPoisonDamage");
u8 BattleRollStatusRecovery(u32 battler_index) PSYQ_SYMBOL("Battle_RollStatusRecovery");
u8 BattleRollStatusHit(u8 battler_index, u8 selection_type) PSYQ_SYMBOL("Battle_RollStatusHit__emi_battle_battle_15");
u8 BattleRollElementHit(u8 battler_index, u8 selection_type, u16 input_mask) PSYQ_SYMBOL("Battle_RollElementHit");
s32 BattleGivePartyExp(s32 exp_gain) PSYQ_SYMBOL("Battle_GivePartyExp__emi_battle_battle_03");
void CharApplyLevelUps(s32 char_id) PSYQ_SYMBOL("Char_ApplyLevelUps");
s32 PartyAddZenny(s32 amount, s32 skip_earned) PSYQ_SYMBOL("Party_AddZenny");
u8 PartySpendZenny(u32 amount, s32 unused) PSYQ_SYMBOL("Party_SpendZenny");
s32 ShopApplyPercent(s32 value, s32 percent) PSYQ_SYMBOL("Shop_ApplyPercent");
u32 ShopGetSellPrice(u8 category, s32 item_id, s32 antique_shop) PSYQ_SYMBOL("Shop_GetSellPrice");
void BattleEnterDragonForm(void) PSYQ_SYMBOL("Battle_EnterDragonForm__emi_battle_battle_15");

// Real compiled bof3-decomp constant & state tables in bof3_code.
typedef struct {
    u8 percent[8];
} OracleDamageSpread;

typedef struct {
    u8 multipliers[5];
    u8 resistances[9];
} OracleDragonFormStats;

typedef struct {
    u16 mask;
    u16 pad;
} OracleAbilityTrait;

typedef struct {
    s16 value;
    u8 index;
    u8 pad;
} OracleBattleRank;

extern s32 g_BattleDamageMultipliers[8];
extern s16 g_BattleResistanceRates[8];
extern u16 g_BattleDamageRates[16];
extern s16 g_BattleElementHitRates[8];
extern s16 g_BattleElementDamageRates[8];
extern s16 g_BattleHolyHitRates[8];
extern s16 g_BattleHealRates[8];
extern s16 g_BattleDamageVariance[8];
extern OracleDamageSpread g_BattleDamageSpread;
extern u8 g_GeneAffinityRows[18][14];
extern u8 g_DragonBaseMultipliers[4][5];
extern OracleDragonFormStats g_DragonFormStats[21];
extern u8 g_BattleFormAbilityIds[21][8];
extern OracleBattleRank g_BattleTurnRanks[11];
extern u8 g_BattleDragonId;
extern u8 g_BattleSelectedDragonPalette;
extern u8 g_PaletteCells[4][16];
}

namespace bof3::oracle {
namespace {

constexpr usize kScratchpadSlack = 64u;
constexpr u8 kPartyOccupiedFlag = 1u;
constexpr u8 kEnemyOccupiedFlag = 1u;

[[nodiscard]] constexpr u32 Flag(bool on, u32 bit) noexcept {
    return on ? bit : 0u;
}

} // namespace

void GameStateDiff::ExpectEqualI64(StrView context, StrView field, i64 expected, i64 actual) {
    ++m_assertions;
    if (expected == actual) return;
    if (m_mismatches.size() < kMaxStoredMismatches) {
        m_mismatches.push_back(FieldMismatch{
            .context = Str{context},
            .field = Str{field},
            .expected = std::to_string(expected),
            .actual = std::to_string(actual),
        });
    }
}

void GameStateDiff::ExpectEqualBool(StrView context, StrView field, bool expected, bool actual) {
    ++m_assertions;
    if (expected == actual) return;
    if (m_mismatches.size() < kMaxStoredMismatches) {
        m_mismatches.push_back(FieldMismatch{
            .context = Str{context},
            .field = Str{field},
            .expected = expected ? "true" : "false",
            .actual = actual ? "true" : "false",
        });
    }
}

void GameStateDiff::ExpectEqualStr(StrView context, StrView field, StrView expected, StrView actual) {
    ++m_assertions;
    if (expected == actual) return;
    if (m_mismatches.size() < kMaxStoredMismatches) {
        m_mismatches.push_back(FieldMismatch{
            .context = Str{context},
            .field = Str{field},
            .expected = Str{expected},
            .actual = Str{actual},
        });
    }
}

Str GameStateDiff::FormatSummary(usize max_entries) const {
    if (m_mismatches.empty()) {
        return std::format("0 divergences across {} oracle assertions", m_assertions);
    }
    Str out = std::format("{} divergence(s) across {} oracle assertions:\n", m_mismatches.size(), m_assertions);
    const usize limit = std::min(max_entries, m_mismatches.size());
    for (usize i = 0u; i < limit; ++i) {
        const auto& m = m_mismatches[i];
        out += std::format("  [{}] {}: expected={}, actual={}\n", m.context, m.field, m.expected, m.actual);
    }
    return out;
}

DecompOracle::DecompOracle() {
    m_psx_arenas.resize(psx::kArenaTotalBytes, 0u);
    m_psx_scratchpad.resize(psx::kArenaScratchpadBytes + kScratchpadSlack, 0u);
    ResetState();
}

DecompOracle::~DecompOracle() {
    bridge::ClearModHost();
    bridge::HookSystem::ResetAll();
}

void DecompOracle::ResetState() {
    (void)psx::TryBindDefaultArenas(m_psx_arenas, m_psx_scratchpad);
    if (auto* arenas = psx::ActiveArenas()) (void)arenas->TryReset();
    std::ranges::fill(m_psx_scratchpad, 0u);
    psx::ResetGuestRam();
    psx::SeedKernelRam();
    bridge::ClearModHost();
    bridge::HookSystem::ResetAll();
    bridge::HookSystem::SetVanillaMode(true);
    bridge::NativeResetAll();
}

void DecompOracle::SeedRng(u32 seed) noexcept {
    PsxBackend_Srand(seed);
}

OracleTableView DecompOracle::ReadCompiledTables() noexcept {
    return OracleTableView{
        .physical_damage_multipliers = Span<const i32>{g_BattleDamageMultipliers, 8u},
        .holy_resistance_rates = Span<const i16>{g_BattleResistanceRates, 8u},
        .battle_damage_rates = Span<const u16>{g_BattleDamageRates, 16u},
        .element_hit_rates = Span<const i16>{g_BattleElementHitRates, 8u},
        .element_damage_rates = Span<const i16>{g_BattleElementDamageRates, 8u},
        .holy_hit_rates = Span<const i16>{g_BattleHolyHitRates, 8u},
        .heal_rates = Span<const i16>{g_BattleHealRates, 8u},
        .damage_variance = Span<const i16>{g_BattleDamageVariance, 8u},
        .guard_spread_percents = Span<const u8>{g_BattleDamageSpread.percent, 8u},
        .turn_priority_multipliers = Span<const u16>{g_BattleTurnPriorityMultipliers, 6u},
        .level_thresholds = Span<const u8>{const_cast<const u8*>(g_BattleLevelThresholds), 12u},
        .gene_ap_costs = Span<const u8>{g_GeneAPCosts, 18u},
    };
}

std::array<u8, 3u> DecompOracle::ReadCompiledDragonRecipe(usize row) noexcept {
    return {g_DragonFormRecipes[row][0u], g_DragonFormRecipes[row][1u], g_DragonFormRecipes[row][2u]};
}

std::array<i8, 14u> DecompOracle::ReadCompiledGeneAffinities(usize gene) noexcept {
    std::array<i8, 14u> out{};
    for (usize i = 0u; i < 14u; ++i) out[i] = static_cast<i8>(g_GeneAffinityRows[gene][i]);
    return out;
}

std::array<u8, 5u> DecompOracle::ReadCompiledSpecialFormMults(usize slot) noexcept {
    std::array<u8, 5u> out{};
    for (usize i = 0u; i < 5u; ++i) out[i] = g_DragonFormStats[slot].multipliers[i];
    return out;
}

std::array<u8, 9u> DecompOracle::ReadCompiledSpecialFormResistances(usize slot) noexcept {
    std::array<u8, 9u> out{};
    for (usize i = 0u; i < 9u; ++i) out[i] = g_DragonFormStats[slot].resistances[i];
    return out;
}

sim_rules::PhysicalDamageResult DecompOracle::RunBattleCalcDamage(const sim_rules::PhysicalDamageRequest& req,
                                                                  u32 rng_seed) {
    std::memset(&g_Battle, 0, sizeof(g_Battle));
    std::memset(g_Game.members, 0, sizeof(g_Game.members));
    std::memset(g_BattleEnemyBattlers, 0, sizeof(g_BattleEnemyBattlers));
    std::memset(g_BattleCalcStats, 0, sizeof(g_BattleCalcStats));
    std::memset(g_PaletteFades, 0, sizeof(g_PaletteFades));
    std::memset(g_PaletteCells, 0xFE, sizeof(g_PaletteCells));
    g_SaveData.party.formation = req.party_formation;

    const u8 attacker_slot = req.attacker_is_player ? 0u : 3u;
    u8 target_slot = 0u;
    if (req.target_is_player) {
        target_slot = req.attacker_is_player ? 1u : 0u;
    } else {
        target_slot = req.attacker_is_player ? 3u : 4u;
    }

    g_Battle.flags = static_cast<u16>(Flag(req.is_critical, BATTLE_STATE_CRITICAL));
    g_Battle.party_count = static_cast<u8>(std::min<usize>(req.party_defenses.size(), 3u));
    for (usize i = 0u; i < g_Battle.party_count; ++i) {
        g_Game.members[i].chr.stats.defense = static_cast<u16>(req.party_defenses[i]);
    }

    g_BattleCalcStats[1].power = static_cast<u16>(req.attacker_power);
    g_BattleCalcStats[1].accuracy = static_cast<u8>(req.attacker_accuracy);
    g_BattleCalcStats[0].defense = static_cast<u16>(req.target_defense);
    g_BattleCalcStats[0].evasion = static_cast<u8>(req.target_evasion);

    if (req.attacker_is_player) {
        auto& m = g_Game.members[attacker_slot];
        m.slot = attacker_slot;
        m.chr.status = req.attacker_status;
        m.focus_counter = req.attacker_focus_counter;
        m.u.turn.action_flags.value = Flag(req.attacker_power_boost, BATTLER_ACTION_POWER_BOOST) |
                                      Flag(req.attacker_always_hits, BATTLER_ACTION_ALWAYS_HITS);
        if (req.demon_slayer_bonus)
            m.chr.equip.weapon = WEAPON_DEMONSBANE;
        else if (req.dragon_slayer_bonus)
            m.chr.equip.weapon = WEAPON_DRAGON_BLADE;
        else
            m.chr.equip.weapon = 0u;
    } else {
        auto& e = g_BattleEnemyBattlers[attacker_slot - 3u];
        e.slot = attacker_slot;
        e.level = static_cast<u8>(req.attacker_level);
        e.status = req.attacker_status;
        e.focus_counter = req.attacker_focus_counter;
        e.turn.action_flags.value = Flag(req.attacker_power_boost, BATTLER_ACTION_POWER_BOOST);
    }

    if (req.target_is_player) {
        auto& t = g_Game.members[target_slot];
        t.slot = target_slot;
        t.chr.status = req.target_status;
        t.u.turn.damage_flags.value =
            Flag(req.target_defending, BATTLER_DAMAGE_DEFENDING) | Flag(req.target_immune, BATTLER_DAMAGE_IMMUNE);
        t.u.turn.target_flags = BATTLE_HIT_HP | BATTLE_HIT_HP_LANDED;
        for (usize i = 0u; i < 9u; ++i) t.chr.stats.resistances[i] = req.target_resistances[i];
    } else {
        auto& t = g_BattleEnemyBattlers[target_slot - 3u];
        t.slot = target_slot;
        t.status = req.target_status;
        t.event_flags = static_cast<u8>(Flag(req.target_enemy_evade_flag, ENEMY_EVENT_EVADE));
        t.turn.damage_flags.value =
            Flag(req.target_defending, BATTLER_DAMAGE_DEFENDING) | Flag(req.target_immune, BATTLER_DAMAGE_IMMUNE);
        t.turn.target_flags = BATTLE_HIT_HP | BATTLE_HIT_HP_LANDED;
        if (req.demon_slayer_bonus)
            t.enemy_id.byte.family = ENEMY_FAMILY_DEMON;
        else if (req.dragon_slayer_bonus)
            t.enemy_id.byte.family = ENEMY_FAMILY_DRAGON;
        else
            t.enemy_id.byte.family = 0u;
        for (usize i = 0u; i < 9u; ++i) t.stats.resistances[i] = req.target_resistances[i];
    }

    SeedRng(rng_seed);
    const s16 dmg = BattleCalcDamage(attacker_slot, target_slot, req.element_mask);
    const u8 tflags = req.target_is_player ? g_Game.members[target_slot].u.turn.target_flags
                                           : g_BattleEnemyBattlers[target_slot - 3u].turn.target_flags;
    return sim_rules::PhysicalDamageResult{
        .damage = dmg,
        .hit_landed = (tflags & BATTLE_HIT_HP_LANDED) != 0u,
        .cured_statuses = static_cast<u16>(g_Battle.wake_cure_flags),
    };
}

i16 DecompOracle::RunBattleRollActionDamage(const sim_rules::MagicDamageRequest& req, u32 rng_seed) {
    std::memset(&g_Battle, 0, sizeof(g_Battle));
    std::memset(g_Game.members, 0, sizeof(g_Game.members));
    std::memset(g_BattleEnemyBattlers, 0, sizeof(g_BattleEnemyBattlers));
    std::memset(g_BattleCalcStats, 0, sizeof(g_BattleCalcStats));
    std::memset(g_PaletteFades, 0, sizeof(g_PaletteFades));
    std::memset(g_PaletteCells, 0xFE, sizeof(g_PaletteCells));
    g_SaveData.party.formation = req.party_formation;

    const u8 target_slot = req.target_is_player ? 0u : 3u;
    g_Battle.target = target_slot;
    g_Battle.action_id = 1u;
    g_Abilities[1u].element = static_cast<u8>(req.element_mask & 0xFFu);
    g_Abilities[1u].ability_flags = static_cast<u8>((req.element_mask >> 8u) & 0xFFu);
    g_BattleCalcStats[1].intelligence = static_cast<u16>(req.caster_intelligence);
    g_BattleCalcStats[0].intelligence = static_cast<u16>(req.target_intelligence);

    if (req.target_is_player) {
        auto& t = g_Game.members[target_slot];
        t.u.turn.action_flags.value = Flag(req.target_damage_halved, BATTLER_ACTION_DAMAGE_HALVED);
        t.u.turn.damage_flags.value = Flag(req.target_immune, BATTLER_DAMAGE_IMMUNE);
        for (usize i = 0u; i < 9u; ++i) t.chr.stats.resistances[i] = req.target_resistances[i];
    } else {
        auto& t = g_BattleEnemyBattlers[0];
        t.turn.action_flags.value = Flag(req.target_damage_halved, BATTLER_ACTION_DAMAGE_HALVED);
        t.turn.damage_flags.value = Flag(req.target_immune, BATTLER_DAMAGE_IMMUNE);
        for (usize i = 0u; i < 9u; ++i) t.stats.resistances[i] = req.target_resistances[i];
    }

    SeedRng(rng_seed);
    return BattleRollActionDamage(0u, target_slot, static_cast<u16>(req.base_power),
                                  req.use_special_element_table ? 1u : 0u);
}

i16 DecompOracle::RunBattleSumElementDamage(const std::array<u8, 9u>& resistances, u16 element_mask,
                                            bool target_is_player) {
    const u8 slot = target_is_player ? 0u : 3u;
    if (target_is_player) {
        for (usize i = 0u; i < 9u; ++i) g_Game.members[0].chr.stats.resistances[i] = resistances[i];
    } else {
        for (usize i = 0u; i < 9u; ++i) g_BattleEnemyBattlers[0].stats.resistances[i] = resistances[i];
    }
    return BattleSumElementDamage(slot, element_mask);
}

i16 DecompOracle::RunBattleRollHpDamage(const sim_rules::BreathDamageRequest& req, u32 rng_seed) {
    std::memset(&g_Battle, 0, sizeof(g_Battle));
    std::memset(g_Game.members, 0, sizeof(g_Game.members));
    std::memset(g_BattleEnemyBattlers, 0, sizeof(g_BattleEnemyBattlers));
    g_Battle.active_battler = 0u;
    g_Battle.target = 3u;
    g_Battle.action_id = 2u;
    g_AbilityTraits[2u].mask = req.element_mask;
    g_Game.members[0].chr.hp = static_cast<u16>(req.caster_hp);
    g_BattleEnemyBattlers[0].turn.damage_flags.value = Flag(req.target_immune, BATTLER_DAMAGE_IMMUNE);
    for (usize i = 0u; i < 9u; ++i) g_BattleEnemyBattlers[0].stats.resistances[i] = req.target_resistances[i];
    SeedRng(rng_seed);
    return BattleRollHpDamage(static_cast<s32>(req.divisor));
}

i32 DecompOracle::RunBattleCalcHeal(const sim_rules::HealRequest& req, bool target_is_player) {
    std::memset(&g_Battle, 0, sizeof(g_Battle));
    std::memset(g_BattleCalcStats, 0, sizeof(g_BattleCalcStats));
    g_Battle.action_id = 3u;
    g_Abilities[3u].power = static_cast<u8>(req.ability_power);
    g_BattleCalcStats[1].intelligence = static_cast<u16>(req.caster_intelligence);
    const u8 slot = target_is_player ? 0u : 3u;
    if (target_is_player) {
        g_Game.members[0].chr.stats.resistances[5] = req.target_holy_resistance;
    } else {
        g_BattleEnemyBattlers[0].stats.resistances[5] = req.target_holy_resistance;
    }
    return BattleCalcHeal(0u, slot);
}

i16 DecompOracle::RunBattleScaleStat(i32 stat, i32 percent) {
    return BattleScaleStat(stat, percent);
}

i16 DecompOracle::RunBattleScaleByPercent(i32 base, i32 percent) {
    return BattleScaleByPercent(base, percent);
}

i16 DecompOracle::RunBattleScaleRate(i32 base, i32 percent) {
    return BattleScaleRate(base, percent);
}

sim_rules::BattlerBaseStats DecompOracle::RunBattleRescaleStats(const sim_rules::StatRescaleRequest& req) {
    std::memset(&g_Battle, 0, sizeof(g_Battle));
    std::memset(g_Game.members, 0, sizeof(g_Game.members));
    std::memset(g_BattleEnemyBattlers, 0, sizeof(g_BattleEnemyBattlers));
    g_Battle.dragon_form = req.dragon_form_id;

    const u32 aflags = Flag(req.dragon_form_queued, BATTLER_ACTION_DRAGON_FORM_QUEUED) |
                       Flag(req.charging, BATTLER_ACTION_CHARGING) |
                       Flag(req.selection_bonus, BATTLER_ACTION_SELECTION_BONUS) |
                       Flag(req.is_dragon_form, BATTLER_ACTION_DRAGON_FORM) |
                       Flag(req.zero_holy_resist, BATTLER_ACTION_HOLY_RESIST_ZERO) |
                       Flag(req.zero_fire_resist, BATTLER_ACTION_FIRE_RESIST_ZERO);

    const u8 slot = req.is_player ? 0u : 3u;
    if (req.is_player) {
        auto& m = g_Game.members[0];
        m.chr.base.power = static_cast<u16>(req.base.power);
        m.chr.base.defense = static_cast<u16>(req.base.defense);
        m.chr.base.agility = static_cast<u16>(req.base.agility);
        m.chr.base.intelligence = static_cast<u16>(req.base.intelligence);
        m.chr.base.reprisal_chance = static_cast<u8>(req.base.reprisal_chance);
        m.chr.base.critical_chance = static_cast<u8>(req.base.critical_chance);
        m.chr.base.evasion = static_cast<u8>(req.base.evasion);
        m.chr.base.accuracy = static_cast<u8>(req.base.accuracy);
        for (usize i = 0u; i < 9u; ++i) {
            m.chr.base.resistances[i] = req.base.resistances[i];
            m.chr.stats.resistances[i] = req.base.resistances[i];
        }
        for (usize i = 0u; i < 8u; ++i) m.status.stat_multipliers[i] = static_cast<u8>(req.stat_multipliers[i]);
        m.u.turn.action_flags.value = aflags;
    } else {
        auto& e = g_BattleEnemyBattlers[0];
        e.base.power = static_cast<u16>(req.base.power);
        e.base.defense = static_cast<u16>(req.base.defense);
        e.base.agility = static_cast<u16>(req.base.agility);
        e.base.intelligence = static_cast<u16>(req.base.intelligence);
        e.base.reprisal_chance = static_cast<u8>(req.base.reprisal_chance);
        e.base.critical_chance = static_cast<u8>(req.base.critical_chance);
        e.base.evasion = static_cast<u8>(req.base.evasion);
        e.base.accuracy = static_cast<u8>(req.base.accuracy);
        for (usize i = 0u; i < 9u; ++i) {
            e.base.resistances[i] = req.base.resistances[i];
            e.stats.resistances[i] = req.base.resistances[i];
        }
        for (usize i = 0u; i < 8u; ++i) e.stat_multipliers[i] = req.stat_multipliers[i];
        e.turn.action_flags.value = aflags;
    }

    BattleRescaleStats(slot);

    sim_rules::BattlerBaseStats out{};
    const Stats& s = req.is_player ? g_Game.members[0].chr.stats : g_BattleEnemyBattlers[0].stats;
    out.power = s.power;
    out.defense = s.defense;
    out.agility = s.agility;
    out.intelligence = s.intelligence;
    out.reprisal_chance = s.reprisal_chance;
    out.critical_chance = s.critical_chance;
    out.evasion = s.evasion;
    out.accuracy = s.accuracy;
    for (usize i = 0u; i < 9u; ++i) out.resistances[i] = s.resistances[i];
    return out;
}

OracleExTurnOutput DecompOracle::RunBattleFlagPreemptiveTurns(Span<const u16> party_agilities,
                                                              Span<const u16> enemy_agilities) {
    std::memset(&g_Battle, 0, sizeof(g_Battle));
    std::memset(g_Game.members, 0, sizeof(g_Game.members));
    std::memset(g_BattleEnemyBattlers, 0, sizeof(g_BattleEnemyBattlers));

    const usize pcount = std::min<usize>(party_agilities.size(), 3u);
    for (usize i = 0u; i < pcount; ++i) {
        g_Game.members[i].header.flags = kPartyOccupiedFlag;
        g_Game.members[i].chr.stats.agility = party_agilities[i];
    }
    const usize ecount = std::min<usize>(enemy_agilities.size(), 8u);
    for (usize i = 0u; i < ecount; ++i) {
        g_BattleEnemyBattlers[i].header.flags = kEnemyOccupiedFlag;
        g_BattleEnemyBattlers[i].stats.agility = enemy_agilities[i];
    }

    OracleExTurnOutput out{};
    out.party_flag = BattleFlagPreemptiveTurns();
    for (usize i = 0u; i < pcount; ++i) {
        out.party_preemptive[i] = (g_Game.members[i].u.turn.action_flags.value & BATTLER_ACTION_PREEMPTIVE_TURN) != 0u;
    }
    for (usize i = 0u; i < ecount; ++i) {
        out.enemy_preemptive[i] =
            (g_BattleEnemyBattlers[i].turn.action_flags.value & BATTLER_ACTION_PREEMPTIVE_TURN) != 0u;
    }
    return out;
}

OracleTurnOrderOutput DecompOracle::RunBattleBuildTurnOrder(Span<const sim_rules::TurnSpeedEntry> entries,
                                                            u32 rng_seed) {
    std::memset(&g_Battle, 0, sizeof(g_Battle));
    std::memset(g_Game.members, 0, sizeof(g_Game.members));
    std::memset(g_BattleEnemyBattlers, 0, sizeof(g_BattleEnemyBattlers));

    for (const auto& e : entries) {
        if (e.is_player && e.slot < 3u) {
            auto& m = g_Game.members[e.slot];
            m.header.flags = kPartyOccupiedFlag;
            m.chr.level = static_cast<u8>(e.level);
            m.chr.stats.agility = static_cast<u16>(e.agility);
            m.u.turn.command.type = e.command_type;
            m.u.turn.command.id = static_cast<u8>(e.slot + 1u);
            g_Abilities[e.slot + 1u].type = e.ability_type;
        } else if (!e.is_player && e.slot >= 3u && e.slot < 11u) {
            auto& en = g_BattleEnemyBattlers[e.slot - 3u];
            en.header.flags = kEnemyOccupiedFlag;
            en.level = static_cast<u8>(e.level);
            en.stats.agility = static_cast<u16>(e.agility);
        }
    }

    SeedRng(rng_seed);
    BattleBuildTurnOrder();

    OracleTurnOrderOutput out{};
    out.order.reserve(g_Battle.turn_count);
    out.speeds.reserve(g_Battle.turn_count);
    for (u8 i = 0u; i < g_Battle.turn_count; ++i) {
        out.order.push_back(g_Battle.turn_order[i]);
        out.speeds.push_back(g_BattleTurnRanks[i].value);
    }
    return out;
}

i16 DecompOracle::RunBattleSetPoisonDamage(u16 hp, bool is_player) {
    if (is_player) {
        g_Game.members[0].chr.status = sim_rules::kStatusPoisoned;
        g_Game.members[0].chr.hp = hp;
        g_Game.members[0].u.turn.hp_change = 0;
        BattleSetPoisonDamage(0u);
        return g_Game.members[0].u.turn.hp_change;
    }
    g_BattleEnemyBattlers[0].status = sim_rules::kStatusPoisoned;
    g_BattleEnemyBattlers[0].hp = hp;
    g_BattleEnemyBattlers[0].turn.hp_change = 0;
    BattleSetPoisonDamage(3u);
    return g_BattleEnemyBattlers[0].turn.hp_change;
}

bool DecompOracle::RunBattleRollStatusRecovery(u8 counter, u8 status_res, bool is_player, u32 rng_seed) {
    if (is_player) {
        g_Game.members[0].u.turn.counter = counter;
        g_Game.members[0].chr.stats.resistances[7] = status_res;
    } else {
        g_BattleEnemyBattlers[0].turn.counter = counter;
        g_BattleEnemyBattlers[0].stats.resistances[7] = status_res;
    }
    SeedRng(rng_seed);
    return BattleRollStatusRecovery(is_player ? 0u : 3u) != 0u;
}

bool DecompOracle::RunBattleRollStatusHit(const sim_rules::StatusInflictionRequest& req, bool target_is_player,
                                          u32 rng_seed) {
    std::memset(g_BattleCalcStats, 0, sizeof(g_BattleCalcStats));
    g_BattleCalcStats[1].intelligence = static_cast<u16>(req.caster_intelligence);
    g_BattleCalcStats[0].intelligence = static_cast<u16>(req.target_intelligence);
    const u8 slot = target_is_player ? 0u : 3u;
    if (target_is_player) {
        for (usize i = 0u; i < 9u; ++i) g_Game.members[0].chr.stats.resistances[i] = req.target_resistances[i];
    } else {
        for (usize i = 0u; i < 9u; ++i) g_BattleEnemyBattlers[0].stats.resistances[i] = req.target_resistances[i];
    }
    SeedRng(rng_seed);
    return BattleRollStatusHit(0u, slot) != 0u;
}

bool DecompOracle::RunBattleRollElementHit(const sim_rules::StatusInflictionRequest& req, bool target_is_player,
                                           u32 rng_seed) {
    std::memset(g_BattleCalcStats, 0, sizeof(g_BattleCalcStats));
    g_BattleCalcStats[1].intelligence = static_cast<u16>(req.caster_intelligence);
    g_BattleCalcStats[0].intelligence = static_cast<u16>(req.target_intelligence);
    const u8 slot = target_is_player ? 0u : 3u;
    if (target_is_player) {
        for (usize i = 0u; i < 9u; ++i) g_Game.members[0].chr.stats.resistances[i] = req.target_resistances[i];
    } else {
        for (usize i = 0u; i < 9u; ++i) g_BattleEnemyBattlers[0].stats.resistances[i] = req.target_resistances[i];
    }
    SeedRng(rng_seed);
    return BattleRollElementHit(0u, slot, req.element_mask) != 0u;
}

std::array<u32, 3u> DecompOracle::RunBattleGivePartyExp(const std::array<u32, 3u>& initial_exp,
                                                        const std::array<bool, 3u>& eligible, i32 exp_gain) {
    std::memset(&g_Battle, 0, sizeof(g_Battle));
    std::memset(g_Game.members, 0, sizeof(g_Game.members));
    g_Battle.party_count = 3u;
    for (u8 i = 0u; i < 3u; ++i) {
        g_Game.members[i].header.flags = eligible[i] ? kPartyOccupiedFlag : 0u;
        g_Game.members[i].chr.character_id = i;
        const u8 char_slot = g_CharSlot[i];
        g_SaveData.characters[char_slot].exp = initial_exp[i];
    }
    (void)BattleGivePartyExp(exp_gain);
    std::array<u32, 3u> out{};
    for (u8 i = 0u; i < 3u; ++i) {
        out[i] = g_SaveData.characters[g_CharSlot[i]].exp;
    }
    return out;
}

sim_rules::CharacterProgressionState
DecompOracle::RunCharApplyLevelUps(const sim_rules::CharacterProgressionState& state,
                                   Span<const sim_rules::LevelGrowthEntry> growth_table) {
    constexpr s32 kCharId = 0;
    std::memset(&g_SaveData.characters[kCharId], 0, sizeof(Character));
    std::memset(g_LevelGrowth[kCharId], 0, sizeof(g_LevelGrowth[kCharId]));

    const usize count = std::min<usize>(growth_table.size(), 99u);
    for (usize i = 0u; i < count; ++i) {
        auto& dst = g_LevelGrowth[kCharId][i];
        dst.exp = static_cast<u16>(growth_table[i].exp_to_next);
        dst.hp = static_cast<u8>(growth_table[i].hp);
        dst.ap = static_cast<u8>(growth_table[i].ap);
        dst.power_defense = static_cast<u8>(((growth_table[i].power & 0xF) << 4) | (growth_table[i].defense & 0xF));
        dst.agility_intelligence =
            static_cast<u8>(((growth_table[i].agility & 0xF) << 4) | (growth_table[i].intelligence & 0xF));
        dst.ability = static_cast<u8>(growth_table[i].ability);
        dst.extra_ability = static_cast<u8>(growth_table[i].extra_ability);
    }

    auto& chr = g_SaveData.characters[kCharId];
    chr.character_id = 0u;
    chr.level = static_cast<u8>(state.level);
    chr.exp = static_cast<u32>(state.exp);
    chr.base.max_hp = static_cast<u16>(state.base_max_hp);
    chr.base.max_ap = static_cast<u16>(state.base_max_ap);
    chr.base.power = static_cast<u16>(state.base_power);
    chr.base.defense = static_cast<u16>(state.base_defense);
    chr.base.agility = static_cast<u16>(state.base_agility);
    chr.base.intelligence = static_cast<u16>(state.base_intelligence);
    chr.level_up_modifiers[0] = static_cast<s8>(state.master_mods.hp);
    chr.level_up_modifiers[1] = static_cast<s8>(state.master_mods.ap);
    chr.level_up_modifiers[2] = static_cast<s8>(state.master_mods.power);
    chr.level_up_modifiers[3] = static_cast<s8>(state.master_mods.defense);
    chr.level_up_modifiers[4] = static_cast<s8>(state.master_mods.agility);
    chr.level_up_modifiers[5] = static_cast<s8>(state.master_mods.intelligence);

    CharApplyLevelUps(kCharId);

    sim_rules::CharacterProgressionState out = state;
    out.level = chr.level;
    out.exp = chr.exp;
    out.base_max_hp = chr.base.max_hp;
    out.base_max_ap = chr.base.max_ap;
    out.base_power = chr.base.power;
    out.base_defense = chr.base.defense;
    out.base_agility = chr.base.agility;
    out.base_intelligence = chr.base.intelligence;
    return out;
}

sim_rules::ZennyUpdateResult DecompOracle::RunPartyAddZenny(u32 initial_zenny, i32 amount) {
    g_SaveData.zenny = initial_zenny;
    const s32 ret = PartyAddZenny(amount, 1);
    return sim_rules::ZennyUpdateResult{
        .zenny = static_cast<i64>(g_SaveData.zenny),
        .succeeded = ret != 0,
        .clamped = ret == 0,
    };
}

sim_rules::ZennyUpdateResult DecompOracle::RunPartySpendZenny(u32 initial_zenny, u32 amount) {
    g_SaveData.zenny = initial_zenny;
    const u8 ok = PartySpendZenny(amount, 0);
    return sim_rules::ZennyUpdateResult{
        .zenny = static_cast<i64>(g_SaveData.zenny),
        .succeeded = ok != 0u,
        .clamped = false,
    };
}

i32 DecompOracle::RunShopApplyPercent(i32 value, i32 percent) {
    return ShopApplyPercent(value, percent);
}

u32 DecompOracle::RunShopGetSellPrice(u8 category, i32 item_id, u16 base_price, bool antique_shop) {
    if (category == 0u && item_id >= 0 && item_id < ITEM_COUNT) {
        g_Items[item_id].price = base_price;
    } else if (category == 1u && item_id >= 0 && item_id < WEAPON_COUNT) {
        g_Weapons[item_id].price = base_price;
    }
    return ShopGetSellPrice(category, item_id, antique_shop ? 1 : 0);
}

sim_rules::DragonSpliceResult DecompOracle::RunBattleEnterDragonForm(const sim_rules::DragonSpliceRequest& req,
                                                                     u32 rng_seed) {
    std::memset(&g_Battle, 0, sizeof(g_Battle));
    std::memset(g_Game.members, 0, sizeof(g_Game.members));
    std::memset(&g_SaveData.characters[0], 0, sizeof(Character));

    g_Battle.active_battler = 0u;
    g_Battle.party_count = static_cast<u8>(std::clamp<u32>(req.living_party_count, 1u, 3u));
    g_Battle.living_party_count = static_cast<u8>(std::clamp<u32>(req.living_party_count, 1u, 3u));
    g_Battle.gene_count = static_cast<u8>(std::min<usize>(req.genes.size(), 3u));
    for (usize i = 0u; i < g_Battle.gene_count; ++i) g_Battle.genes[i] = req.genes[i];

    auto& save_chr = g_SaveData.characters[0];
    save_chr.character_id = 0u;
    save_chr.fatigue = req.fatigue;
    save_chr.base.max_hp = static_cast<u16>(req.base_max_hp);
    save_chr.base.power = static_cast<u16>(req.base_power);
    save_chr.base.defense = static_cast<u16>(req.base_defense);
    save_chr.base.agility = static_cast<u16>(req.base_agility);
    save_chr.base.intelligence = static_cast<u16>(req.base_intelligence);

    auto& m0 = g_Game.members[0];
    m0.header.flags = kPartyOccupiedFlag;
    m0.character_index = 0u;
    m0.slot = 0u;
    m0.chr = save_chr;

    for (usize i = 0u; i < req.ally_character_ids.size() && i < 2u; ++i) {
        auto& ally = g_Game.members[i + 1u];
        ally.header.flags = kPartyOccupiedFlag;
        ally.slot = static_cast<u8>(i + 1u);
        ally.chr.character_id = req.ally_character_ids[i];
    }

    SeedRng(rng_seed);
    BattleEnterDragonForm();

    sim_rules::DragonSpliceResult out{};
    out.form_id = g_Battle.dragon_form;
    out.palette_id = g_Battle.dragon_palette;
    out.is_special_form = g_Battle.dragon_form >= 4u;
    out.berserk_kaiser = (m0.u.turn.action_flags.value & BATTLER_ACTION_DRAGON_FORM_BERSERK) != 0u;
    out.controlled_kaiser = (m0.u.turn.action_flags.value & BATTLER_ACTION_DRAGON_FORM_CONTROLLED) != 0u;
    out.initial_ap_cost = sim_rules::ComputeDragonGeneApCost(req.genes);
    out.per_round_ap_upkeep = sim_rules::ComputeDragonApUpkeep(out.initial_ap_cost);
    out.max_hp = m0.chr.stats.max_hp;
    out.power = m0.chr.stats.power;
    out.defense = m0.chr.stats.defense;
    out.agility = m0.chr.stats.agility;
    out.intelligence = m0.chr.stats.intelligence;
    for (usize i = 0u; i < 9u; ++i) out.resistances[i] = m0.chr.stats.resistances[i];
    std::array<u8, CHARACTER_ABILITY_COUNT * 2u> dragon_abilities{};
    std::memcpy(dragon_abilities.data(), m0.chr.abilities.attack, CHARACTER_ABILITY_COUNT);
    std::memcpy(dragon_abilities.data() + CHARACTER_ABILITY_COUNT, m0.chr.abilities.skill, CHARACTER_ABILITY_COUNT);
    for (const u8 ab : dragon_abilities) {
        if (ab == 0u) break;
        out.abilities.push_back(ab);
    }
    return out;
}

} // namespace bof3::oracle
