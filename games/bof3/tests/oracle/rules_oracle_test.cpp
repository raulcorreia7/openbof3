#include <bof3/data/disc_content_compiler.hpp>
#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/rules/combat_rules.hpp>
#include <bof3/sim/rules/progression_rules.hpp>
#include <bof3/sim/rules/rule_engine.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include "cdrom/disc.h"
#include "games/bof3/bridge/ext/enhancement_policy.hpp"
#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/ext/mod_hook_bridge.hpp"
#include "games/bof3/bridge/host/decomp_module_host.hpp"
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
#include <fstream>
#include <sdk/contract.hpp>
#include <vector>

namespace {

using namespace bof3::data;
using namespace bof3::oracle;
using namespace bof3::sim_rules;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

// SplitMix64 deterministic test-case generator (never uses std::random_device/rand()).
struct TestPrng {
    u64 state = 0xB0F3'2026'0001'1337ull;

    u64 NextU64() noexcept {
        u64 z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31u);
    }

    u32 Range(u32 lo, u32 hi) noexcept { return lo + static_cast<u32>(NextU64() % (hi - lo + 1u)); }
    i32 SignedRange(i32 lo, i32 hi) noexcept {
        return lo + static_cast<i32>(NextU64() % static_cast<u64>(hi - lo + 1));
    }
    bool Chance(u32 pct) noexcept { return (NextU64() % 100u) < pct; }
};

std::array<u8, 9u> RandomResistances(TestPrng& prng) noexcept {
    std::array<u8, 9u> res{};
    for (u8& r : res) r = static_cast<u8>(prng.Range(0u, 7u));
    return res;
}

TEST_CASE("Differential Oracle: compiled bof3-decomp constant tables match bof3_sim_rules 1:1") {
    DecompOracle oracle;
    const auto tables = DecompOracle::ReadCompiledTables();
    GameStateDiff diff;

    for (usize i = 0u; i < 8u; ++i) {
        diff.ExpectEqualI64("tables", std::format("phys_mult[{}]", i), tables.physical_damage_multipliers[i],
                            kPhysicalDamageMultipliers[i]);
        diff.ExpectEqualI64("tables", std::format("holy_res[{}]", i), tables.holy_resistance_rates[i],
                            kHolyDamageResistanceRates[i]);
        diff.ExpectEqualI64("tables", std::format("magic_var[{}]", i), tables.battle_damage_rates[i],
                            kMagicDamageVariance[i]);
        diff.ExpectEqualI64("tables", std::format("elem_dmg[{}]", i),
                            static_cast<i16>(tables.battle_damage_rates[8u + i]), kElementDamageRates[i]);
        diff.ExpectEqualI64("tables", std::format("elem_hit[{}]", i), tables.element_hit_rates[i], kElementHitRates[i]);
        diff.ExpectEqualI64("tables", std::format("elem_dmg_alt[{}]", i), tables.element_damage_rates[i],
                            kElementDamageRates[i]);
        diff.ExpectEqualI64("tables", std::format("holy_hit[{}]", i), tables.holy_hit_rates[i], kHolyHitRates[i]);
        diff.ExpectEqualI64("tables", std::format("heal_rate[{}]", i), tables.heal_rates[i], kHealRates[i]);
        diff.ExpectEqualI64("tables", std::format("breath_var[{}]", i), tables.damage_variance[i],
                            kMagicDamageVariance[i]);
        diff.ExpectEqualI64("tables", std::format("guard_spread[{}]", i), tables.guard_spread_percents[i],
                            kGuardSpreadPercents[i]);
    }
    for (usize i = 0u; i < 6u; ++i) {
        diff.ExpectEqualI64("tables", std::format("turn_prio[{}]", i), tables.turn_priority_multipliers[i],
                            kTurnPriorityMultipliers[i]);
        diff.ExpectEqualI64("tables", std::format("lvl_thresh_enemy[{}]", i), tables.level_thresholds[i],
                            kLevelThresholds[0u][i]);
        diff.ExpectEqualI64("tables", std::format("lvl_thresh_party[{}]", i), tables.level_thresholds[6u + i],
                            kLevelThresholds[1u][i]);
    }
    for (usize i = 0u; i < kDragonGeneCount; ++i) {
        diff.ExpectEqualI64("tables", std::format("gene_ap_cost[{}]", i), tables.gene_ap_costs[i],
                            kDragonGeneApCosts[i]);
    }

    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    CHECK(diff.AssertionCount() >= 110u);
}

TEST_CASE("Differential Oracle: 120,000+ randomized Classic1to1 comparisons vs bof3-decomp (0 divergences)") {
    DecompOracle oracle;
    const RuleLimits classic = RuleLimits::Classic1to1();
    TestPrng prng{};
    GameStateDiff diff;

    // 1. Physical damage: 15,000 randomized full combat hits (45,000 assertions: damage, hit_landed, cured_statuses).
    for (u32 i = 0u; i < 15000u; ++i) {
        const u32 seed = static_cast<u32>(prng.NextU64());
        std::array<i64, 3u> party_defs{
            static_cast<i64>(prng.Range(0u, 999u)),
            static_cast<i64>(prng.Range(0u, 999u)),
            static_cast<i64>(prng.Range(0u, 999u)),
        };
        const usize pcount = prng.Range(1u, 3u);

        PhysicalDamageRequest req{};
        req.attacker_is_player = prng.Chance(55u);
        req.target_is_player = req.attacker_is_player ? prng.Chance(25u) : prng.Chance(75u);
        req.attacker_power = static_cast<i64>(prng.Range(0u, 999u));
        req.attacker_level = static_cast<i64>(prng.Range(1u, 99u));
        req.attacker_accuracy = static_cast<i64>(prng.Range(0u, 100u));
        req.attacker_status = prng.Chance(20u) ? kStatusBlind : 0u;
        req.attacker_power_boost = prng.Chance(20u);
        req.attacker_focus_counter = static_cast<u8>(prng.Range(0u, 5u));
        req.attacker_always_hits = prng.Chance(15u);
        req.demon_slayer_bonus = prng.Chance(15u);
        req.dragon_slayer_bonus = !req.demon_slayer_bonus && prng.Chance(15u);

        req.target_defense = static_cast<i64>(prng.Range(0u, 999u));
        req.target_evasion = static_cast<i64>(prng.Range(0u, 100u));
        req.target_status = 0u;
        if (prng.Chance(12u)) req.target_status |= kStatusPoisoned;
        if (prng.Chance(8u)) req.target_status |= kStatusSleeping;
        if (prng.Chance(8u)) req.target_status |= kStatusConfused;
        if (prng.Chance(8u)) req.target_status |= kStatusParalyzed;
        req.target_defending = prng.Chance(25u);
        req.target_immune = prng.Chance(5u);
        req.target_enemy_evade_flag = prng.Chance(15u);
        req.target_resistances = RandomResistances(prng);
        req.party_defenses = Span<const i64>{party_defs.data(), pcount};
        req.element_mask = prng.Chance(60u) ? static_cast<u16>(prng.Range(0u, 0x3Fu)) : 0u;
        req.party_formation = static_cast<u8>(prng.Range(0u, 5u));
        req.is_critical = prng.Chance(20u);

        const auto expected = DecompOracle::RunBattleCalcDamage(req, seed);
        DeterministicRng rng{seed};
        const auto actual = ComputePhysicalDamage(req, rng, classic);
        const Str ctx = std::format("phys#{}", i);
        diff.ExpectEqualI64(ctx, "damage", expected.damage, actual.damage);
        diff.ExpectEqualBool(ctx, "hit_landed", expected.hit_landed, actual.hit_landed);
        diff.ExpectEqualI64(ctx, "cured_statuses", expected.cured_statuses, actual.cured_statuses);
    }

    // 2. Magic damage: 15,000 randomized spell hits.
    for (u32 i = 0u; i < 15000u; ++i) {
        const u32 seed = static_cast<u32>(prng.NextU64());
        MagicDamageRequest req{};
        req.caster_intelligence = static_cast<i64>(prng.Range(0u, 999u));
        req.target_intelligence = static_cast<i64>(prng.Range(0u, 999u));
        req.base_power = static_cast<i64>(prng.Range(0u, 255u));
        req.element_mask = static_cast<u16>(prng.Range(0u, kElemAllMask));
        req.use_special_element_table = prng.Chance(30u);
        req.target_is_player = prng.Chance(50u);
        req.party_formation = static_cast<u8>(prng.Range(0u, 5u));
        req.target_damage_halved = prng.Chance(25u);
        req.target_immune = prng.Chance(5u);
        req.target_resistances = RandomResistances(prng);

        const i16 expected = DecompOracle::RunBattleRollActionDamage(req, seed);
        DeterministicRng rng{seed};
        const i64 actual = ComputeMagicDamage(req, rng, classic);
        diff.ExpectEqualI64(std::format("magic#{}", i), "damage", expected, actual);
    }

    // 3. Breath damage (8,000) + Heal (4,000).
    for (u32 i = 0u; i < 8000u; ++i) {
        const u32 seed = static_cast<u32>(prng.NextU64());
        BreathDamageRequest req{};
        req.caster_hp = static_cast<i64>(prng.Range(0u, 9999u));
        req.divisor = static_cast<i64>(prng.Range(1u, 16u));
        req.element_mask = static_cast<u16>(prng.Range(0u, kElemAllMask));
        req.target_immune = prng.Chance(8u);
        req.target_resistances = RandomResistances(prng);

        const i16 expected = DecompOracle::RunBattleRollHpDamage(req, seed);
        DeterministicRng rng{seed};
        const i64 actual = ComputeBreathDamage(req, rng, classic);
        diff.ExpectEqualI64(std::format("breath#{}", i), "damage", expected, actual);
    }
    for (u32 i = 0u; i < 4000u; ++i) {
        HealRequest req{};
        req.caster_intelligence = static_cast<i64>(prng.Range(0u, 999u));
        req.ability_power = static_cast<i64>(prng.Range(0u, 255u));
        req.target_holy_resistance = static_cast<u8>(prng.Range(0u, 7u));
        const bool is_player = prng.Chance(50u);
        const i32 expected = DecompOracle::RunBattleCalcHeal(req, is_player);
        const i64 actual = ComputeHealDelta(req, classic);
        diff.ExpectEqualI64(std::format("heal#{}", i), "delta", expected, actual);
    }

    // 4. Elemental sum, status infliction, status recovery, poison (16,000 comparisons).
    for (u32 i = 0u; i < 4000u; ++i) {
        const auto res = RandomResistances(prng);
        const u16 mask = static_cast<u16>(prng.Range(0u, kElemAllMask));
        const bool is_player = prng.Chance(50u);
        diff.ExpectEqualI64(std::format("elem#{}", i), "sum",
                            DecompOracle::RunBattleSumElementDamage(res, mask, is_player),
                            SumElementDamageMultiplier(res, mask));

        const u32 seed = static_cast<u32>(prng.NextU64());
        StatusInflictionRequest sreq{
            .caster_intelligence = static_cast<i64>(prng.Range(0u, 999u)),
            .target_intelligence = static_cast<i64>(prng.Range(0u, 999u)),
            .element_mask = kElemStatus,
            .target_resistances = res,
        };
        DeterministicRng rng_s{seed};
        diff.ExpectEqualBool(std::format("status_hit#{}", i), "resisted",
                             DecompOracle::RunBattleRollStatusHit(sreq, is_player, seed),
                             RollStatusResisted(sreq, rng_s));

        sreq.element_mask = mask;
        DeterministicRng rng_e{seed};
        diff.ExpectEqualBool(std::format("elem_hit#{}", i), "resisted",
                             DecompOracle::RunBattleRollElementHit(sreq, is_player, seed),
                             RollStatusResisted(sreq, rng_e));

        const u8 counter = static_cast<u8>(prng.Range(0u, 6u));
        DeterministicRng rng_r{seed};
        diff.ExpectEqualBool(std::format("status_rec#{}", i), "recovered",
                             DecompOracle::RunBattleRollStatusRecovery(counter, res[7u], is_player, seed),
                             RollStatusRecovery(counter, res[7u], rng_r));

        const u16 hp = static_cast<u16>(prng.Range(0u, 9999u));
        diff.ExpectEqualI64(std::format("poison#{}", i), "damage",
                            DecompOracle::RunBattleSetPoisonDamage(hp, is_player), ComputePoisonDamage(hp));
    }

    // 5. Stat scaling, buff/debuff rescaling, EX turns, turn initiative (15,000+ assertions).
    for (u32 i = 0u; i < 2000u; ++i) {
        const i32 stat = prng.SignedRange(-50, 1200);
        const i32 pct = prng.SignedRange(0, 300);
        diff.ExpectEqualI64(std::format("scale#{}", i), "stat", DecompOracle::RunBattleScaleStat(stat, pct),
                            ScaleStatValue(stat, pct, classic));
        diff.ExpectEqualI64(std::format("scale#{}", i), "percent", DecompOracle::RunBattleScaleByPercent(stat, pct),
                            ScalePercentValue(stat, pct, classic));
        diff.ExpectEqualI64(std::format("scale#{}", i), "rate", DecompOracle::RunBattleScaleRate(stat, pct),
                            ScaleRateValue(stat, pct));

        StatRescaleRequest rreq{};
        rreq.is_player = prng.Chance(50u);
        rreq.base.power = static_cast<i64>(prng.Range(1u, 999u));
        rreq.base.defense = static_cast<i64>(prng.Range(1u, 999u));
        rreq.base.agility = static_cast<i64>(prng.Range(1u, 999u));
        rreq.base.intelligence = static_cast<i64>(prng.Range(1u, 999u));
        rreq.base.reprisal_chance = static_cast<i64>(prng.Range(0u, 100u));
        rreq.base.critical_chance = static_cast<i64>(prng.Range(0u, 100u));
        rreq.base.evasion = static_cast<i64>(prng.Range(0u, 100u));
        rreq.base.accuracy = static_cast<i64>(prng.Range(0u, 100u));
        rreq.base.resistances = RandomResistances(prng);
        for (i8& m : rreq.stat_multipliers) m = static_cast<i8>(prng.SignedRange(-25, 50));
        rreq.dragon_form_queued = prng.Chance(15u);
        rreq.charging = prng.Chance(15u);
        rreq.selection_bonus = prng.Chance(15u);
        rreq.is_dragon_form = prng.Chance(15u);
        rreq.dragon_form_id = prng.Chance(50u) ? 0x16u : static_cast<u8>(prng.Range(0u, 24u));
        rreq.zero_holy_resist = prng.Chance(20u);
        rreq.zero_fire_resist = prng.Chance(20u);

        const auto exp_s = DecompOracle::RunBattleRescaleStats(rreq);
        const auto act_s = RescaleBattlerStats(rreq, classic);
        const Str ctx = std::format("rescale#{}", i);
        diff.ExpectEqualI64(ctx, "power", exp_s.power, act_s.power);
        diff.ExpectEqualI64(ctx, "defense", exp_s.defense, act_s.defense);
        diff.ExpectEqualI64(ctx, "agility", exp_s.agility, act_s.agility);
        diff.ExpectEqualI64(ctx, "intelligence", exp_s.intelligence, act_s.intelligence);
        diff.ExpectEqualI64(ctx, "evasion", exp_s.evasion, act_s.evasion);
        diff.ExpectEqualI64(ctx, "crit", exp_s.critical_chance, act_s.critical_chance);
        diff.ExpectEqualI64(ctx, "holy_res", exp_s.resistances[5u], act_s.resistances[5u]);
        diff.ExpectEqualI64(ctx, "fire_res", exp_s.resistances[0u], act_s.resistances[0u]);
    }

    for (u32 i = 0u; i < 1500u; ++i) {
        const usize pcnt = prng.Range(1u, 3u);
        const usize ecnt = prng.Range(1u, 8u);
        std::vector<u16> pagis(pcnt);
        std::vector<u16> eagis(ecnt);
        std::vector<i64> pagis64(pcnt);
        std::vector<i64> eagis64(ecnt);
        for (usize j = 0u; j < pcnt; ++j) {
            pagis[j] = static_cast<u16>(prng.Range(1u, 999u));
            pagis64[j] = pagis[j];
        }
        for (usize j = 0u; j < ecnt; ++j) {
            eagis[j] = static_cast<u16>(prng.Range(1u, 999u));
            eagis64[j] = eagis[j];
        }
        const auto exp_ex = DecompOracle::RunBattleFlagPreemptiveTurns(pagis, eagis);
        const auto enemy_thresh = ComputeExTurnThresholds(eagis64, classic);
        const auto party_thresh = ComputeExTurnThresholds(pagis64, classic);
        for (usize j = 0u; j < pcnt; ++j) {
            diff.ExpectEqualBool(std::format("ex_p#{}_{}", i, j), "ex", exp_ex.party_preemptive[j],
                                 QualifiesForExTurn(pagis64[j], enemy_thresh, classic));
        }
        for (usize j = 0u; j < ecnt; ++j) {
            diff.ExpectEqualBool(std::format("ex_e#{}_{}", i, j), "ex", exp_ex.enemy_preemptive[j],
                                 QualifiesForExTurn(eagis64[j], party_thresh, classic));
        }

        const u32 seed = static_cast<u32>(prng.NextU64());
        std::vector<TurnSpeedEntry> entries;
        entries.reserve(pcnt + ecnt);
        for (usize j = 0u; j < pcnt; ++j) {
            entries.push_back(TurnSpeedEntry{
                .slot = static_cast<u32>(j),
                .is_player = true,
                .agility = pagis64[j],
                .level = static_cast<i64>(prng.Range(1u, 99u)),
                .command_type = static_cast<u8>(prng.Range(0u, 6u)),
                .ability_type = static_cast<u8>(prng.Range(0u, 4u)),
            });
        }
        for (usize j = 0u; j < ecnt; ++j) {
            entries.push_back(TurnSpeedEntry{
                .slot = static_cast<u32>(3u + j),
                .is_player = false,
                .agility = eagis64[j],
                .level = static_cast<i64>(prng.Range(1u, 98u)),
            });
        }
        const auto exp_ord = DecompOracle::RunBattleBuildTurnOrder(entries, seed);
        DeterministicRng rng{seed};
        std::vector<TurnOrderRank> ranks;
        ranks.reserve(entries.size());
        for (const auto& e : entries) {
            ranks.push_back(TurnOrderRank{.speed = ComputeTurnSpeed(e, rng, classic), .slot = e.slot});
        }
        SortTurnOrder(ranks, classic);
        diff.ExpectEqualI64(std::format("turn#{}", i), "count", static_cast<i64>(exp_ord.order.size()),
                            static_cast<i64>(ranks.size()));
        for (usize k = 0u; k < std::min(exp_ord.order.size(), ranks.size()); ++k) {
            diff.ExpectEqualI64(std::format("turn#{}_{}", i, k), "slot", exp_ord.order[k], ranks[k].slot);
            diff.ExpectEqualI64(std::format("turn#{}_{}", i, k), "speed", exp_ord.speeds[k], ranks[k].speed);
        }
    }

    // 6. Progression (EXP, Zenny, Shop buy/sell, Level-Up + Master mods): 15,000+ assertions.
    std::vector<LevelGrowthEntry> synth_growth(99u);
    for (usize lv = 1u; lv < 99u; ++lv) {
        synth_growth[lv] = LevelGrowthEntry{
            .exp_to_next = static_cast<i64>(20u + lv * 15u),
            .hp = static_cast<i64>(5u + (lv % 12u)),
            .ap = static_cast<i64>(2u + (lv % 6u)),
            .power = static_cast<i64>(1u + (lv % 5u)),
            .defense = static_cast<i64>(1u + (lv % 4u)),
            .agility = static_cast<i64>(1u + (lv % 4u)),
            .intelligence = static_cast<i64>(1u + (lv % 5u)),
        };
    }

    for (u32 i = 0u; i < 2000u; ++i) {
        const std::array<u32, 3u> init_exp{prng.Range(0u, 9999999u), prng.Range(0u, 9999999u),
                                           prng.Range(0u, 9999999u)};
        const std::array<bool, 3u> elig{prng.Chance(75u), prng.Chance(75u), prng.Chance(75u)};
        const i32 gain = static_cast<i32>(prng.Range(0u, 500000u));
        const auto exp_res = DecompOracle::RunBattleGivePartyExp(init_exp, elig, gain);
        for (usize m = 0u; m < 3u; ++m) {
            const i64 act = elig[m] ? ApplyExpGain(init_exp[m], gain, classic) : static_cast<i64>(init_exp[m]);
            diff.ExpectEqualI64(std::format("exp#{}_{}", i, m), "exp", exp_res[m], act);
        }

        const u32 z0 = prng.Range(0u, 9999999u);
        const i32 zdelta = static_cast<i32>(prng.Range(0u, 2000000u));
        const auto exp_zadd = DecompOracle::RunPartyAddZenny(z0, zdelta);
        const auto act_zadd = ApplyZennyAdd(z0, zdelta, classic);
        diff.ExpectEqualI64(std::format("zadd#{}", i), "zenny", exp_zadd.zenny, act_zadd.zenny);
        diff.ExpectEqualBool(std::format("zadd#{}", i), "ok", exp_zadd.succeeded, act_zadd.succeeded);

        const u32 zspend = prng.Range(0u, 9999999u);
        const auto exp_zsp = DecompOracle::RunPartySpendZenny(z0, zspend);
        const auto act_zsp = TrySpendZenny(z0, zspend);
        diff.ExpectEqualI64(std::format("zspend#{}", i), "zenny", exp_zsp.zenny, act_zsp.zenny);
        diff.ExpectEqualBool(std::format("zspend#{}", i), "ok", exp_zsp.succeeded, act_zsp.succeeded);

        const u16 price = static_cast<u16>(prng.Range(0u, 50000u));
        u32 pct = 70u;
        if (!prng.Chance(33u)) pct = prng.Chance(50u) ? 80u : 100u;
        diff.ExpectEqualI64(std::format("buy#{}", i), "price",
                            DecompOracle::RunShopApplyPercent(price, static_cast<i32>(pct)),
                            ComputeShopBuyPrice(price, pct, classic));

        const u8 cat = prng.Chance(70u) ? 0u : 1u;
        const i32 item_id = static_cast<i32>(prng.Range(1u, cat == 0u ? 91u : 82u));
        const bool antique = prng.Chance(40u);
        diff.ExpectEqualI64(std::format("sell#{}", i), "price",
                            DecompOracle::RunShopGetSellPrice(cat, item_id, price, antique),
                            ComputeShopSellPrice(price, cat, static_cast<u32>(item_id), antique, classic));

        CharacterProgressionState st{};
        st.level = static_cast<i64>(prng.Range(1u, 95u));
        st.exp = static_cast<i64>(prng.Range(0u, 200000u));
        st.base_max_hp = static_cast<i64>(prng.Range(10u, 999u));
        st.base_max_ap = static_cast<i64>(prng.Range(0u, 999u));
        st.base_power = static_cast<i64>(prng.Range(1u, 999u));
        st.base_defense = static_cast<i64>(prng.Range(1u, 999u));
        st.base_agility = static_cast<i64>(prng.Range(1u, 999u));
        st.base_intelligence = static_cast<i64>(prng.Range(1u, 999u));
        st.master_mods = MasterGrowthModifiers{
            .hp = prng.SignedRange(-16, 16),
            .ap = prng.SignedRange(-8, 8),
            .power = prng.SignedRange(-4, 4),
            .defense = prng.SignedRange(-4, 4),
            .agility = prng.SignedRange(-4, 4),
            .intelligence = prng.SignedRange(-4, 4),
        };
        const auto exp_lv = DecompOracle::RunCharApplyLevelUps(st, synth_growth);
        const auto act_lv = ApplyCharacterLevelUps(st, synth_growth, classic).updated;
        const Str lctx = std::format("lvl#{}", i);
        diff.ExpectEqualI64(lctx, "level", exp_lv.level, act_lv.level);
        diff.ExpectEqualI64(lctx, "hp", exp_lv.base_max_hp, act_lv.base_max_hp);
        diff.ExpectEqualI64(lctx, "ap", exp_lv.base_max_ap, act_lv.base_max_ap);
        diff.ExpectEqualI64(lctx, "pwr", exp_lv.base_power, act_lv.base_power);
        diff.ExpectEqualI64(lctx, "def", exp_lv.base_defense, act_lv.base_defense);
        diff.ExpectEqualI64(lctx, "agl", exp_lv.base_agility, act_lv.base_agility);
        diff.ExpectEqualI64(lctx, "int", exp_lv.base_intelligence, act_lv.base_intelligence);
    }

    // 7. Dragon Gene Splicing: exhaustive 18 single genes + 3,000 randomized 1-3 gene splices + Fusion (25,000+
    // assertions).
    const auto check_splice = [&](const Str& ctx, const DragonSpliceRequest& dreq, u32 seed) {
        const auto exp_d = DecompOracle::RunBattleEnterDragonForm(dreq, seed);
        DeterministicRng rng{seed};
        const auto act_d = ResolveDragonSplice(dreq, rng, classic);
        diff.ExpectEqualI64(ctx, "form_id", exp_d.form_id, act_d.form_id);
        diff.ExpectEqualI64(ctx, "palette_id", exp_d.palette_id, act_d.palette_id);
        diff.ExpectEqualBool(ctx, "controlled_kaiser", exp_d.controlled_kaiser, act_d.controlled_kaiser);
        diff.ExpectEqualBool(ctx, "berserk_kaiser", exp_d.berserk_kaiser, act_d.berserk_kaiser);
        diff.ExpectEqualI64(ctx, "max_hp", exp_d.max_hp, act_d.max_hp);
        diff.ExpectEqualI64(ctx, "power", exp_d.power, act_d.power);
        diff.ExpectEqualI64(ctx, "defense", exp_d.defense, act_d.defense);
        diff.ExpectEqualI64(ctx, "agility", exp_d.agility, act_d.agility);
        diff.ExpectEqualI64(ctx, "intelligence", exp_d.intelligence, act_d.intelligence);
        diff.ExpectEqualI64(ctx, "ability_count", static_cast<i64>(exp_d.abilities.size()),
                            static_cast<i64>(act_d.abilities.size()));
        for (usize a = 0u; a < std::min(exp_d.abilities.size(), act_d.abilities.size()); ++a) {
            diff.ExpectEqualI64(ctx, std::format("ability[{}]", a), exp_d.abilities[a], act_d.abilities[a]);
        }
        for (usize r = 0u; r < 9u; ++r) {
            diff.ExpectEqualI64(ctx, std::format("res[{}]", r), exp_d.resistances[r], act_d.resistances[r]);
        }
    };

    for (u8 g = 0u; g < kDragonGeneCount; ++g) {
        const std::array<u8, 1u> single{g};
        const std::array<u8, 2u> allies{1u, 2u};
        DragonSpliceRequest dreq{
            .genes = single,
            .base_max_hp = 320,
            .base_power = 95,
            .base_defense = 80,
            .base_agility = 70,
            .base_intelligence = 65,
            .fatigue = 1u,
            .ally_character_ids = allies,
            .living_party_count = 3u,
        };
        check_splice(std::format("gene_single#{}", g), dreq, 1000u + g);
    }

    constexpr std::array<u8, 6u> kAllyIds{{1u, 2u, 4u, 5u, 6u, 8u}};
    for (u32 i = 0u; i < 3000u; ++i) {
        const u32 seed = static_cast<u32>(prng.NextU64());
        const usize gcnt = prng.Range(1u, 3u);
        std::array<u8, 3u> genes{};
        for (usize j = 0u; j < gcnt; ++j) genes[j] = static_cast<u8>(prng.Range(0u, 17u));
        const std::array<u8, 2u> allies{kAllyIds[prng.Range(0u, 5u)], kAllyIds[prng.Range(0u, 5u)]};
        DragonSpliceRequest dreq{
            .genes = Span<const u8>{genes.data(), gcnt},
            .base_max_hp = static_cast<i64>(prng.Range(20u, 999u)),
            .base_power = static_cast<i64>(prng.Range(1u, 999u)),
            .base_defense = static_cast<i64>(prng.Range(1u, 999u)),
            .base_agility = static_cast<i64>(prng.Range(1u, 999u)),
            .base_intelligence = static_cast<i64>(prng.Range(1u, 999u)),
            .fatigue = static_cast<u8>(prng.Range(0u, 5u)),
            .ally_character_ids = allies,
            .living_party_count = prng.Range(1u, 3u),
        };
        check_splice(std::format("gene_rand#{}", i), dreq, seed);
    }

    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    CHECK(diff.AssertionCount() >= 120000u);
}

TEST_CASE("UnlockedModern rules scale cleanly past retail limits and compose with Luau RulePipelines") {
    const RuleLimits modern = RuleLimits::UnlockedModern();

    // 1. 64-bit uncapped HP (> 9999), Zenny (> 9999999), EXP (> 9999999), party (> 3), level (> 99).
    CHECK(ScalePercentValue(500000, 300, modern) == 1500000);
    CHECK(ScaleStatValue(25000, 200, modern) == 50000);

    const auto zenny = ApplyZennyAdd(9'999'999, 5'000'000'000, modern);
    CHECK(zenny.succeeded);
    CHECK_FALSE(zenny.clamped);
    CHECK(zenny.zenny == 5'009'999'999);

    CHECK(ApplyExpGain(9'999'999, 250'000'000, modern) == 259'999'999);

    // Party of 8 members (> retail 3 cap).
    const std::array<i64, 8u> eight_party_defs{1000, 1200, 1400, 1600, 1800, 2000, 2200, 2400};
    CHECK(ComputePartyDefense(eight_party_defs, 2000, modern) == 1850);
    const std::array<i64, 8u> eight_party_agis{50, 60, 70, 80, 90, 100, 110, 120};
    const auto ex_thresh = ComputeExTurnThresholds(eight_party_agis, modern);
    CHECK(ex_thresh.average == 85);
    CHECK(ex_thresh.maximum == 120);
    CHECK(QualifiesForExTurn(170, ex_thresh, modern));

    // Level > 99 (250-level modded growth curve) and HP > 9999.
    std::vector<LevelGrowthEntry> long_curve(251u);
    for (usize lv = 1u; lv < long_curve.size(); ++lv) {
        long_curve[lv] = LevelGrowthEntry{.exp_to_next = 100, .hp = 500, .ap = 100, .power = 50, .defense = 40};
    }
    CharacterProgressionState hero{.level = 1, .exp = 25000, .base_max_hp = 500, .base_power = 20};
    const auto lv_out = ApplyCharacterLevelUps(hero, long_curve, modern);
    CHECK(lv_out.updated.level == 251);
    CHECK(lv_out.updated.base_max_hp > 100000);
    CHECK(lv_out.updated.base_power > 10000);

    // Uncapped physical damage > 9999.
    PhysicalDamageRequest big_hit{};
    big_hit.attacker_is_player = true;
    big_hit.target_is_player = false;
    big_hit.attacker_power = 50000;
    big_hit.target_defense = 5000;
    big_hit.attacker_accuracy = 100;
    big_hit.is_critical = true;
    DeterministicRng rng{42u};
    const auto big_res = ComputePhysicalDamage(big_hit, rng, modern);
    CHECK(big_res.hit_landed);
    CHECK(big_res.damage > 50000);

    // 2. Luau RulePipeline integration through RuleEngine + live ModHookBridge.
    sim::SimRuntime runtime;
    bof3::core::RegisterLuauRulePipelines(runtime.Rules());
    sim::LuauHost luau{runtime};
    bof3::bridge::RegisterBof3GameLuauApi(luau);

    std::array<sim::ModScriptSet, 1u> mods{};
    mods[0u].mod_id = "oracle_rule_mod";
    mods[0u].control_luau = R"(
        rules.add("battle.damage", "double_damage", "after", 10, function(value, cancelled)
            return value * 2, cancelled
        end)
        rules.add("shop.buy_price", "half_price", "after", 10, function(value, cancelled)
            return math.max(1, math.floor(value / 2)), cancelled
        end)
        rules.add("battle.exp", "triple_exp", "after", 10, function(value, cancelled)
            return value * 3, cancelled
        end)
    )";
    REQUIRE(luau.RunStage1Data(mods).has_value());
    REQUIRE(luau.RunStage2Control(mods).has_value());

    RuleEngine engine{&runtime.Rules(), modern};
    CHECK(engine.EvaluateShopBuyPrice(1000, 100u, 0u, 1u) == 500);
    CHECK(engine.EvaluateExpShare(300, 3u) == 300);

    DeterministicRng rng_a{77u};
    DeterministicRng rng_b{77u};
    const auto raw_hit = ComputePhysicalDamage(big_hit, rng_a, modern);
    const auto mod_hit = engine.EvaluatePhysicalDamage(big_hit, rng_b);
    CHECK(mod_hit.damage == raw_hit.damage * 2);

    // Live ModHookBridge value hook dispatch: active in enhanced, bypassed in --vanilla.
    bof3::bridge::HookSystem::ResetAll();
    bof3::bridge::BindModHost({.luau = &luau, .rules = &runtime.Rules(), .vanilla = false});
    CHECK(Port_HookValue(10, 400, 0, 3, 0) == 800);
    CHECK(Port_HookValue(17, 1000, 0, 1) == 500);

    bof3::bridge::BindModHost({.luau = &luau, .rules = &runtime.Rules(), .vanilla = true});
    CHECK(Port_HookValue(10, 400, 0, 3, 0) == 400);
    CHECK(Port_HookValue(17, 1000, 0, 1) == 1000);
    bof3::bridge::ClearModHost();
}

void CheckIncrementalSync(PrototypeCatalog& catalog, const sim::PrototypeDb& original) {
    auto updated = original.BeginDataStage();
    REQUIRE(updated.Remove("ability", "flare"));
    const auto patched = catalog.Digest();
    catalog.SyncFromPrototypeDb(updated, &original);
    CHECK(catalog.Abilities().Find("flare") == nullptr);
    CHECK(catalog.Items().Find("herb")->price == 99);
    CHECK(catalog.Digest() != patched);
    catalog.SyncFromPrototypeDb(original, &updated);
    REQUIRE(catalog.Abilities().Find("flare") != nullptr);
    CHECK(catalog.Abilities().Find("flare")->power == 77);
    CHECK(catalog.Digest() == patched);
}

TEST_CASE("PrototypeCatalog enforces append-only tombstoned IDs, patching, restore, SHA-256, and Luau data.raw") {
    PrototypeCatalog catalog;

    const auto id_a = catalog.Extend(ItemPrototype{.id = "herb", .retail_index = 1u, .name = "Herb", .price = 10});
    const auto id_b =
        catalog.Extend(ItemPrototype{.id = "vitamin", .retail_index = 2u, .name = "Vitamin", .price = 80});
    const auto id_ab = catalog.Extend(
        AbilityPrototype{.id = "flare", .retail_index = 10u, .name = "Flare", .ap_cost = 4, .power = 35});
    const auto id_sc =
        catalog.Extend(SpriteCompositionPrototype{.id = "ryu_cloak", .priority = 10, .op = "attach", .part_count = 2u});
    REQUIRE((id_a.has_value() && id_b.has_value() && id_ab.has_value() && id_sc.has_value()));
    CHECK(*id_a == 0u);
    CHECK(*id_b == 1u);
    CHECK(catalog.SpriteCompositions().Find("ryu_cloak") != nullptr);
    CHECK(catalog.SpriteCompositions().Find("ryu_cloak")->part_count == 2u);

    // Patch operation updates both DataPipeline and typed struct.
    ::core::rules::PatchOperation patch{
        .op = ::core::rules::PatchOpKind::Replace,
        .field_path = "price",
        .value = ::core::json::Value{i64{25}},
    };
    CHECK(catalog.Patch(kCategoryItem, "herb", patch) == ::core::rules::PatchResult::Applied);
    REQUIRE(catalog.Items().Find("herb") != nullptr);
    CHECK(catalog.Items().Find("herb")->price == 25);

    // Remove tombstones in place without shifting sibling runtime IDs, and Restore preserves original ID.
    REQUIRE(catalog.Remove(kCategoryItem, "herb"));
    CHECK(catalog.Items().Find("herb") == nullptr);
    CHECK(catalog.Items().FindRuntimeId("herb") == 0u);
    CHECK(catalog.Items().FindRuntimeId("vitamin") == 1u);
    CHECK(catalog.Items().ActiveCount() == 1u);

    REQUIRE(catalog.Restore(kCategoryItem, "herb"));
    REQUIRE(catalog.Items().Find("herb") != nullptr);
    CHECK(catalog.Items().Find("herb")->runtime_id == 0u);
    CHECK(catalog.Items().ActiveCount() == 2u);

    // Deterministic SHA-256 digest & Luau data.raw.* export + live mod patch round-trip.
    const auto d1 = catalog.RecomputeDigest();
    const auto d2 = catalog.RecomputeDigest();
    CHECK(d1 == d2);
    CHECK(catalog.DigestHex().size() == 64u);

    sim::SimRuntime runtime;
    sim::LuauHost luau{runtime};
    catalog.ExportToPrototypeDb(luau.Prototypes());
    REQUIRE(luau.Prototypes().find("item", "herb") != nullptr);
    REQUIRE(luau.Prototypes().find("ability", "flare") != nullptr);

    const auto eval = luau.EvalModChunk("catalog_mod", "data.luau", R"(
        assert(data.raw.item["herb"].price == 25)
        data.patch("item", "herb", { price = 99 })
        data.patch("ability", "flare", { power = 77 })
    )");
    REQUIRE(eval.has_value());

    catalog.SyncFromPrototypeDb(luau.Prototypes());
    CHECK(catalog.Items().Find("herb")->price == 99);
    CHECK(catalog.Abilities().Find("flare")->power == 77);
    CHECK(catalog.Digest() != d1);

    CheckIncrementalSync(catalog, luau.Prototypes());
}

struct DirVfsBridge {
    std::filesystem::path root{};
    usize area_reads{};
    usize area_bytes{};

    static bool StatFile(void* host, const char* rel, sdk::FileStat* out) {
        if (host == nullptr || rel == nullptr || out == nullptr) return false;
        const auto p = static_cast<DirVfsBridge*>(host)->root / rel;
        std::error_code ec;
        if (!std::filesystem::exists(p, ec)) {
            *out = {};
            return false;
        }
        out->exists = true;
        out->is_directory = std::filesystem::is_directory(p, ec);
        out->size = out->is_directory ? 0u : static_cast<u64>(std::filesystem::file_size(p, ec));
        return true;
    }

    static bool ReadFile(void* host, const char* rel, u8* dst, usize cap, usize* out_size) {
        if (host == nullptr || rel == nullptr || dst == nullptr) return false;
        const auto p = static_cast<DirVfsBridge*>(host)->root / rel;
        std::ifstream f(p, std::ios::binary);
        if (!f) return false;
        f.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(cap));
        if (out_size != nullptr) *out_size = static_cast<usize>(f.gcount());
        return true;
    }

    static bool ReadRange(void* host, const char* rel, u64 offset, u8* dst, usize cap, usize* out_size) {
        if (host == nullptr || rel == nullptr || dst == nullptr) return false;
        auto& bridge = *static_cast<DirVfsBridge*>(host);
        if (StrView{rel}.starts_with("BIN/WORLD")) {
            ++bridge.area_reads;
            bridge.area_bytes += cap;
        }
        const auto p = bridge.root / rel;
        std::ifstream f(p, std::ios::binary);
        if (!f) return false;
        f.seekg(static_cast<std::streamoff>(offset));
        f.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(cap));
        if (out_size != nullptr) *out_size = static_cast<usize>(f.gcount());
        return true;
    }
};

TEST_CASE("Real-disc DiscContentCompiler and DecompGameHost verification (gated on BOF3_DISC)") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (disc_env == nullptr || *disc_env == '\0') {
        MESSAGE("BOF3_DISC not set; skipping optional real-disc compilation checks");
        return;
    }

    auto disc = psx::OpenExtractedTree(disc_env, "SLUS_004.22", psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    if (!disc) disc = psx::OpenDiscImage(disc_env, psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    const Str open_err = Str{"failed to open BOF3_DISC: "} + disc_env;
    REQUIRE_MESSAGE(disc != nullptr, open_err);

    // 1. Compile retail disc twice and prove identical deterministic SHA-256 + authentic counts.
    auto cat_a = DiscContentCompiler::CompileFromDisc(*disc);
    const Str cat_a_err = cat_a ? Str{} : cat_a.error();
    REQUIRE_MESSAGE(cat_a.has_value(), cat_a_err);
    auto cat_b = DiscContentCompiler::CompileFromDisc(*disc);
    REQUIRE(cat_b.has_value());
    CHECK(cat_a->Digest() == cat_b->Digest());
    CHECK(cat_a->DigestHex().size() == 64u);

    const auto c = cat_a->Counts();
    MESSAGE("Extracted PrototypeCatalog counts: total=", c.Total(), " items=", c.items, " weapons=", c.weapons,
            " armors=", c.armors, " accessories=", c.accessories, " abilities=", c.abilities, " enemies=", c.enemies,
            " formations=", c.formations, " bosses=", c.bosses, " shops=", c.shops, " masters=", c.masters,
            " dragon_genes=", c.dragon_genes, " dragon_splices=", c.dragon_splices, " characters=", c.characters,
            " areas=", c.areas, " dialogues=", c.dialogues, " sha256=", cat_a->DigestHex());

    CHECK(c.items == 106u);         // 91 consumable items + 15 vital items
    CHECK(c.weapons == 82u);        // 83 - slot 0
    CHECK(c.armors == 67u);         // 68 - slot 0
    CHECK(c.accessories == 51u);    // 52 - slot 0
    CHECK(c.abilities == 228u);     // kUsaAbilitiesCount
    CHECK(c.shops == 40u);          // kUsaShopCount
    CHECK(c.masters == 17u);        // MASTER_COUNT = 17 retail Master table rows
    CHECK(c.dragon_genes == 18u);   // 18 retail Dragon Genes
    CHECK(c.dragon_splices == 25u); // 4 basic + 21 special forms
    CHECK(c.characters == 8u);      // Seven growth records and the opening Whelp.
    CHECK(c.enemies > 100u);
    CHECK(c.formations > 50u);
    CHECK(c.bosses > 10u);
    CHECK(c.areas > 100u);
    CHECK(c.dialogues > 500u);

    // 2. Cross-verify real-disc extracted tables 1:1 against compiled bof3-decomp tables!
    DecompOracle oracle;
    const auto tables = DecompOracle::ReadCompiledTables();
    GameStateDiff diff;

    for (const auto& gene : cat_a->DragonGenes().All()) {
        if (!gene.active) continue;
        diff.ExpectEqualI64(gene.id, "ap_cost", tables.gene_ap_costs[gene.retail_index], gene.ap_cost);
        const auto exp_aff = DecompOracle::ReadCompiledGeneAffinities(gene.retail_index);
        for (usize j = 0u; j < 14u; ++j) {
            diff.ExpectEqualI64(gene.id, std::format("aff[{}]", j), exp_aff[j], gene.affinities[j]);
        }
    }
    for (const auto& splice : cat_a->DragonSplices().All()) {
        if (!splice.active || splice.is_basic) continue;
        const usize slot = splice.retail_index - 4u;
        const auto exp_m = DecompOracle::ReadCompiledSpecialFormMults(slot);
        const auto exp_r = DecompOracle::ReadCompiledSpecialFormResistances(slot);
        diff.ExpectEqualI64(splice.id, "hp_mult", exp_m[0u], splice.hp_mult_tenths);
        diff.ExpectEqualI64(splice.id, "pwr_mult", exp_m[1u], splice.power_mult_tenths);
        diff.ExpectEqualI64(splice.id, "def_mult", exp_m[2u], splice.defense_mult_tenths);
        diff.ExpectEqualI64(splice.id, "agl_mult", exp_m[3u], splice.agility_mult_tenths);
        diff.ExpectEqualI64(splice.id, "int_mult", exp_m[4u], splice.intelligence_mult_tenths);
        for (usize j = 0u; j < 9u; ++j) {
            diff.ExpectEqualI64(splice.id, std::format("res[{}]", j), exp_r[j], splice.resistances[j]);
        }
    }

    // 3. Real-disc extracted character growth tables vs real Char_ApplyLevelUps!
    const RuleLimits classic = RuleLimits::Classic1to1();
    for (const auto& ch : cat_a->Characters().All()) {
        if (!ch.active) continue;
        if (ch.retail_index == 10u) {
            CHECK(ch.name == "Whelp");
            CHECK(ch.starting_level == 0);
            CHECK(ch.hp == 15);
            CHECK(ch.ap == 15);
            CHECK(ch.growth.empty());
            continue;
        }
        REQUIRE(ch.growth.size() == 99u);
        std::vector<LevelGrowthEntry> table(99u);
        for (usize lv = 0u; lv < 99u; ++lv) {
            const auto& g = ch.growth[lv];
            table[lv] = LevelGrowthEntry{
                .exp_to_next = g.exp_step,
                .hp = g.hp,
                .ap = g.ap,
                .power = g.power,
                .defense = g.defense,
                .agility = g.agility,
                .intelligence = g.intelligence,
                .ability = g.learned_abilities.empty() ? 0u : g.learned_abilities.front(),
                .extra_ability = g.learned_abilities.size() > 1u ? g.learned_abilities[1u] : 0u,
            };
        }
        for (const auto& master : cat_a->Masters().All()) {
            if (!master.active) continue;
            CharacterProgressionState st{
                .level = ch.starting_level,
                .exp = ch.starting_exp + 25000,
                .base_max_hp = ch.hp,
                .base_max_ap = ch.ap,
                .base_power = ch.power,
                .base_defense = ch.defense,
                .base_agility = ch.agility,
                .base_intelligence = ch.intelligence,
                .master_mods =
                    MasterGrowthModifiers{
                        .hp = master.hp_mod,
                        .ap = master.ap_mod,
                        .power = master.power_mod,
                        .defense = master.defense_mod,
                        .agility = master.agility_mod,
                        .intelligence = master.intelligence_mod,
                    },
            };
            const auto exp_lv = DecompOracle::RunCharApplyLevelUps(st, table);
            const auto act_lv = ApplyCharacterLevelUps(st, table, classic).updated;
            const Str ctx = std::format("{}+{}", ch.id, master.id);
            diff.ExpectEqualI64(ctx, "level", exp_lv.level, act_lv.level);
            diff.ExpectEqualI64(ctx, "hp", exp_lv.base_max_hp, act_lv.base_max_hp);
            diff.ExpectEqualI64(ctx, "ap", exp_lv.base_max_ap, act_lv.base_max_ap);
            diff.ExpectEqualI64(ctx, "pwr", exp_lv.base_power, act_lv.base_power);
            diff.ExpectEqualI64(ctx, "def", exp_lv.base_defense, act_lv.base_defense);
            diff.ExpectEqualI64(ctx, "agl", exp_lv.base_agility, act_lv.base_agility);
            diff.ExpectEqualI64(ctx, "int", exp_lv.base_intelligence, act_lv.base_intelligence);
        }
    }

    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());

    // Unmodded startup needs no world archives. Catalog and Luau share one disc compilation.
    if (std::filesystem::is_directory(disc_env)) {
        DirVfsBridge bridge{.root = disc_env};
        sdk::VFSServiceTable vfs_tbl{};
        vfs_tbl.abi_version = sdk::kContractABIVersion;
        vfs_tbl.struct_size = sizeof(sdk::VFSServiceTable);
        vfs_tbl.stat_file = &DirVfsBridge::StatFile;
        vfs_tbl.read_file = &DirVfsBridge::ReadFile;
        vfs_tbl.read_range = &DirVfsBridge::ReadRange;

        sdk::HostServiceTable services{};
        services.abi_version = sdk::kContractABIVersion;
        services.struct_size = sizeof(sdk::HostServiceTable);
        services.capability_flags = sdk::kServiceCapVFS;
        services.host = &bridge;
        services.vfs = &vfs_tbl;

        {
            bof3::bridge::DecompGameHost host;
            host.SetEnhancementPolicy(bof3::bridge::kEnhancedPolicy);
            REQUIRE(host.Load(&services, false));
            CHECK(bridge.area_reads == 0u);
            CHECK(host.Catalog().Counts().abilities == 228u);
            const usize catalog_reads = bridge.area_reads;
            // Per area, one TOC and a single window covering map, encounters and messages.
            constexpr usize kReadsPerArea = 2u;
            constexpr usize kAreaBudget = 16u * core::kBytesPerMiB;
            CHECK(catalog_reads == kReadsPerArea * c.areas);
            CHECK(bridge.area_bytes <= kAreaBudget);
            CHECK(host.Catalog().Counts().areas == c.areas);
            CHECK(host.Catalog().Counts().dialogues == c.dialogues);
            CHECK(host.Catalog().Counts().dragon_genes == 18u);
            REQUIRE(host.Luau() != nullptr);
            CHECK(host.Luau()->Prototypes().Count("ability") == 228u);
            CHECK(host.Luau()->Prototypes().Count("master") == 17u);
            CHECK(host.Luau()->Prototypes().Count("shop") == 40u);
            CHECK(host.Luau()->Prototypes().Count("dragon_gene") == 18u);
            CHECK(bridge.area_reads == catalog_reads);
            // Luau mod can inspect & patch real extracted disc prototypes live!
            const auto patch_res = host.Luau()->EvalModChunk("disc_mod", "patch.luau", R"(
                local a = data.raw.ability["ability_1"]
                assert(a ~= nil)
                data.patch("ability", "ability_1", { power = 123 })
                assert(data.raw.ability["ability_1"].power == 123)
            )");
            const Str patch_err = patch_res ? Str{} : patch_res.error().message;
            REQUIRE_MESSAGE(patch_res.has_value(), patch_err);
        }

        {
            bridge.area_reads = 0u;
            bof3::bridge::DecompGameHost vanilla_host;
            vanilla_host.SetVanillaMode(true);
            REQUIRE(vanilla_host.Load(&services, false));
            CHECK(vanilla_host.Catalog().Empty());
            REQUIRE(vanilla_host.Luau() != nullptr);
            CHECK(vanilla_host.Luau()->Prototypes().TotalCount() == 0u);
            CHECK(bridge.area_reads == 0u);
        }
    }
}

} // namespace
